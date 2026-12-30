// Host unit tests for the ping codec and its waiting list (lib/mesh/ping.h).
//
//   pio test -e native

#include <unity.h>
#include <stdio.h>
#include "ping.h"

using namespace mesh;

static const node_id_t A = nid_from_u32(0xA1A2A3A4u), B = nid_from_u32(0xB1B2B3B4u), C = nid_from_u32(0xC1C2C3C4u);

// The golden bytes of a ping after one relay: part of the radio format (docs/wire-format.md).
static void test_wire_bytes() {
    uint8_t m[PING_MAX_BYTES];
    uint16_t n = ping_build_ask(0x1234, m, sizeof(m));
    TEST_ASSERT_EQUAL_UINT16(5, n);
    n = ping_add(m, n, sizeof(m), B, -97.4f, -3.6f, true);
    uint8_t want[] = { 0x01, 0x34, 0x12, 0x01, 0x00, B.b[0], B.b[1], B.b[2], B.b[3], 0x80 | 97, (uint8_t)(int8_t)-4 };
    TEST_ASSERT_EQUAL_UINT16(sizeof(want), n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, m, n);
}

// Out over B to C, back over B to A: both ways end up in the answer, in the order travelled.
static void test_both_ways() {
    uint8_t m[PING_MAX_BYTES];
    uint16_t n = ping_build_ask(7, m, sizeof(m));
    n = ping_add(m, n, sizeof(m), B, -80, 5, false);
    n = ping_add(m, n, sizeof(m), C, -101, -7, false);
    TEST_ASSERT_TRUE(ping_answer(m, n));
    TEST_ASSERT_FALSE(ping_answer(m, n));                 // an answer is not answered again
    n = ping_add(m, n, sizeof(m), B, -99, -2, true);
    n = ping_add(m, n, sizeof(m), A, -70, 9, false);
    PingMsg p;
    TEST_ASSERT_TRUE(ping_parse(m, n, &p));
    TEST_ASSERT_EQUAL_UINT8(PING_ANSWER, p.op);
    TEST_ASSERT_EQUAL_UINT16(7, p.seq);
    TEST_ASSERT_EQUAL_UINT8(2, p.n_out);
    TEST_ASSERT_EQUAL_UINT8(2, p.n_back);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(B.b, p.out[0].id, 4);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(C.b, p.out[1].id, 4);
    TEST_ASSERT_EQUAL_INT16(-101, p.out[1].rssi);
    TEST_ASSERT_EQUAL_INT8(-7, p.out[1].snr);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(B.b, p.back[0].id, 4);
    TEST_ASSERT_TRUE(p.back[0].blind);
    TEST_ASSERT_FALSE(p.back[1].blind);
    TEST_ASSERT_EQUAL_INT16(-70, p.back[1].rssi);
    TEST_ASSERT_EQUAL_INT8(9, p.back[1].snr);

    char t[80];
    ping_way_text(m, true, t, sizeof(t));
    char want[80];
    snprintf(want, sizeof(want), "%02X%02X%02X%02X/-99/-2b,%02X%02X%02X%02X/-70/9", B.b[0], B.b[1], B.b[2], B.b[3], A.b[0], A.b[1], A.b[2], A.b[3]);
    TEST_ASSERT_EQUAL_STRING(want, t);
    uint8_t q[PING_HEAD];
    ping_build_ask(1, q, sizeof(q));
    ping_way_text(q, false, t, sizeof(t));
    TEST_ASSERT_EQUAL_STRING("-", t);
    // the longest way with the longest readings fits the text a node prints it with
    n = ping_build_ask(1, m, sizeof(m));
    for (uint8_t i = 0; i < PING_MAX_HOPS; i++) n = ping_add(m, n, sizeof(m), nid_from_u32(0xFFFFFFFFu), -127, -127, true);
    char big[PING_WAY_TEXT];
    TEST_ASSERT_EQUAL_INT(PING_MAX_HOPS * 20 - 1, ping_way_text(m, false, big, sizeof(big)));
}

// Readings outside what one byte holds are held at the ends, not wrapped.
static void test_signal_limits() {
    uint8_t m[PING_MAX_BYTES];
    uint16_t n = ping_build_ask(1, m, sizeof(m));
    n = ping_add(m, n, sizeof(m), B, -140, -200, false);
    n = ping_add(m, n, sizeof(m), C, 6, 300, false);
    PingMsg p;
    TEST_ASSERT_TRUE(ping_parse(m, n, &p));
    TEST_ASSERT_EQUAL_INT16(-127, p.out[0].rssi);
    TEST_ASSERT_EQUAL_INT8(-127, p.out[0].snr);
    TEST_ASSERT_FALSE(p.out[0].blind);
    TEST_ASSERT_EQUAL_INT16(0, p.out[1].rssi);
    TEST_ASSERT_EQUAL_INT8(127, p.out[1].snr);
}

// A full list: the message keeps its length and still travels. The longest fits one frame.
static void test_full_list() {
    uint8_t m[PING_MAX_BYTES + PING_ENTRY];
    uint16_t n = ping_build_ask(1, m, sizeof(m));
    for (uint8_t i = 0; i < PING_MAX_HOPS; i++) n = ping_add(m, n, sizeof(m), B, -90, 1, false);
    TEST_ASSERT_EQUAL_UINT16(PING_HEAD + PING_MAX_HOPS * PING_ENTRY, n);
    TEST_ASSERT_EQUAL_UINT16(n, ping_add(m, n, sizeof(m), C, -90, 1, false));
    TEST_ASSERT_TRUE(ping_answer(m, n));
    for (uint8_t i = 0; i < PING_MAX_HOPS; i++) n = ping_add(m, n, sizeof(m), C, -90, 1, false);
    TEST_ASSERT_EQUAL_UINT16(PING_MAX_BYTES, n);
    TEST_ASSERT_EQUAL_UINT16(n, ping_add(m, n, sizeof(m), C, -90, 1, false));
    TEST_ASSERT_TRUE(PING_MAX_BYTES <= 255 - 41);          // MAX_PAYLOAD - HEADER_BYTES
    // no room in the buffer: unchanged as well
    uint8_t s[PING_HEAD + 2];
    uint16_t k = ping_build_ask(1, s, sizeof(s));
    TEST_ASSERT_EQUAL_UINT16(k, ping_add(s, k, sizeof(s), B, -90, 1, false));
}

static void test_rejects_malformed() {
    uint8_t m[PING_MAX_BYTES];
    PingMsg p;
    uint16_t n = ping_build_ask(1, m, sizeof(m));
    n = ping_add(m, n, sizeof(m), B, -90, 1, false);
    TEST_ASSERT_FALSE(ping_parse(m, n - 1, &p));           // cut short
    TEST_ASSERT_FALSE(ping_parse(m, n + 1, &p));           // bytes after the end
    TEST_ASSERT_EQUAL_UINT16(0, ping_add(m, 3, sizeof(m), B, -90, 1, false));
    m[0] = 3; TEST_ASSERT_FALSE(ping_parse(m, n, &p));     // no such op
    m[0] = PING_ASK; m[3] = PING_MAX_HOPS + 1; TEST_ASSERT_FALSE(ping_parse(m, n, &p));
    m[3] = 0; m[4] = 1; TEST_ASSERT_FALSE(ping_parse(m, n, &p));   // a ping with a way back
    TEST_ASSERT_EQUAL_UINT16(0, ping_build_ask(1, m, 4));
}

static void test_waiting_list() {
    PingWait w;
    uint32_t took = 0;
    uint16_t s1 = w.sent(B, 1000);
    TEST_ASSERT_TRUE(s1 != 0);
    TEST_ASSERT_FALSE(w.answered(C, s1, 1500, &took));     // from another node
    TEST_ASSERT_FALSE(w.answered(B, (uint16_t)(s1 + 1), 1500, &took));
    TEST_ASSERT_TRUE(w.answered(B, s1, 1750, &took));
    TEST_ASSERT_EQUAL_UINT32(750, took);
    TEST_ASSERT_FALSE(w.answered(B, s1, 1800, &took));     // once only

    uint16_t s[PING_PENDING];
    for (uint8_t i = 0; i < PING_PENDING; i++) { s[i] = w.sent(C, 2000 + i); TEST_ASSERT_TRUE(s[i] != 0); }
    TEST_ASSERT_EQUAL_UINT16(0, w.sent(C, 2100));          // too many waiting
    node_id_t to; uint16_t seq;
    TEST_ASSERT_FALSE(w.expired(2000 + PING_TIMEOUT_MS - 1, &to, &seq));
    TEST_ASSERT_TRUE(w.expired(2000 + PING_TIMEOUT_MS, &to, &seq));
    TEST_ASSERT_TRUE(to == C);
    TEST_ASSERT_EQUAL_UINT16(s[0], seq);
    TEST_ASSERT_FALSE(w.answered(C, s[0], 2000 + PING_TIMEOUT_MS + 1, &took));   // too late
    TEST_ASSERT_TRUE(w.sent(B, 2000 + PING_TIMEOUT_MS) != 0);                    // a place is free again
}

void setUp() {}
void tearDown() {}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_wire_bytes);
    RUN_TEST(test_both_ways);
    RUN_TEST(test_signal_limits);
    RUN_TEST(test_full_list);
    RUN_TEST(test_rejects_malformed);
    RUN_TEST(test_waiting_list);
    return UNITY_END();
}
