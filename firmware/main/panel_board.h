/* The panel board: a screen (an SSD1306 OLED or an ST7789 color LCD) and
 * up to four push encoders, running the menu (menu.h) in a task of its own. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "menu.h"

typedef enum {
    PANEL_SCREEN_SSD1306, /* 128x64, I2C */
    PANEL_SCREEN_ST7789,  /* color, SPI: the menu at 2x in two colors, sideways */
} panel_screen_t;

typedef struct {
    int mosi_gpio, sclk_gpio, dc_gpio;
    int cs_gpio, reset_gpio, backlight_gpio; /* -1: tied on the module, or none */
    int spi_mode;                            /* 0-3 */
    int spi_hz;
    int short_side, long_side;               /* visible pixels, e.g. 172 and 320 */
    int gap;                                 /* first visible column of the controller's 240 */
    bool invert, bgr;
    uint32_t text_rgb, back_rgb;             /* 0xRRGGBB */
} panel_st7789_config_t;

typedef struct {
    panel_screen_t screen;
    int sda_gpio, scl_gpio;          /* SSD1306 */
    uint8_t i2c_address;             /* SSD1306 */
    bool upside_down;                /* either screen: picture turned 180 degrees */
    panel_st7789_config_t st7789;    /* ST7789 */
    int encoders;                    /* 1-4 */
    int a_gpio[MENU_ENCODERS], b_gpio[MENU_ENCODERS], push_gpio[MENU_ENCODERS];
    int counts_per_detent;           /* 4 for the usual EC11 */
    bool duo_mode;
    menu_send_t send;                /* where the menu's MIDI goes; called from the panel's task */
} panel_board_config_t;

/* Sets up the screen and encoders and starts the panel's task. An SSD1306
 * that doesn't answer is logged and the encoders still work; an ST7789
 * can't answer (no MISO), so it is always taken to be there. */
esp_err_t panel_board_start(const panel_board_config_t *config);
