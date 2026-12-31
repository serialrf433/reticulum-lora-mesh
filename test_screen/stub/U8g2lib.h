// The drawing library: only what goes over the bus, in as many messages as the real one sends.
#pragma once
#include "Wire.h"
enum { U8G2_R0, U8X8_PIN_NONE };
enum { U8X8_MSG_BYTE_INIT = 20, U8X8_MSG_BYTE_START_TRANSFER = 24, U8X8_MSG_BYTE_END_TRANSFER = 25 };
static const uint8_t u8g2_font_7x13B_tr[1] = {}, u8g2_font_6x10_tr[1] = {};
struct u8x8_t { uint8_t (*byte_cb)(u8x8_t*, uint8_t, uint8_t, void*); };
inline uint8_t u8x8_byte_arduino_hw_i2c(u8x8_t*, uint8_t msg, uint8_t, void*) {
    if (msg == U8X8_MSG_BYTE_INIT) { bus.cut_off = true; Wire.begin(); }   // the pins were just made plain inputs
    if (msg == U8X8_MSG_BYTE_END_TRANSFER) bus.message();
    return 1;
}
struct U8G2_SSD1306_128X64_NONAME_F_HW_I2C {
    u8x8_t u{u8x8_byte_arduino_hw_i2c};
    U8G2_SSD1306_128X64_NONAME_F_HW_I2C(int, int, int, int) {}
    u8x8_t* getU8x8() { return &u; }
    void send(int n) { while (n--) { u.byte_cb(&u, U8X8_MSG_BYTE_START_TRANSFER, 0, nullptr); u.byte_cb(&u, U8X8_MSG_BYTE_END_TRANSFER, 0, nullptr); } }
    void setBusClock(uint32_t) {} void setI2CAddress(int) {}
    void begin() { u.byte_cb(&u, U8X8_MSG_BYTE_INIT, 0, nullptr); send(75); }
    void setContrast(int) { send(1); } void setPowerSave(int) { send(1); }
    void clearBuffer() {} void setFont(const uint8_t*) {} void drawStr(int, int, const char*) {}
    void updateDisplayArea(int, int, int, int) { send(7); }
};
