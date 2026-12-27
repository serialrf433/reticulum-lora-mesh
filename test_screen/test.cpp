#include "screen.h"
uint32_t clock_us; int pins[64]; Bus bus; TwoWire Wire;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { bad++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static void fresh(Bus b) { bus = b; clock_us = 0; memset(pins, 0, sizeof pins); }
static void picture(Screen& s) { mesh::StatusLines l{}; s.show(l, millis()); for (int i = 0; i < 9; i++) s.tick(); }

int main() {
    { // a real screen: found, stays, and starts in a blink
        fresh({}); Screen s; s.begin(); CHECK(s.present()); CHECK(millis() < 200); CHECK(pins[21] == HIGH);
        s.message("RLM", "1"); const int n = bus.messages; picture(s); CHECK(bus.messages == n + 8 * 7); CHECK(s.is_on());
    }
    { // none: pins let go, backlight pin low, nothing sent any more
        Bus b; b.screen = -1; fresh(b); Screen s; s.begin(); CHECK(!s.present()); CHECK(!bus.open); CHECK(pins[21] == LOW);
        const int n = bus.messages; s.message("RLM", "1"); picture(s); s.on(false); s.on(true); CHECK(bus.messages == n);
    }
    { // a data line held low answers for every address: no screen
        Bus b; b.held_low = true; fresh(b); Screen s; s.begin(); CHECK(!s.present()); CHECK(millis() < 200);
    }
    { // the Heltec V4 that took two minutes: every message takes a second
        Bus b; b.cost_us = 1000000; fresh(b); Screen s; s.begin(); s.message("RLM", "1"); picture(s); CHECK(!s.present()); CHECK(millis() < 5000);
    }
    for (int n = 0; n < 90; n++) { // a bad contact: the bus fails at any point of the start
        Bus b; b.fails_after = n; fresh(b); Screen s; s.begin(); s.message("RLM", "1"); picture(s); CHECK(!s.present()); CHECK(millis() < 5000);
    }
    { // the bus fails while the node runs: the screen is dropped, after two rows
        fresh({}); Screen s; s.begin(); s.message("RLM", "1"); bus.cost_us = 1000000; const uint32_t t = millis();
        for (int i = 0; i < 20; i++) picture(s);
        CHECK(!s.present()); CHECK(millis() - t < 3000); CHECK(bus.after_end == 0);
    }
    { // held up once, by a write to the flash: the screen stays
        fresh({}); Screen s; s.begin(); bus.slow_messages = 1; picture(s); CHECK(s.present()); picture(s); CHECK(s.is_on());
    }
    { // slow (100 kHz) but healthy
        Bus b; b.cost_us = 1700; fresh(b); Screen s; s.begin(); s.message("RLM", "1"); picture(s); CHECK(s.present());
    }
    puts(bad ? "screen: FAILED" : "screen: all passed"); return bad != 0;
}
