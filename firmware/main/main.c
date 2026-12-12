/* Progestertone: The_SynthNES's NES synth on an ESP32-S3.
 *
 *   TRS jack (H11L1) --\
 *   BLE MIDI ----------+--> queue --> MIDI task (core 0) --> nes_synth --> audio task (core 1) --> I2S --> PCM5102A
 *   knobs -------------/                (reads the knobs too)
 *
 * Each MIDI source only puts its messages on the queue, so the synth's
 * settings have one writer: the MIDI task. The audio task has core 1 to
 * itself. */
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "audio_out.h"
#include "ble_midi.h"
#include "knobs.h"
#include "nes_synth.h"
#include "panel.h"
#include "trs_midi_in.h"

#define MIDI_QUEUE_LEN     256
#define MIDI_TASK_PRIORITY 7
#define MIDI_TASK_CORE     0
#define POLL_MS            5 /* knobs and the BLE connection */

#ifndef CONFIG_PROGESTERTONE_DUO_MODE
#define CONFIG_PROGESTERTONE_DUO_MODE 0
#endif

static const char *TAG = "progestertone";

typedef struct {
    uint8_t src; /* synth_src_t */
    uint8_t len;
    uint8_t bytes[3];
} midi_msg_t;

static QueueHandle_t s_queue;
static volatile uint32_t s_dropped;

static void enqueue(synth_src_t src, const uint8_t *bytes, int len)
{
    midi_msg_t m = {.src = (uint8_t)src, .len = (uint8_t)(len < 3 ? len : 3)};
    for (int i = 0; i < m.len; i++) {
        m.bytes[i] = bytes[i];
    }
    if (xQueueSend(s_queue, &m, 0) != pdTRUE) {
        s_dropped++;
    }
}

static void on_trs_midi(const uint8_t *bytes, int len, void *arg)
{
    (void)arg;
    enqueue(SYNTH_SRC_TRS, bytes, len);
}

static void on_ble_midi(const uint8_t *bytes, int len, void *arg)
{
    (void)arg;
    enqueue(SYNTH_SRC_BLE, bytes, len);
}

static void midi_task(void *arg)
{
    (void)arg;
    bool ble_was_connected = false;
    uint32_t dropped_reported = 0;
    TickType_t last_poll = xTaskGetTickCount();
    midi_msg_t m;
    for (;;) {
        if (xQueueReceive(s_queue, &m, pdMS_TO_TICKS(POLL_MS)) == pdTRUE) {
            synth_midi((synth_src_t)m.src, m.bytes, m.len);
        }
        if (xTaskGetTickCount() - last_poll < pdMS_TO_TICKS(POLL_MS)) {
            continue;
        }
        last_poll = xTaskGetTickCount();
#if CONFIG_PROGESTERTONE_KNOBS
        knobs_poll();
#endif
        /* The BLE central went away: don't leave its notes playing. */
        bool ble_connected = ble_midi_status().connected;
        if (ble_was_connected && !ble_connected) {
            synth_midi_reset(SYNTH_SRC_BLE);
            synth_all_notes_off();
        }
        ble_was_connected = ble_connected;

        if (s_dropped != dropped_reported) {
            dropped_reported = s_dropped;
            ESP_LOGW(TAG, "MIDI queue full: %lu message(s) dropped so far", (unsigned long)dropped_reported);
        }
    }
}

static void nvs_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void app_main(void)
{
    nvs_init(); /* BLE bonds live here */
    s_queue = xQueueCreate(MIDI_QUEUE_LEN, sizeof(midi_msg_t));
    ESP_ERROR_CHECK(s_queue ? ESP_OK : ESP_ERR_NO_MEM);

    synth_init(CONFIG_PROGESTERTONE_DUO_MODE);
    ESP_ERROR_CHECK(audio_out_start(CONFIG_PROGESTERTONE_I2S_BCK_GPIO, CONFIG_PROGESTERTONE_I2S_LCK_GPIO,
                                    CONFIG_PROGESTERTONE_I2S_DIN_GPIO));
#if CONFIG_PROGESTERTONE_KNOBS
    const int knob_gpios[3] = {CONFIG_PROGESTERTONE_KNOB_DUTY_GPIO, CONFIG_PROGESTERTONE_KNOB_DECAY_GPIO,
                               CONFIG_PROGESTERTONE_KNOB_VIBRATO_GPIO};
    ESP_ERROR_CHECK(knobs_init(knob_gpios));
#endif
    if (xTaskCreatePinnedToCore(midi_task, "midi", 4096, NULL, MIDI_TASK_PRIORITY, NULL, MIDI_TASK_CORE) != pdPASS) {
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }

    if (CONFIG_PROGESTERTONE_MIDI_RX_GPIO >= 0) {
        ESP_ERROR_CHECK(trs_midi_in_init(CONFIG_PROGESTERTONE_MIDI_RX_GPIO, on_trs_midi, NULL));
        ESP_LOGI(TAG, "TRS MIDI in: GPIO%d", CONFIG_PROGESTERTONE_MIDI_RX_GPIO);
    } else {
        ESP_LOGI(TAG, "TRS MIDI in: off");
    }
    ESP_ERROR_CHECK(ble_midi_init(CONFIG_PROGESTERTONE_BLE_NAME, CONFIG_PROGESTERTONE_BLE_SHORT_NAME, on_ble_midi, NULL));
    ESP_ERROR_CHECK(panel_start());
}
