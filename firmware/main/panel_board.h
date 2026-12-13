/* The panel board: an SSD1306 screen and up to four push encoders,
 * running the menu (menu.h) in a task of its own. */
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "menu.h"

typedef struct {
    int sda_gpio, scl_gpio;
    uint8_t i2c_address;
    int encoders;                    /* 1-4 */
    int a_gpio[MENU_ENCODERS], b_gpio[MENU_ENCODERS], push_gpio[MENU_ENCODERS];
    int counts_per_detent;           /* 4 for the usual EC11 */
    bool duo_mode;
    menu_send_t send;                /* where the menu's MIDI goes; called from the panel's task */
} panel_board_config_t;

/* Sets up the screen and encoders and starts the panel's task. A screen
 * that doesn't answer is logged and the encoders still work. */
esp_err_t panel_board_start(const panel_board_config_t *config);
