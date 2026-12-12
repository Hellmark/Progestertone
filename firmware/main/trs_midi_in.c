#include "trs_midi_in.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "midi_parser.h"

#define TRS_UART         UART_NUM_1
#define MIDI_BAUD        31250
#define RX_BUFFER_BYTES  1024
#define EVENT_QUEUE_LEN  16
#define RX_TASK_PRIORITY 6
#define RX_TASK_CORE     0 /* core 1 belongs to the audio */

/* Hand bytes on after one byte time (320 us) of quiet, or as soon as 3 are
 * waiting, instead of the driver's defaults (10 byte times, 120 bytes),
 * which would add milliseconds to every note. */
#define RX_TIMEOUT_SYMBOLS 1
#define RX_FULL_THRESHOLD  3

static const char *TAG = "trs";

/* Receive task only. */
static QueueHandle_t s_events;
static midi_parser_t s_parser;

static void rx_task(void *arg)
{
    (void)arg;
    uint8_t buf[64];
    uint32_t errors = 0;
    uint32_t errors_reported = 0;
    TickType_t last_report = 0;
    uart_event_t ev;
    for (;;) {
        if (xQueueReceive(s_events, &ev, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        switch (ev.type) {
        case UART_DATA: {
            size_t left = ev.size;
            while (left > 0) {
                int n = uart_read_bytes(TRS_UART, buf, left < sizeof(buf) ? left : sizeof(buf), 0);
                if (n <= 0) {
                    break;
                }
                for (int i = 0; i < n; i++) {
                    midi_parser_byte(&s_parser, buf[i]);
                }
                left -= (size_t)n;
            }
            midi_parser_flush(&s_parser);
            break;
        }
        case UART_FIFO_OVF:
        case UART_BUFFER_FULL:
            /* Bytes were lost, so whatever is in the buffer is a stream
             * with a hole in it: start again clean. */
            uart_flush_input(TRS_UART);
            xQueueReset(s_events);
            midi_parser_reset(&s_parser);
            errors++;
            break;
        case UART_FRAME_ERR:
        case UART_PARITY_ERR:
        case UART_BREAK:
            /* A garbled byte: drop the message it was part of. Lots of
             * these usually mean the opto's output is missing its 1k
             * pull-up, or the opto is too slow for MIDI (a 4N35 instead
             * of an H11L1). A jack wired backwards gives silence, not
             * errors. */
            midi_parser_reset(&s_parser);
            errors++;
            break;
        default:
            break;
        }
        if (errors != errors_reported && xTaskGetTickCount() - last_report >= pdMS_TO_TICKS(1000)) {
            ESP_LOGW(TAG, "MIDI in: %lu receive error(s) so far", (unsigned long)errors);
            errors_reported = errors;
            last_report = xTaskGetTickCount();
        }
    }
}

esp_err_t trs_midi_in_init(int rx_gpio, trs_midi_rx_cb_t rx, void *rx_arg)
{
    if (rx_gpio < 0 || rx == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const uart_config_t cfg = {
        .baud_rate = MIDI_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    midi_parser_init(&s_parser, rx, rx_arg);

    /* No transmit buffer: nothing is ever sent. */
    esp_err_t err = uart_driver_install(TRS_UART, RX_BUFFER_BYTES, 0, EVENT_QUEUE_LEN, &s_events, 0);
    if (err == ESP_OK) {
        err = uart_param_config(TRS_UART, &cfg);
    }
    if (err == ESP_OK) {
        err = uart_set_pin(TRS_UART, UART_PIN_NO_CHANGE, rx_gpio, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    }
    /* Holds the line idle (high) when nothing is wired to it, so a board
     * built without MIDI in doesn't read noise. The opto's own 1k pull-up
     * does the real work. */
    if (err == ESP_OK) {
        err = gpio_pullup_en(rx_gpio);
    }
    if (err == ESP_OK) {
        err = uart_set_rx_timeout(TRS_UART, RX_TIMEOUT_SYMBOLS);
    }
    if (err == ESP_OK) {
        err = uart_set_rx_full_threshold(TRS_UART, RX_FULL_THRESHOLD);
    }
    if (err == ESP_OK && xTaskCreatePinnedToCore(rx_task, "trs_rx", 3072, NULL, RX_TASK_PRIORITY,
                                                 NULL, RX_TASK_CORE) != pdPASS) {
        err = ESP_ERR_NO_MEM;
    }
    return err;
}
