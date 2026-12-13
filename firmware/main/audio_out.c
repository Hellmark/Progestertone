#include "audio_out.h"

#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_cpu.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "perform.h"
#include "usb_device.h"

/* Frames made per pass. With 4 DMA buffers of the same size, sound leaves
 * the DAC about 5 ms after it is made. */
#define BLOCK_FRAMES    64
#define DMA_BUFFERS     4
#define TASK_PRIORITY   20 /* above everything else on core 1 */
#define TASK_CORE       1
#define LOAD_REPORT_MS  2000

static const char *TAG = "audio";

static i2s_chan_handle_t s_tx;

static void audio_task(void *arg)
{
    (void)arg;
    static int32_t buf[BLOCK_FRAMES * 2];
#if CONFIG_PROGESTERTONE_LOG_LOAD
    const uint32_t budget = (uint32_t)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1000000u / SYNTH_SAMPLE_RATE * BLOCK_FRAMES;
    const uint32_t blocks_per_report = SYNTH_SAMPLE_RATE / BLOCK_FRAMES * LOAD_REPORT_MS / 1000;
    uint64_t total = 0;
    uint32_t worst = 0, blocks = 0;
#endif
    for (;;) {
#if CONFIG_PROGESTERTONE_LOG_LOAD
        uint32_t start = esp_cpu_get_cycle_count();
#endif
        for (int i = 0; i < BLOCK_FRAMES; i++) {
            int32_t l, r;
            perform_render(&l, &r);
            buf[2 * i] = l;
            buf[2 * i + 1] = r;
            usb_audio_push((l >> 1) + (r >> 1)); /* the USB sound input is mono */
        }
#if CONFIG_PROGESTERTONE_LOG_LOAD
        uint32_t used = esp_cpu_get_cycle_count() - start;
        total += used;
        if (used > worst) {
            worst = used;
        }
        if (++blocks >= blocks_per_report) {
            ESP_LOGI(TAG, "core 1 busy making sound: average %lu%%, worst block %lu%%",
                     (unsigned long)(total * 100 / blocks / budget), (unsigned long)(worst * 100 / budget));
            total = 0;
            worst = 0;
            blocks = 0;
        }
#endif
        size_t written;
        i2s_channel_write(s_tx, buf, sizeof(buf), &written, portMAX_DELAY); /* waits for room */
    }
}

esp_err_t audio_out_start(int bck_gpio, int lck_gpio, int din_gpio)
{
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.dma_desc_num = DMA_BUFFERS;
    chan.dma_frame_num = BLOCK_FRAMES;
    chan.auto_clear = true; /* silence, not a buzz, if the task ever falls behind */
    esp_err_t err = i2s_new_channel(&chan, &s_tx, NULL);
    if (err != ESP_OK) {
        return err;
    }

    const i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SYNTH_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = bck_gpio,
            .ws = lck_gpio,
            .dout = din_gpio,
            .din = I2S_GPIO_UNUSED,
        },
    };
    err = i2s_channel_init_std_mode(s_tx, &std);
    if (err == ESP_OK) {
        err = i2s_channel_enable(s_tx);
    }
    if (err == ESP_OK && xTaskCreatePinnedToCore(audio_task, "audio", 4096, NULL, TASK_PRIORITY, NULL,
                                                 TASK_CORE) != pdPASS) {
        err = ESP_ERR_NO_MEM;
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "I2S: BCK GPIO%d, LCK GPIO%d, DIN GPIO%d, %d Hz", bck_gpio, lck_gpio, din_gpio,
                 SYNTH_SAMPLE_RATE);
    }
    return err;
}
