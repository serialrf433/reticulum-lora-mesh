// Pins and time, simulated: enough of Arduino to run src/radio_hal.cpp on a PC.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define RISING 1
#define IRAM_ATTR
enum { D0 = 200, D1, D2, D3, D4, D5, D6, D7, D8, D9, D10, D11, D12, D13, D14, D15,
       PIN_SPI_SCK, PIN_SPI_MOSI, PIN_SPI_MISO };
struct Pins { int mode[256]; int level[256]; int pulled[256]; };   // pulled: what the board does to a pin left alone
extern Pins pins;
extern uint32_t now_ms;
inline void pinMode(int p, int m) { pins.mode[p] = m; }
inline void digitalWrite(int p, int v) { pins.level[p] = v; }
inline int  digitalRead(int p) { return pins.mode[p] == OUTPUT ? pins.level[p] : pins.pulled[p]; }
inline uint32_t millis() { return now_ms; }
inline void delay(uint32_t ms) { now_ms += ms; }
inline long random(long lo, long) { return lo; }
