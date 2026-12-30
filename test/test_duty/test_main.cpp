// The transmit limit (lib/mesh/duty.h).
#include <unity.h>
#include "duty.h"

using namespace mesh;

void setUp() {}
void tearDown() {}

static void test_no_limit_never_holds() {
    DutyLimit d;
    TEST_ASSERT_EQUAL_UINT8(100, d.percent());
    TEST_ASSERT_FALSE(d.limited());
    for (uint32_t t = 0; t < 100000; t += 1000) { TEST_ASSERT_TRUE(d.may_send(t)); d.spent(t, 1000); }
    TEST_ASSERT_EQUAL_UINT32(0, d.held());
    TEST_ASSERT_EQUAL_UINT32(0, d.wait_ms(100000));
}

static void test_values_outside_1_to_100_are_refused() {
    DutyLimit d;
    TEST_ASSERT_FALSE(d.set(0, 0));
    TEST_ASSERT_FALSE(d.set(101, 0));
    TEST_ASSERT_EQUAL_UINT8(100, d.percent());
    TEST_ASSERT_TRUE(d.set(1, 0));
    TEST_ASSERT_TRUE(d.set(100, 0));
}

// 10 %: a full balance is 60 s of airtime; once it is spent the node sends a tenth of the time.
static void test_a_saved_up_burst_then_the_limit() {
    DutyLimit d;
    uint32_t t = 5000;
    TEST_ASSERT_TRUE(d.set(10, t));
    uint32_t sent = 0;
    while (d.may_send(t)) { d.spent(t, 500); sent += 500; t += 500; }     // back to back
    // 60 s saved, plus what was earned while sending it: 60 / 0.9 = 66.7 s
    TEST_ASSERT_UINT32_WITHIN(600, 66700, sent);
    TEST_ASSERT_EQUAL_UINT32(1, d.held());
    // from here on, over ten minutes: a tenth
    uint32_t t0 = t, air = 0;
    while (t - t0 < 600000) { if (d.may_send(t)) { d.spent(t, 500); air += 500; t += 500; } else t += 50; }
    TEST_ASSERT_UINT32_WITHIN(1500, 60000, air);
}

static void test_the_wait_is_what_the_frame_cost() {
    DutyLimit d;
    d.set(50, 0);
    d.spent(0, DUTY_WINDOW_MS / 2);          // all of the balance
    TEST_ASSERT_TRUE(d.may_send(0));         // at zero: one more may go
    d.spent(0, 1000);                        // 1 s of airtime at 50 % is paid off in 2 s
    TEST_ASSERT_FALSE(d.may_send(0));
    TEST_ASSERT_EQUAL_UINT32(2000, d.wait_ms(0));
    TEST_ASSERT_FALSE(d.may_send(1999));
    TEST_ASSERT_TRUE(d.may_send(2000));
}

// Link ACKs are sent whatever the balance (the caller does not ask), and are paid for after.
static void test_acks_are_paid_for_afterwards() {
    DutyLimit d;
    d.set(1, 0);
    d.spent(0, 6000);                        // the full balance at 1 %
    for (int i = 0; i < 10; i++) d.spent(0, 100);
    TEST_ASSERT_FALSE(d.may_send(0));
    TEST_ASSERT_EQUAL_UINT32(100000, d.wait_ms(0));   // 1 s of airtime at 1 %
    // and the debt has a floor: one full balance
    for (int i = 0; i < 1000; i++) d.spent(0, 1000);
    TEST_ASSERT_EQUAL_UINT32(DUTY_WINDOW_MS, d.wait_ms(0));
}

static void test_the_clock_may_wrap() {
    DutyLimit d;
    uint32_t t = 0xFFFFF000u;
    d.set(50, t);
    d.spent(t, DUTY_WINDOW_MS / 2 + 1000);
    TEST_ASSERT_FALSE(d.may_send(t));
    TEST_ASSERT_TRUE(d.may_send(t + 2000));  // past the wrap
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_no_limit_never_holds);
    RUN_TEST(test_values_outside_1_to_100_are_refused);
    RUN_TEST(test_a_saved_up_burst_then_the_limit);
    RUN_TEST(test_the_wait_is_what_the_frame_cost);
    RUN_TEST(test_acks_are_paid_for_afterwards);
    RUN_TEST(test_the_clock_may_wrap);
    return UNITY_END();
}
