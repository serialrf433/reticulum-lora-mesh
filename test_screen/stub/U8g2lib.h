// The drawing library: only what goes over the bus, in as many messages as the real one sends.
#pragma once
#include "Wire.h"
enum { U8G2_R0, U8X8_PIN_NONE };
static const uint8_t u8g2_font_7x13B_tr[1] = {}, u8g2_font_6x10_tr[1] = {};
struct U8G2_SSD1306_128X64_NONAME_F_HW_I2C {
    U8G2_SSD1306_128X64_NONAME_F_HW_I2C(int, int, int, int) {}
    void setBusClock(uint32_t) {} void setI2CAddress(int) {}
    void begin() { bus.cut_off = true; Wire.begin(); for (int i = 0; i < 60; i++) bus.message(); }
    void setContrast(int) { bus.message(); } void setPowerSave(int) { bus.message(); }
    void clearBuffer() {} void setFont(const uint8_t*) {} void drawStr(int, int, const char*) {}
    void sendBuffer() { for (int i = 0; i < 56; i++) bus.message(); }
    void updateDisplayArea(int, int, int, int) { for (int i = 0; i < 7; i++) bus.message(); }
};
