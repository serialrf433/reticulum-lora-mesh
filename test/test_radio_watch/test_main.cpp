// Host unit tests for noticing a radio that has stopped answering.
//
//   pio test -e native -f test_radio_watch

#include <unity.h>
#include "radio_watch.h"

using namespace mesh;

void setUp() {}
void tearDown() {}

static int w(bool waiting, uint32_t t0, uint32_t limit, uint32_t now, bool irq, bool refused) {
    return (int)radio_watch(waiting, t0, limit, now, irq, refused);
}

static void test_waits_until_overdue() {
    TEST_ASSERT_EQUAL((int)RadioWatch::WAIT,    w(true, 1000, 500, 1499, false, false));
    TEST_ASSERT_EQUAL((int)RadioWatch::RECOVER, w(true, 1000, 500, 1500, false, false));
    TEST_ASSERT_EQUAL((int)RadioWatch::WAIT,    w(false, 0, 500, 999999, false, false));   // listening has no end
}
static void test_missed_edge_is_not_a_fault() {
    TEST_ASSERT_EQUAL((int)RadioWatch::SERVICE, w(true, 1000, 500, 1500, true, false));
    TEST_ASSERT_EQUAL((int)RadioWatch::WAIT,    w(true, 1000, 500, 1100, true, false));    // the normal path has it
}
static void test_refused_command_recovers_at_once() {
    TEST_ASSERT_EQUAL((int)RadioWatch::RECOVER, w(false, 0, 500, 1, false, true));
    TEST_ASSERT_EQUAL((int)RadioWatch::RECOVER, w(true, 0, 500, 1, true, true));
}
static void test_clock_wrap() {
    TEST_ASSERT_EQUAL((int)RadioWatch::WAIT,    w(true, 0xFFFFFF00u, 500, 0x00000010u, false, false));
    TEST_ASSERT_EQUAL((int)RadioWatch::RECOVER, w(true, 0xFFFFFF00u, 500, 0x00000100u, false, false));
}
// The limit is always well over what a healthy radio needs, from the fastest to the slowest setting.
static void test_limits() {
    for (uint32_t air = 5; air < 20000; air = air * 2 + 1) TEST_ASSERT_TRUE(radio_tx_limit_ms(air) >= air + air / 2 + 200);
    const uint32_t bw[] = {7810, 62500, 250000, 500000};
    for (uint8_t sf = 5; sf <= 12; sf++) for (uint32_t b : bw) {
        uint32_t scan = (uint32_t)((8ull * 1000u << sf) / b);
        TEST_ASSERT_TRUE(radio_cad_limit_ms(sf, b) >= 3 * scan + 100);
    }
    TEST_ASSERT_EQUAL(165, radio_cad_limit_ms(7, 62500));
}

static void test_transmitter_that_fails_keeps_quiet() {
    TxGuard g;
    TEST_ASSERT_TRUE(g.may_send(0));
    for (int i = 0; i < TxGuard::FAILS_MAX - 1; i++) g.failed(1000);
    TEST_ASSERT_TRUE(g.may_send(1000));                     // a few failures are ordinary
    g.sent(); TEST_ASSERT_EQUAL(0, g.fails());              // and one good frame forgets them
    for (int i = 0; i < TxGuard::FAILS_MAX; i++) g.failed(1000);
    TEST_ASSERT_TRUE(g.quiet()); TEST_ASSERT_EQUAL(1, g.holds());
    TEST_ASSERT_FALSE(g.may_send(1000 + TxGuard::QUIET_MIN_MS - 1));
    TEST_ASSERT_TRUE(g.may_send(1000 + TxGuard::QUIET_MIN_MS));          // one try
    g.sent();
    TEST_ASSERT_FALSE(g.quiet()); TEST_ASSERT_EQUAL(0, g.pause_ms());
    TEST_ASSERT_TRUE(g.may_send(1000 + TxGuard::QUIET_MIN_MS + 1));
}
static void test_quiet_pause_doubles_to_a_limit() {
    TxGuard g; uint32_t now = 0xFFFFF000u;                  // across the clock's wrap
    for (int i = 0; i < TxGuard::FAILS_MAX; i++) g.failed(now);
    uint32_t want = TxGuard::QUIET_MIN_MS;
    for (int round = 0; round < 8; round++) {
        TEST_ASSERT_EQUAL_UINT32(want, g.pause_ms());
        TEST_ASSERT_FALSE(g.may_send(now + want - 1));
        now += want;
        TEST_ASSERT_TRUE(g.may_send(now));                  // the one try after the pause
        g.failed(now);                                      // fails again: quiet at once, for longer
        TEST_ASSERT_TRUE(g.quiet());
        want = want * 2 > TxGuard::QUIET_MAX_MS ? TxGuard::QUIET_MAX_MS : want * 2;
    }
    TEST_ASSERT_EQUAL_UINT32(TxGuard::QUIET_MAX_MS, g.pause_ms());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_waits_until_overdue);
    RUN_TEST(test_missed_edge_is_not_a_fault);
    RUN_TEST(test_refused_command_recovers_at_once);
    RUN_TEST(test_clock_wrap);
    RUN_TEST(test_limits);
    RUN_TEST(test_transmitter_that_fails_keeps_quiet);
    RUN_TEST(test_quiet_pause_doubles_to_a_limit);
    return UNITY_END();
}
