// Display of the PicoPad, 320 x 240. Everything is drawn into lcd[][], 1 byte per pixel, and goes
// to the display a few lines at a time, so that the main loop can serve the chip in between.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "font.h"

enum { LCD_W = 320, LCD_H = 240 };

// Colours 0 to 127 are a heat scale for waterfalls
enum { BLACK = 0, GRID = 200, WHITE, GREY, BLUE, SKY, YELLOW, RED, SELECTED };

extern uint8_t lcd[LCD_H][LCD_W];

void lcd_init(void);
void lcd_show(void);  // starts sending; do not draw until lcd_busy() returns false
bool lcd_busy(void);
void lcd_step(void);  // starts the next 8 lines, does not wait
void lcd_dump(void);  // to USB as text, for a screenshot
void lcd_light(bool on);

void fill(int x, int y, int w, int h, int colour);
int text(int x, int y, const char *s, int colour);  // returns where it ends
void text_right(int x, int y, const char *s, int colour);
void header(const char *name, const char *right, int colour);
void bar(int x, int y, int w, int value, int most, int colour);
