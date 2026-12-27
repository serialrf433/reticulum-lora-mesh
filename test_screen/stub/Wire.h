#pragma once
#include "Arduino.h"
struct Bus {
    int screen = 0x3C;              // the address that answers, -1 for none
    bool held_low = false;          // the data line is stuck: every address seems to answer
    uint32_t cost_us = 200;         // for one message
    int slow_messages = -1;         // so many are slow (1 s), -1: cost_us counts
    bool open = false; int messages = 0, after_end = 0;
    void message() { messages++; if (!open) after_end++; if (slow_messages > 0) { slow_messages--; clock_us += 1000000; } else clock_us += cost_us; }
};
extern Bus bus;
struct TwoWire {
    int to = 0;
    void setPins(int, int) {}
    bool begin(int = 0, int = 0) { bus.open = true; return true; }
    void end() { bus.open = false; }
    void beginTransmission(int a) { to = a; }
    int endTransmission() { bus.message(); return bus.held_low || to == bus.screen ? 0 : 2; }
};
extern TwoWire Wire;
