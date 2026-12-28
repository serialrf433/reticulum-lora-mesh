#pragma once
#include <vector>
#include "Arduino.h"
#define MSBFIRST 1
#define SPI_MODE0 0
struct SPISettings { uint32_t hz; SPISettings(uint32_t h = 0, int = 0, int = 0) : hz(h) {} };
// Every byte sent by hand on the bus is kept, with the level of two watched pins (select lines).
struct SPIClass {
    struct Sent { uint8_t b; int a, c; uint32_t hz; };
    std::vector<Sent> sent; int watch_a = 0, watch_c = 0; uint32_t hz = 0; int open = 0;
    void begin(int = 0, int = 0, int = 0, int = 0) {}
    void setPins(int, int, int) {}
    void beginTransaction(SPISettings s) { hz = s.hz; open++; }
    void endTransaction() { open--; }
    uint8_t transfer(uint8_t b) { sent.push_back({b, pins.level[watch_a], pins.level[watch_c], hz}); return 0xFF; }
};
extern SPIClass SPI;
