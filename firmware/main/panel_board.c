#include "panel_board.h"

#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/pulse_cnt.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_ssd1306.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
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
#define LCD_HOST       SPI2_HOST
#define PX_BYTES       (MENU_W * 2 * 16 * 2) /* one 8-row strip at 2x in RGB565: 256 x 16 pixels */
#define PX_WAIT_MS     200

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

/* ST7789: the strip being sent (DMA), free again once sent; where the
 * menu's picture sits and how big; its two colors, high byte first. */
static uint8_t *s_px;
static SemaphoreHandle_t s_px_free;
static int s_scale = 1, s_x0, s_y0;
static uint8_t s_text[2], s_back[2];

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static esp_err_t ssd1306_init(void)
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
    if (err == ESP_OK && s_cfg.upside_down) {
        /* the driver's init leaves both mirrors off; both on turns the picture round */
        err = esp_lcd_panel_mirror(s_screen, true, true);
    }
    if (err == ESP_OK) {
        err = esp_lcd_panel_disp_on_off(s_screen, true);
    }
    if (err != ESP_OK) {
        s_screen = NULL;
    }
    return err;
}

static void rgb565(uint32_t rgb, uint8_t out[2])
{
    uint16_t v = (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
    out[0] = (uint8_t)(v >> 8);
    out[1] = (uint8_t)v;
}

static bool IRAM_ATTR px_sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *edata, void *ctx)
{
    (void)io;
    (void)edata;
    (void)ctx;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_px_free, &woken);
    return woken == pdTRUE;
}

/* Waits for the last strip to be sent, so s_px can be filled again. */
static bool px_take(void)
{
    return xSemaphoreTake(s_px_free, pdMS_TO_TICKS(PX_WAIT_MS)) == pdTRUE;
}

/* Sends s_px to a rectangle; px_sent frees it again. */
static esp_err_t px_send(int x0, int y0, int x1, int y1)
{
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_screen, x0, y0, x1, y1, s_px);
    if (err != ESP_OK) {
        xSemaphoreGive(s_px_free);
    }
    return err;
}

/* The whole screen in the background color. */
static esp_err_t st7789_clear(void)
{
    const int w = s_cfg.st7789.long_side, h = s_cfg.st7789.short_side;
    const int rows = PX_BYTES / (w * 2);
    for (int y = 0; y < h; y += rows) {
        if (!px_take()) {
            return ESP_ERR_TIMEOUT;
        }
        for (int i = 0; i < PX_BYTES; i += 2) {
            s_px[i] = s_back[0];
            s_px[i + 1] = s_back[1];
        }
        esp_err_t err = px_send(0, y, w, y + rows < h ? y + rows : h);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

/* Turned sideways (MV, and MX or MY for which way up), so the long side
 * runs across like the OLED's. Mirroring the 240-column side keeps the
 * gap right only for screens centered in it, as they are (34 + 172 + 34). */
static esp_err_t st7789_init(void)
{
    const panel_st7789_config_t *c = &s_cfg.st7789;
    if (c->long_side < MENU_W || c->short_side < MENU_H) {
        return ESP_ERR_INVALID_ARG;
    }
    s_scale = c->long_side >= 2 * MENU_W && c->short_side >= 2 * MENU_H ? 2 : 1;
    s_x0 = (c->long_side - MENU_W * s_scale) / 2;
    s_y0 = (c->short_side - MENU_H * s_scale) / 2;
    rgb565(c->text_rgb, s_text);
    rgb565(c->back_rgb, s_back);

    if (c->backlight_gpio >= 0) {
        const gpio_config_t bl_cfg = {.pin_bit_mask = 1ULL << c->backlight_gpio, .mode = GPIO_MODE_OUTPUT};
        gpio_config(&bl_cfg);
        gpio_set_level(c->backlight_gpio, 0); /* dark until cleared */
    }
    s_px = heap_caps_malloc(PX_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_px_free = xSemaphoreCreateBinary();
    if (!s_px || !s_px_free) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreGive(s_px_free);

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = c->mosi_gpio,
        .miso_io_num = -1,
        .sclk_io_num = c->sclk_gpio,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = PX_BYTES,
    };
    esp_err_t err = spi_bus_initialize(LCD_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        return err;
    }
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = (gpio_num_t)c->cs_gpio,
        .dc_gpio_num = (gpio_num_t)c->dc_gpio,
        .spi_mode = c->spi_mode,
        .pclk_hz = (unsigned)c->spi_hz,
        .trans_queue_depth = 4,
        .on_color_trans_done = px_sent,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    esp_lcd_panel_io_handle_t io;
    err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io);
    if (err != ESP_OK) {
        return err;
    }
    esp_lcd_panel_dev_config_t dev_cfg = {
        .reset_gpio_num = (gpio_num_t)c->reset_gpio, /* -1: reset by command */
        .rgb_ele_order = c->bgr ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    err = esp_lcd_new_panel_st7789(io, &dev_cfg, &s_screen);
    if (err == ESP_OK) {
        err = esp_lcd_panel_reset(s_screen);
    }
    if (err == ESP_OK) {
        err = esp_lcd_panel_init(s_screen);
    }
    if (err == ESP_OK) {
        err = esp_lcd_panel_invert_color(s_screen, c->invert);
    }
    if (err == ESP_OK) {
        err = esp_lcd_panel_swap_xy(s_screen, true);
    }
    if (err == ESP_OK) {
        err = esp_lcd_panel_mirror(s_screen, !s_cfg.upside_down, s_cfg.upside_down);
    }
    if (err == ESP_OK) {
        err = esp_lcd_panel_set_gap(s_screen, 0, c->gap);
    }
    if (err == ESP_OK) {
        err = st7789_clear();
    }
    if (err == ESP_OK) {
        err = esp_lcd_panel_disp_on_off(s_screen, true);
    }
    if (err != ESP_OK) {
        s_screen = NULL;
        return err;
    }
    if (c->backlight_gpio >= 0) {
        gpio_set_level(c->backlight_gpio, 1);
    }
    return ESP_OK;
}

/* One 8-row strip of the menu's picture (page format: bit n of each byte is
 * row n), in the two colors at s_scale. */
static esp_err_t st7789_strip(int row, const uint8_t *strip)
{
    if (!px_take()) {
        return ESP_ERR_TIMEOUT;
    }
    const int s = s_scale, w = MENU_W * s;
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < MENU_W; x++) {
            const uint8_t *color = (strip[x] >> y) & 1 ? s_text : s_back;
            for (int dy = 0; dy < s; dy++) {
                uint8_t *p = s_px + ((y * s + dy) * w + x * s) * 2;
                for (int dx = 0; dx < s; dx++) {
                    *p++ = color[0];
                    *p++ = color[1];
                }
            }
        }
    }
    const int top = s_y0 + row * 8 * s;
    return px_send(s_x0, top, s_x0 + w, top + 8 * s);
}

static esp_err_t screen_init(void)
{
    return s_cfg.screen == PANEL_SCREEN_ST7789 ? st7789_init() : ssd1306_init();
}

static esp_err_t screen_strip(int row, const uint8_t *strip)
{
    if (s_cfg.screen == PANEL_SCREEN_ST7789) {
        return st7789_strip(row, strip);
    }
    return esp_lcd_panel_draw_bitmap(s_screen, 0, row * 8, MENU_W, row * 8 + 8, strip);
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
            if (screen_strip(row, now) == ESP_OK) {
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
