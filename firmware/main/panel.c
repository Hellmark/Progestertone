/* Buttons:
 *   pairing button or BOOT, pressed  -> open the pairing window
 *   pairing button held 5 s          -> forget every paired device
 * BOOT can't forget: holding it through a reset means "flash me", and a
 * slip shouldn't cost every pairing.
 *
 * LED (one WS2812):
 *   three red flashes   -> paired devices forgotten
 *   a green flash       -> a preset was saved
 *   fast blue blink     -> pairing window open
 *   steady blue         -> a device is connected
 *   slow blue blink     -> nothing paired yet: any device can connect
 *   off                 -> waiting for a paired device */
#include "panel.h"

#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include "led_strip.h"
#include "ble_midi.h"

#define BOOT_GPIO        0
#define POLL_MS          10
#define DEBOUNCE_POLLS   3
#define FORGET_HOLD_MS   5000
#define FORGET_FLASH_MS  1500
#define SAVED_FLASH_MS   300
#define LED_LEVEL        24 /* of 255: the bare LED is very bright */
#define TASK_PRIORITY    3

static const char *TAG = "panel";

typedef struct {
    int gpio;
    bool pressed;     /* debounced */
    int count;        /* polls the raw level has disagreed with pressed */
    uint32_t down_ms; /* when it was pressed */
    bool forgot;      /* already forgot during this press */
} button_t;

static led_strip_handle_t s_led;
static volatile uint32_t s_saved_ms; /* when panel_flash_saved last asked; 0 = never */
static volatile bool s_learning;     /* knob learn is held */

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static esp_err_t button_init(button_t *b, int gpio)
{
    *b = (button_t){.gpio = gpio};
    if (gpio < 0) {
        return ESP_OK;
    }
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    return gpio_config(&cfg);
}

/* Returns true on the poll the button becomes pressed. */
static bool button_poll(button_t *b, uint32_t ms)
{
    if (b->gpio < 0) {
        return false;
    }
    bool raw = gpio_get_level(b->gpio) == 0; /* buttons pull to ground */
    if (raw == b->pressed) {
        b->count = 0;
        return false;
    }
    if (++b->count < DEBOUNCE_POLLS) {
        return false;
    }
    b->count = 0;
    b->pressed = raw;
    if (raw) {
        b->down_ms = ms;
        b->forgot = false;
    }
    return raw;
}

static esp_err_t led_init(void)
{
#if CONFIG_PROGESTERTONE_LED_GPIO >= 0
    const led_strip_config_t strip = {
        .strip_gpio_num = CONFIG_PROGESTERTONE_LED_GPIO,
        .max_leds = 1,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
    };
    const led_strip_rmt_config_t rmt = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
    };
    esp_err_t err = led_strip_new_rmt_device(&strip, &rmt, &s_led);
    if (err == ESP_OK) {
        err = led_strip_clear(s_led);
    }
    return err;
#else
    return ESP_OK;
#endif
}

/* 0xRRGGBB at full scale; dimmed here. */
static void led_set(uint32_t rgb)
{
    if (s_led) {
        led_strip_set_pixel(s_led, 0, ((rgb >> 16) & 0xFF) * LED_LEVEL / 255,
                            ((rgb >> 8) & 0xFF) * LED_LEVEL / 255, (rgb & 0xFF) * LED_LEVEL / 255);
        led_strip_refresh(s_led);
    }
}

static uint32_t led_color(uint32_t ms, uint32_t forgot_ms, bool forgot_recently)
{
    const uint32_t red = 0xFF0000, blue = 0x0000FF, green = 0x00FF00, yellow = 0xFFC000;
    uint32_t saved = s_saved_ms;
    if (saved && ms - saved < SAVED_FLASH_MS) {
        return green;
    }
    if (s_learning) {
        return yellow;
    }
    if (forgot_recently) {
        return ((ms - forgot_ms) / 250) % 2 == 0 ? red : 0;
    }
    ble_midi_status_t st = ble_midi_status();
    if (st.pairing) {
        return (ms / 125) % 2 == 0 ? blue : 0;
    }
    if (st.connected) {
        return blue;
    }
    if (!st.bonded) {
        return (ms / 500) % 2 == 0 ? blue : 0;
    }
    return 0;
}

static void panel_task(void *arg)
{
    (void)arg;
    button_t pair, boot;
    button_init(&pair, CONFIG_PROGESTERTONE_PAIR_GPIO);
    button_init(&boot, BOOT_GPIO);
    uint32_t forgot_ms = 0;
    bool forgot_recently = false;
    uint32_t shown = 0xFFFFFFFF;

    for (;;) {
        uint32_t ms = now_ms();
        bool pressed = button_poll(&pair, ms);
        pressed |= button_poll(&boot, ms);
        if (pressed) {
            ble_midi_open_pairing(CONFIG_PROGESTERTONE_PAIR_SECONDS);
        }
        if (pair.pressed && !pair.forgot && ms - pair.down_ms >= FORGET_HOLD_MS) {
            pair.forgot = true;
            ble_midi_forget_all();
            forgot_ms = ms;
            forgot_recently = true;
        }
        if (forgot_recently && ms - forgot_ms >= FORGET_FLASH_MS) {
            forgot_recently = false;
        }

        uint32_t color = led_color(ms, forgot_ms, forgot_recently);
        if (color != shown) {
            led_set(color);
            shown = color;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

void panel_flash_saved(void)
{
    uint32_t ms = now_ms();
    s_saved_ms = ms ? ms : 1;
}

void panel_learning(bool on)
{
    s_learning = on;
}

esp_err_t panel_start(void)
{
    esp_err_t err = led_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "status LED on GPIO%d not working: %s", CONFIG_PROGESTERTONE_LED_GPIO, esp_err_to_name(err));
        s_led = NULL; /* carry on without it */
    }
    if (xTaskCreate(panel_task, "panel", 3072, NULL, TASK_PRIORITY, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
