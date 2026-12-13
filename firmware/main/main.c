/* Progestertone: The_SynthNES's NES synth on an ESP32-S3.
 *
 *   TRS jack (H11L1) --\
 *   BLE MIDI ----------+--> queue --> MIDI task (core 0) --> perform's queue --> audio task (core 1) --> I2S --> PCM5102A
 *   USB MIDI ----------/    controls: what the keyboard's      perform: arpeggiator,  \
 *   (computer or keyboard)   knobs do, knob learn; it also     chords, instruments,    +--> USB sound input
 *                            reads the knobs and the USB       kit, presets
 *                            switch, keeps settings in flash   chips: NES + Game Boy
 *
 * Each MIDI source only puts its messages on the queue, and the MIDI task
 * hands them on to perform's own queue, which the audio task reads before
 * every sample: so the synth's settings have one writer, the audio task,
 * and arpeggio steps and macros are timed to the sample. The audio task has
 * core 1 to itself.
 *
 * The native USB port is one or the other, chosen by a switch when the
 * synth starts: a device for a computer (USB MIDI in and a sound input),
 * or a host for a MIDI keyboard. Flipping the switch restarts the synth in
 * the other mode. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "audio_out.h"
#include "ble_midi.h"
#include "controls.h"
#include "knobs.h"
#include "perform.h"
#include "panel.h"
#include "panel_board.h"
#include "trs_midi_in.h"
#include "usb_device.h"
#include "usb_midi_host.h"

#define MIDI_QUEUE_LEN     256
#define MIDI_TASK_PRIORITY 7
#define MIDI_TASK_CORE     0
#define POLL_MS            5 /* knobs, the switch, the BLE and USB connections */
#define SWITCH_SETTLE_POLLS 20 /* the USB switch must sit in its new place 100 ms */
#define SAVE_AFTER_MS      2000 /* engine and kit channels are saved once they have stopped changing */
#define NVS_NAMESPACE      "chips"
#define NVS_PRESETS        "presets" /* one blob: every user preset */
#define NVS_KNOB_MAPS      "kmaps"   /* one blob: what each keyboard's knobs do */

_Static_assert(CONTROLS_HOST_PORTS == USB_MIDI_HOST_MAX_DEVICES, "a controls port for every USB host slot");

#ifndef CONFIG_PROGESTERTONE_DUO_MODE
#define CONFIG_PROGESTERTONE_DUO_MODE 0
#endif
#ifndef CONFIG_PROGESTERTONE_PANEL_UPSIDE_DOWN
#define CONFIG_PROGESTERTONE_PANEL_UPSIDE_DOWN 0
#endif
#ifndef CONFIG_PROGESTERTONE_PANEL_INVERT
#define CONFIG_PROGESTERTONE_PANEL_INVERT 0
#endif
#ifndef CONFIG_PROGESTERTONE_PANEL_BGR
#define CONFIG_PROGESTERTONE_PANEL_BGR 0
#endif

static const char *TAG = "progestertone";

typedef struct {
    uint8_t src;   /* synth_src_t */
    uint8_t port;  /* controls' CONTROLS_PORT_* */
    uint8_t cable; /* USB-MIDI cable, on the USB host */
    uint8_t len;
    uint8_t bytes[3];
} midi_msg_t;

static QueueHandle_t s_queue;
static volatile uint32_t s_dropped;
static bool s_usb_host; /* the native port is a host for a keyboard, not a device */

static void enqueue(synth_src_t src, int port, uint8_t cable, const uint8_t *bytes, int len)
{
    midi_msg_t m = {.src = (uint8_t)src, .port = (uint8_t)port, .cable = cable, .len = (uint8_t)(len < 3 ? len : 3)};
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
    enqueue(SYNTH_SRC_TRS, CONTROLS_PORT_TRS, 0, bytes, len);
}

static void on_ble_midi(const uint8_t *bytes, int len, void *arg)
{
    (void)arg;
    enqueue(SYNTH_SRC_BLE, CONTROLS_PORT_BLE, 0, bytes, len);
}

static void on_usb_device_midi(const uint8_t *bytes, int len, void *arg)
{
    (void)arg;
    enqueue(SYNTH_SRC_USB, CONTROLS_PORT_USB, 0, bytes, len);
}

static void on_usb_host_midi(int slot, uint8_t cable, const uint8_t *bytes, int len, void *arg)
{
    (void)arg;
    enqueue(SYNTH_SRC_USB, CONTROLS_PORT_HOST + slot, cable, bytes, len);
}

/* The panel board's menu: straight to the synth, past knob learn. */
#define PANEL_PORT 0xFF

#if CONFIG_PROGESTERTONE_PANEL
static void on_panel_midi(const uint8_t *bytes, int len)
{
    enqueue(SYNTH_SRC_SELF, PANEL_PORT, 0, bytes, len);
}
#endif

/* perform's queue is read every sample, so a full one has room again
 * within a millisecond. */
static void to_synth(synth_src_t src, const uint8_t *bytes, int len)
{
    while (!perform_midi(src, bytes, len)) {
        vTaskDelay(1);
    }
}

static void reset_source(synth_src_t src)
{
    while (!perform_midi_reset(src)) {
        vTaskDelay(1);
    }
}

static void all_notes_off(void)
{
    while (!perform_all_notes_off()) {
        vTaskDelay(1);
    }
}

/* ---- the USB mode switch ---- */

#if CONFIG_PROGESTERTONE_USB_SWITCH_GPIO >= 0
/* Closed (to GND) = host. */
static bool switch_says_host(void)
{
    return gpio_get_level(CONFIG_PROGESTERTONE_USB_SWITCH_GPIO) == 0;
}
#endif

static bool usb_mode_at_start(void)
{
#if CONFIG_PROGESTERTONE_USB_SWITCH_GPIO >= 0
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << CONFIG_PROGESTERTONE_USB_SWITCH_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    vTaskDelay(pdMS_TO_TICKS(5)); /* let the pull-up charge the wire */
    return switch_says_host();
#elif CONFIG_PROGESTERTONE_USB_FIXED_HOST
    return true;
#else
    return false;
#endif
}

/* Restarts in the other mode once the switch has settled there. */
static void usb_switch_poll(void)
{
#if CONFIG_PROGESTERTONE_USB_SWITCH_GPIO >= 0
    static int moved;
    if (switch_says_host() == s_usb_host) {
        moved = 0;
        return;
    }
    if (++moved < SWITCH_SETTLE_POLLS) {
        return;
    }
    ESP_LOGI(TAG, "USB switch flipped: restarting as a USB %s", s_usb_host ? "device" : "host");
    all_notes_off();
    vTaskDelay(pdMS_TO_TICKS(20)); /* so the DAC stops on silence, not mid-note */
    esp_restart();
#endif
}

/* ---- the engines' and the kit's MIDI channels, kept in flash ---- */

static void channels_load(uint8_t *nes, uint8_t *gb, uint8_t *kit)
{
    *nes = CONFIG_PROGESTERTONE_NES_CHANNEL;
    *gb = CONFIG_PROGESTERTONE_GB_CHANNEL;
    *kit = CONFIG_PROGESTERTONE_KIT_CHANNEL;
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return; /* never saved: the menuconfig settings */
    }
    uint8_t v;
    if (nvs_get_u8(h, "nes_ch", &v) == ESP_OK && v <= CHIPS_MAX_CHANNEL) {
        *nes = v;
    }
    if (nvs_get_u8(h, "gb_ch", &v) == ESP_OK && v <= CHIPS_MAX_CHANNEL) {
        *gb = v;
    }
    if (nvs_get_u8(h, "kit_ch", &v) == ESP_OK && v <= 16) {
        *kit = v;
    }
    nvs_close(h);
}

static void channels_save(uint8_t nes, uint8_t gb, uint8_t kit)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_u8(h, "nes_ch", nes);
        if (err == ESP_OK) {
            err = nvs_set_u8(h, "gb_ch", gb);
        }
        if (err == ESP_OK) {
            err = nvs_set_u8(h, "kit_ch", kit);
        }
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "could not save the engine channels: %s", esp_err_to_name(err));
    }
}

static void log_channels(uint8_t nes, uint8_t gb, uint8_t kit)
{
    char n[16] = "off", g[16] = "off", k[8] = "none";
    if (nes) {
        snprintf(n, sizeof(n), "%d-%d", nes, nes + 3);
    }
    if (gb) {
        snprintf(g, sizeof(g), "%d-%d", gb, gb + 3);
    }
    if (kit) {
        snprintf(k, sizeof(k), "%d", kit);
    }
    ESP_LOGI(TAG, "MIDI channels: NES %s, Game Boy %s, kit %s", n, g, k);
}

/* Saves the channels a while after CC102, CC103 or CC111 last moved them,
 * so a knob turned through the values writes the flash once, not at every
 * step. */
static void channels_poll(void)
{
    static uint8_t seen[3], saved[3];
    static bool started;
    static TickType_t changed_at;
    uint8_t now[3];
    perform_channels(&now[0], &now[1]);
    now[2] = perform_kit_channel();
    if (!started) {
        started = true;
        memcpy(seen, now, sizeof(now));
        memcpy(saved, now, sizeof(now));
        return;
    }
    if (memcmp(now, seen, sizeof(now)) != 0) {
        memcpy(seen, now, sizeof(now));
        changed_at = xTaskGetTickCount();
        log_channels(now[0], now[1], now[2]);
    } else if (memcmp(now, saved, sizeof(now)) != 0 &&
               xTaskGetTickCount() - changed_at >= pdMS_TO_TICKS(SAVE_AFTER_MS)) {
        channels_save(now[0], now[1], now[2]);
        memcpy(saved, now, sizeof(now));
    }
}

/* ---- user presets, kept in flash ---- */

static uint8_t s_presets[PERFORM_PRESETS][PERFORM_PRESET_SIZE]; /* as in flash */

static void presets_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t size = sizeof(s_presets);
    if (nvs_get_blob(h, NVS_PRESETS, s_presets, &size) == ESP_OK && size == sizeof(s_presets)) {
        int n = 0;
        for (int i = 0; i < PERFORM_PRESETS; i++) {
            perform_preset_load(i, s_presets[i]); /* it checks each one */
            n += s_presets[i][0] != 0;
        }
        ESP_LOGI(TAG, "%d user preset(s)", n);
    } else {
        memset(s_presets, 0, sizeof(s_presets));
    }
    nvs_close(h);
}

/* A preset the player saved (CC112) goes into flash at once: it was asked
 * for, and happens seldom. */
static void presets_poll(void)
{
    int slot;
    uint8_t data[PERFORM_PRESET_SIZE];
    bool changed = false;
    while (perform_preset_saved(&slot, data)) {
        memcpy(s_presets[slot], data, PERFORM_PRESET_SIZE);
        changed = true;
        ESP_LOGI(TAG, "preset %d saved (program %d)", slot + 1, slot + PERFORM_PRESET_FIRST);
    }
    if (!changed) {
        return;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, NVS_PRESETS, s_presets, sizeof(s_presets));
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err == ESP_OK) {
        panel_flash_saved();
    } else {
        ESP_LOGW(TAG, "could not save the presets: %s", esp_err_to_name(err));
    }
}

/* ---- what the keyboards' knobs do, kept in flash ---- */

static void knob_maps_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t size = 0;
    if (nvs_get_blob(h, NVS_KNOB_MAPS, NULL, &size) == ESP_OK && size > 0 && size <= 2048) {
        uint8_t *blob = malloc(size);
        if (blob && nvs_get_blob(h, NVS_KNOB_MAPS, blob, &size) == ESP_OK && !controls_load(blob, size)) {
            ESP_LOGW(TAG, "the saved knob maps don't fit this firmware: starting afresh");
        }
        free(blob);
    }
    nvs_close(h);
}

/* Keyboards coming and going on the USB host, a knob learned (saved at
 * once: it was asked for, and happens seldom), and the LED while learning. */
static void knob_maps_poll(void)
{
    if (s_usb_host) {
        for (int slot = 0; slot < USB_MIDI_HOST_MAX_DEVICES; slot++) {
            char name[CONTROLS_NAME_LEN];
            bool there = usb_midi_host_product(slot, name, sizeof(name));
            int port = CONTROLS_PORT_HOST + slot;
            if (controls_port_name(port, there ? name : NULL) && there) {
                ESP_LOGI(TAG, "keyboard \"%s\": %s", name,
                         controls_port_own_map(port) ? "its own knob map" : "the shared knob map");
            }
        }
    }
    panel_learning(controls_learning());
    if (!controls_changed()) {
        return;
    }
    size_t size;
    const void *blob = controls_blob(&size);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, NVS_KNOB_MAPS, blob, size);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "knob learned");
        panel_flash_saved();
    } else {
        ESP_LOGW(TAG, "could not save the knob maps: %s", esp_err_to_name(err));
    }
}

/* Whether the USB side has something attached: a computer that is awake,
 * or at least one keyboard. */
static int usb_attached(void)
{
    return s_usb_host ? usb_midi_host_devices() : (usb_device_connected() ? 1 : 0);
}

static void midi_task(void *arg)
{
    (void)arg;
    bool ble_was_connected = false;
    int usb_was_attached = 0;
    uint32_t dropped_reported = 0;
    TickType_t last_poll = xTaskGetTickCount();
    midi_msg_t m;
    for (;;) {
        if (xQueueReceive(s_queue, &m, pdMS_TO_TICKS(POLL_MS)) == pdTRUE) {
            if (m.port == PANEL_PORT) {
                to_synth((synth_src_t)m.src, m.bytes, m.len);
            } else {
                controls_midi(m.port, m.cable, (synth_src_t)m.src, m.bytes, m.len);
            }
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
            reset_source(SYNTH_SRC_BLE);
            all_notes_off();
        }
        ble_was_connected = ble_connected;

        /* Same for USB: the computer went away or to sleep, or a keyboard
         * was unplugged. */
        int usb_now = usb_attached();
        if (usb_now < usb_was_attached) {
            reset_source(SYNTH_SRC_USB);
            all_notes_off();
        }
        usb_was_attached = usb_now;
        usb_switch_poll();
        channels_poll();
        presets_poll();
        knob_maps_poll();

        if (s_dropped != dropped_reported) {
            dropped_reported = s_dropped;
            ESP_LOGW(TAG, "MIDI queue full: %lu message(s) dropped so far", (unsigned long)dropped_reported);
        }
    }
}

#if CONFIG_PROGESTERTONE_PANEL
static void panel_board_start_from_config(void)
{
    panel_board_config_t cfg = {
#if CONFIG_PROGESTERTONE_PANEL_SCREEN_ST7789
        .screen = PANEL_SCREEN_ST7789,
        .st7789 = {
            .mosi_gpio = CONFIG_PROGESTERTONE_PANEL_MOSI_GPIO,
            .sclk_gpio = CONFIG_PROGESTERTONE_PANEL_SCLK_GPIO,
            .dc_gpio = CONFIG_PROGESTERTONE_PANEL_DC_GPIO,
            .cs_gpio = CONFIG_PROGESTERTONE_PANEL_CS_GPIO,
            .reset_gpio = CONFIG_PROGESTERTONE_PANEL_RST_GPIO,
            .backlight_gpio = CONFIG_PROGESTERTONE_PANEL_BL_GPIO,
            .spi_mode = CONFIG_PROGESTERTONE_PANEL_SPI_MODE,
            .spi_hz = CONFIG_PROGESTERTONE_PANEL_SPI_MHZ * 1000000,
            .short_side = CONFIG_PROGESTERTONE_PANEL_SHORT_SIDE,
            .long_side = CONFIG_PROGESTERTONE_PANEL_LONG_SIDE,
            .gap = CONFIG_PROGESTERTONE_PANEL_GAP,
            .upside_down = CONFIG_PROGESTERTONE_PANEL_UPSIDE_DOWN,
            .invert = CONFIG_PROGESTERTONE_PANEL_INVERT,
            .bgr = CONFIG_PROGESTERTONE_PANEL_BGR,
            .text_rgb = CONFIG_PROGESTERTONE_PANEL_TEXT_COLOR,
            .back_rgb = CONFIG_PROGESTERTONE_PANEL_BACK_COLOR,
        },
#else
        .screen = PANEL_SCREEN_SSD1306,
        .sda_gpio = CONFIG_PROGESTERTONE_PANEL_SDA_GPIO,
        .scl_gpio = CONFIG_PROGESTERTONE_PANEL_SCL_GPIO,
        .i2c_address = CONFIG_PROGESTERTONE_PANEL_I2C_ADDRESS,
#endif
        .encoders = CONFIG_PROGESTERTONE_PANEL_ENCODERS,
        .a_gpio = {CONFIG_PROGESTERTONE_PANEL_ENC1_A_GPIO},
        .b_gpio = {CONFIG_PROGESTERTONE_PANEL_ENC1_B_GPIO},
        .push_gpio = {CONFIG_PROGESTERTONE_PANEL_ENC1_PUSH_GPIO},
        .counts_per_detent = CONFIG_PROGESTERTONE_PANEL_COUNTS_PER_DETENT,
        .duo_mode = CONFIG_PROGESTERTONE_DUO_MODE,
        .send = on_panel_midi,
    };
#if CONFIG_PROGESTERTONE_PANEL_ENCODERS >= 2
    cfg.a_gpio[1] = CONFIG_PROGESTERTONE_PANEL_ENC2_A_GPIO;
    cfg.b_gpio[1] = CONFIG_PROGESTERTONE_PANEL_ENC2_B_GPIO;
    cfg.push_gpio[1] = CONFIG_PROGESTERTONE_PANEL_ENC2_PUSH_GPIO;
#endif
#if CONFIG_PROGESTERTONE_PANEL_ENCODERS >= 3
    cfg.a_gpio[2] = CONFIG_PROGESTERTONE_PANEL_ENC3_A_GPIO;
    cfg.b_gpio[2] = CONFIG_PROGESTERTONE_PANEL_ENC3_B_GPIO;
    cfg.push_gpio[2] = CONFIG_PROGESTERTONE_PANEL_ENC3_PUSH_GPIO;
#endif
#if CONFIG_PROGESTERTONE_PANEL_ENCODERS >= 4
    cfg.a_gpio[3] = CONFIG_PROGESTERTONE_PANEL_ENC4_A_GPIO;
    cfg.b_gpio[3] = CONFIG_PROGESTERTONE_PANEL_ENC4_B_GPIO;
    cfg.push_gpio[3] = CONFIG_PROGESTERTONE_PANEL_ENC4_PUSH_GPIO;
#endif
    esp_err_t err = panel_board_start(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel board: %s", esp_err_to_name(err));
    }
}
#endif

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
    s_usb_host = usb_mode_at_start();
    s_queue = xQueueCreate(MIDI_QUEUE_LEN, sizeof(midi_msg_t));
    ESP_ERROR_CHECK(s_queue ? ESP_OK : ESP_ERR_NO_MEM);

    uint8_t nes_ch, gb_ch, kit_ch;
    channels_load(&nes_ch, &gb_ch, &kit_ch);
    perform_init(CONFIG_PROGESTERTONE_DUO_MODE, nes_ch, gb_ch, kit_ch);
    presets_load();
    controls_init(to_synth);
    knob_maps_load();
    log_channels(nes_ch, gb_ch, kit_ch);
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
    if (s_usb_host) {
        ESP_ERROR_CHECK(usb_midi_host_start(on_usb_host_midi, NULL));
    } else {
        ESP_ERROR_CHECK(usb_device_start(CONFIG_PROGESTERTONE_USB_NAME, on_usb_device_midi, NULL));
    }
    ESP_ERROR_CHECK(ble_midi_init(CONFIG_PROGESTERTONE_BLE_NAME, CONFIG_PROGESTERTONE_BLE_SHORT_NAME, on_ble_midi, NULL));
    ESP_ERROR_CHECK(panel_start());
#if CONFIG_PROGESTERTONE_PANEL
    panel_board_start_from_config();
#endif
}
