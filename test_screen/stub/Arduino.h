// Just enough of Arduino for include/screen.h, with a clock the simulated bus moves.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
enum { LOW = 0, HIGH = 1, OUTPUT = 1, INPUT_PULLUP = 2, INPUT_PULLDOWN = 3 };
extern uint32_t clock_us;
extern int pins[64];
inline uint32_t millis() { return clock_us / 1000; }
inline void delay(uint32_t ms) { clock_us += ms * 1000; }
inline void delayMicroseconds(uint32_t us) { clock_us += us; }
inline void pinMode(int, int) {}
inline void digitalWrite(int p, int v) { pins[p] = v; }
inline int digitalRead(int p) { return pins[p]; }
