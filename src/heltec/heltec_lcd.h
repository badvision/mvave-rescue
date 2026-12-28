// The Heltec Wireless Tracker V1.1's own display: 80x160 ST7735S on SPI
// (CS38 DC40 MOSI42 SCK41 RST39), rails on Vext36 and BL35.
#pragma once
#include <stdarg.h>
#include <stdint.h>

namespace hlcd {

// Vext and backlight on (BL at ~80 % by PWM), panel reset and initialised.
void init();
// Red/green/blue bands with a few words of text, so the panel and the
// backlight can be confirmed before any status is drawn.
void test_pattern();
// One status line at the bottom of the screen, older lines scrolling up.
void status(const char *fmt, ...);
// Backlight blinks: a "plug now" signal readable without the panel.
void blink(int times);
// A progress bar under the centred status line.
void bar(int done, int total);

}  // namespace hlcd