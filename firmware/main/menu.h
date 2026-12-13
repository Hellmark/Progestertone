/* The panel's menu: pages of four settings, one under each encoder, drawn
 * on a 128 x 64 screen. Turning an encoder changes its setting by sending
 * the MIDI message a keyboard would; what the screen shows comes from
 * perform_view, so changes from keyboards and presets show too.
 *
 * Encoders, as on the board: 0 top left, 1 top right, 2 bottom left,
 * 3 bottom right. A short push on any of them goes to the next page; a
 * push held for half a second goes back to the first page, except on the
 * Program setting, where it saves the channel into its preset (CC112).
 *
 * Plain C with no ESP-IDF dependency, so it can be checked on a PC. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "perform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MENU_W        128
#define MENU_H        64
#define MENU_FB_SIZE  (MENU_W * MENU_H / 8) /* SSD1306 layout: 8 rows of 128 bytes, bit 0 at the top */
#define MENU_ENCODERS 4

/* Where the menu's MIDI messages go: whole channel messages. */
typedef void (*menu_send_t)(const uint8_t *bytes, int len);

/* duo_mode as the synth was started with (it changes what channel 2 of an
 * engine plays). */
void menu_init(menu_send_t send, bool duo_mode);

/* An encoder has turned by some detents: positive is clockwise. fast: it
 * is being turned quickly, so a setting with many steps moves further.
 * view: as now. now_ms: a millisecond clock. */
void menu_turn(const perform_view_t *view, int encoder, int detents, bool fast, uint32_t now_ms);

/* An encoder's push, let go before the hold time. */
void menu_press(int encoder, uint32_t now_ms);

/* An encoder's push held for the hold time (called once, while still held). */
void menu_hold(const perform_view_t *view, int encoder, uint32_t now_ms);

/* Draws the screen into fb. */
void menu_draw(const perform_view_t *view, uint32_t now_ms, uint8_t fb[MENU_FB_SIZE]);

/* For checks: the page shown (0 = Play) and how many there are. */
int menu_page(void);
int menu_pages(void);

#ifdef __cplusplus
}
#endif
