// ST7735S driver for the Heltec Wireless Tracker V1.1 through Adafruit's
// library: initR(INITR_MINI160x80_PLUGIN), rotation 1, rails on Vext3/BL21
// before init, SPI on 41/42 with CS38 DC40 RST39. Same hlcd:: API as before.
#include "heltec_lcd.h"

#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <Arduino.h>
#include <SPI.h>
#include <stdarg.h>

#define TFT_CS 38
#define TFT_DC 40
#define TFT_MOSI 42
#define TFT_SCK 41
#define TFT_RST 39
#define TFT_VEXT 3
#define TFT_BL 21
#define LCD_W 80
#define LCD_H 160

namespace hlcd {

static SPIClass tft_spi(HSPI);
static Adafruit_ST7735 tft(&tft_spi, TFT_CS, TFT_DC, TFT_RST);

void status(const char *fmt, ...);

void init() {
    pinMode(TFT_VEXT, OUTPUT);
    digitalWrite(TFT_VEXT, HIGH);  // panel rail before anything else
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, HIGH);    // backlight on even if the PWM fails
    ledcAttach(TFT_BL, 5000, 8);
    ledcWrite(TFT_BL, 204);        // ~80 %
    tft_spi.begin(TFT_SCK, -1, TFT_MOSI, -1);
    tft.initR(INITR_MINI160x80_PLUGIN);
    tft.setRotation(1);
    tft.fillScreen(ST77XX_BLACK);
}

void test_pattern() {
    tft.fillScreen(ST77XX_WHITE);
    delay(300);
    tft.setTextColor(ST77XX_BLACK);
    tft.setTextSize(2);
    tft.setCursor(13, 24);
    tft.print("M-VAVE");
    tft.setCursor(13, 48);
    tft.print("RESCUE");
    // Thick red cross on the right.
    tft.fillRect(123, 8, 14, 64, ST77XX_RED);
    tft.fillRect(104, 33, 52, 14, ST77XX_RED);
    delay(1700);
    tft.fillScreen(ST77XX_BLACK);
    status("No keyboard found");  // never leave the panel blank after the pattern
}

void blink(int times) {
    for (int i = 0; i < times; i++) {
        ledcWrite(TFT_BL, 0);
        delay(150);
        ledcWrite(TFT_BL, 204);
        delay(150);
    }
}

void status(const char *fmt, ...) {
    char line[24];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    int h = tft.height(), w = tft.width();
    tft.fillRect(0, h / 2 - 5, w, 10, ST77XX_BLACK);
    tft.setTextColor(ST77XX_WHITE);
    tft.setTextSize(1);
    tft.setCursor(0, h / 2 - 4);
    tft.print(line);
}

void bar(int done, int total) {
    int h = tft.height(), w = tft.width();
    int y = h / 2 + 6;
    tft.fillRect(0, y, w, 6, ST77XX_BLACK);
    tft.drawRect(0, y, w - 1, 5, ST77XX_WHITE);
    int fill = (w - 3) * done / total;
    if (fill > 0) tft.fillRect(1, y + 1, fill, 3, ST77XX_GREEN);
}

}  // namespace hlcd