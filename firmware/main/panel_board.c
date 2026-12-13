#include "panel_board.h"

#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/pulse_cnt.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_ssd1306.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TASK_PRIORITY  3
#define TASK_STACK     4096
#define POLL_MS        5
#define REDRAW_MS      40   /* at most 25 pictures a second */
#define DEBOUNCE_POLLS 3    /* a push must read the same this many times */
#define HOLD_MS        500
#define FAST_MS        40   /* clicks closer than this are a quick turn */
#define I2C_HZ         400000
#define COUNT_LIMIT    1000 /* the pulse counter wraps here and the driver adds it up */

static const char *TAG = "panel_board";

typedef struct {
    pcnt_unit_handle_t unit;
    int used;          /* counts already turned into clicks */
    uint32_t last_ms;  /* the last click */
    int push_gpio;
    bool down;         /* debounced */
    int same;          /* polls the raw reading has stayed */
    bool raw;
    uint32_t down_ms;
    bool held;         /* the hold has been passed on for this push */
} encoder_t;

static panel_board_config_t s_cfg;
static encoder_t s_enc[MENU_ENCODERS];
static esp_lcd_panel_handle_t s_screen;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static esp_err_t screen_init(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = -1,
        .sda_io_num = s_cfg.sda_gpio,
        .scl_io_num = s_cfg.scl_gpio,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, /* the modules have their own as well */
    };
    i2c_master_bus_handle_t bus;
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &bus);
    if (err != ESP_OK) {
        return err;
    }
    if (i2c_master_probe(bus, s_cfg.i2c_address, 50) != ESP_OK) {
        ESP_LOGW(TAG, "no screen at 0x%02x on SDA GPIO%d, SCL GPIO%d", s_cfg.i2c_address, s_cfg.sda_gpio, s_cfg.scl_gpio);
        return ESP_ERR_NOT_FOUND;
    }
    esp_lcd_panel_io_i2c_config_t io_cfg = {
        .dev_addr = s_cfg.i2c_address,
        .scl_speed_hz = I2C_HZ,
        .control_phase_bytes = 1,
        .dc_bit_offset = 6, /* the SSD1306's Co/D-C byte */
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    esp_lcd_panel_io_handle_t io;
    err = esp_lcd_new_panel_io_i2c(bus, &io_cfg, &io);
    if (err != ESP_OK) {
        return err;
    }
    esp_lcd_panel_ssd1306_config_t ssd_cfg = {.height = MENU_H};
    esp_lcd_panel_dev_config_t dev_cfg = {
        .bits_per_pixel = 1,
        .reset_gpio_num = -1,
        .vendor_config = &ssd_cfg,
    };
    err = esp_lcd_new_panel_ssd1306(io, &dev_cfg, &s_screen);
    if (err == ESP_OK) {
        err = esp_lcd_panel_reset(s_screen);
    }
    if (err == ESP_OK) {
        err = esp_lcd_panel_init(s_screen);
    }
    if (err == ESP_OK) {
        err = esp_lcd_panel_disp_on_off(s_screen, true);
    }
    if (err != ESP_OK) {
        s_screen = NULL;
    }
    return err;
}

/* Both edges of both pins, as Espressif's rotary encoder example: four
 * counts to a full cycle. */
static esp_err_t encoder_init(encoder_t *e, int a, int b, int push)
{
    pcnt_unit_config_t unit_cfg = {
        .low_limit = -COUNT_LIMIT,
        .high_limit = COUNT_LIMIT,
        .flags.accum_count = 1,
    };
    esp_err_t err = pcnt_new_unit(&unit_cfg, &e->unit);
    if (err != ESP_OK) {
        return err;
    }
    pcnt_glitch_filter_config_t filter = {.max_glitch_ns = 1000};
    pcnt_chan_config_t a_cfg = {.edge_gpio_num = a, .level_gpio_num = b};
    pcnt_chan_config_t b_cfg = {.edge_gpio_num = b, .level_gpio_num = a};
    pcnt_channel_handle_t ca, cb;
    if ((err = pcnt_unit_set_glitch_filter(e->unit, &filter)) != ESP_OK ||
        (err = pcnt_new_channel(e->unit, &a_cfg, &ca)) != ESP_OK ||
        (err = pcnt_new_channel(e->unit, &b_cfg, &cb)) != ESP_OK ||
        (err = pcnt_channel_set_edge_action(ca, PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE)) != ESP_OK ||
        (err = pcnt_channel_set_level_action(ca, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE)) != ESP_OK ||
        (err = pcnt_channel_set_edge_action(cb, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE)) != ESP_OK ||
        (err = pcnt_channel_set_level_action(cb, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE)) != ESP_OK ||
        (err = pcnt_unit_add_watch_point(e->unit, COUNT_LIMIT)) != ESP_OK ||
        (err = pcnt_unit_add_watch_point(e->unit, -COUNT_LIMIT)) != ESP_OK ||
        (err = pcnt_unit_enable(e->unit)) != ESP_OK ||
        (err = pcnt_unit_clear_count(e->unit)) != ESP_OK ||
        (err = pcnt_unit_start(e->unit)) != ESP_OK) {
        return err;
    }
    /* KY-040 modules pull A and B up themselves; a bare EC11 needs ours */
    gpio_pullup_en(a);
    gpio_pullup_en(b);

    const gpio_config_t push_cfg = {
        .pin_bit_mask = 1ULL << push,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    err = gpio_config(&push_cfg);
    e->push_gpio = push;
    e->raw = e->down = false;
    return err;
}

static void poll_encoders(void)
{
    uint32_t now = now_ms();
    perform_view_t view;
    bool have_view = false;
    for (int i = 0; i < s_cfg.encoders; i++) {
        encoder_t *e = &s_enc[i];

        int count = 0;
        pcnt_unit_get_count(e->unit, &count);
        int clicks = (count - e->used) / s_cfg.counts_per_detent; /* towards 0: half a click waits */
        if (clicks) {
            e->used += clicks * s_cfg.counts_per_detent;
            bool fast = now - e->last_ms < FAST_MS;
            e->last_ms = now;
            if (!have_view) {
                perform_view(&view);
                have_view = true;
            }
            menu_turn(&view, i, clicks, fast, now);
        }

        bool raw = gpio_get_level(e->push_gpio) == 0;
        e->same = raw == e->raw ? e->same + 1 : 0;
        e->raw = raw;
        if (e->same == DEBOUNCE_POLLS && raw != e->down) {
            e->down = raw;
            if (raw) {
                e->down_ms = now;
                e->held = false;
            } else if (!e->held) {
                menu_press(i, now);
            }
        }
        if (e->down && !e->held && now - e->down_ms >= HOLD_MS) {
            e->held = true;
            if (!have_view) {
                perform_view(&view);
                have_view = true;
            }
            menu_hold(&view, i, now);
        }
    }
}

/* Sends the rows of the screen that changed. */
static void redraw(uint8_t *shown, bool *first)
{
    static uint8_t fb[MENU_FB_SIZE];
    perform_view_t view;
    perform_view(&view);
    menu_draw(&view, now_ms(), fb);
    if (!s_screen) {
        return;
    }
    for (int row = 0; row < MENU_H / 8; row++) {
        uint8_t *now = fb + row * MENU_W, *was = shown + row * MENU_W;
        if (*first || memcmp(now, was, MENU_W) != 0) {
            if (esp_lcd_panel_draw_bitmap(s_screen, 0, row * 8, MENU_W, row * 8 + 8, now) == ESP_OK) {
                memcpy(was, now, MENU_W);
            }
        }
    }
    *first = false;
}

static void panel_board_task(void *arg)
{
    (void)arg;
    static uint8_t shown[MENU_FB_SIZE];
    bool first = true;
    TickType_t last_draw = 0;
    for (;;) {
        poll_encoders();
        if (xTaskGetTickCount() - last_draw >= pdMS_TO_TICKS(REDRAW_MS)) {
            last_draw = xTaskGetTickCount();
            redraw(shown, &first);
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

esp_err_t panel_board_start(const panel_board_config_t *config)
{
    s_cfg = *config;
    if (s_cfg.encoders < 1 || s_cfg.encoders > MENU_ENCODERS || s_cfg.counts_per_detent < 1 || !s_cfg.send) {
        return ESP_ERR_INVALID_ARG;
    }
    menu_init(s_cfg.send, s_cfg.duo_mode);
    esp_err_t err = screen_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "screen: %s; going on without it", esp_err_to_name(err));
    }
    for (int i = 0; i < s_cfg.encoders; i++) {
        err = encoder_init(&s_enc[i], s_cfg.a_gpio[i], s_cfg.b_gpio[i], s_cfg.push_gpio[i]);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "encoder %d (GPIO%d/%d/%d): %s", i + 1, s_cfg.a_gpio[i], s_cfg.b_gpio[i],
                     s_cfg.push_gpio[i], esp_err_to_name(err));
            return err;
        }
    }
    if (xTaskCreate(panel_board_task, "panel_board", TASK_STACK, NULL, TASK_PRIORITY, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "screen %s, %d encoder(s)", s_screen ? "on" : "missing", s_cfg.encoders);
    return ESP_OK;
}
