// The settings table (lib/mesh/settings.h).
#include <unity.h>
#include "settings.h"

using namespace mesh;

void setUp() {}
void tearDown() {}

static int32_t flag_v = 1, num_v = 100, small_v = 0, signed_v = -9;
static int applied = 0;
static bool set_flag(const uint8_t* v)   { flag_v = v[0]; applied++; return true; }
static bool set_num(const uint8_t* v)    { num_v = v[0]; applied++; return true; }
static bool set_wide(const uint8_t* v)   { small_v = v[0] | (v[1] << 8); applied++; return small_v == 0 || small_v >= 5; }
static bool set_signed(const uint8_t* v) { signed_v = (int8_t)v[0]; applied++; return true; }
static bool set_other(const uint8_t* v)  { applied++; return v[0] == 'x'; }
static bool do_it(const uint8_t*)        { applied++; return true; }
static int32_t now_flag() { return flag_v; }
static int32_t now_num() { return num_v; }
static int32_t now_wide() { return small_v; }
static int32_t now_none() { return SET_UNSAID; }

static const Setting T[] = {
    { 1, SET_ACTION, 0, "restart", 0, 0, do_it, nullptr, nullptr },
    { 13, SET_FLAG, 1, "relay", 0, 1, set_flag, now_flag, "relay on|off" },
    { 15, SET_NUMBER, 1, "duty", 1, 100, set_num, now_num, "duty 1-100" },
    { 3, SET_NUMBER, 2, "beacon", 0, 600, set_wide, now_wide, nullptr },
    { 12, SET_NUMBER, 1, "power", -9, 22, set_signed, nullptr, nullptr },
    { 2, SET_OTHER, 0, "name", 0, 0, set_other, nullptr, nullptr },
    { 14, SET_NUMBER, 1, "rxboost", 0, 2, set_num, now_none, nullptr },
};
static const uint8_t N = sizeof(T) / sizeof(T[0]);

static void test_rows_are_found_by_key_and_name() {
    TEST_ASSERT_EQUAL_STRING("duty", setting_by_key(T, N, 15)->name);
    TEST_ASSERT_EQUAL_UINT8(3, setting_by_name(T, N, "beacon")->key);
    TEST_ASSERT_NULL(setting_by_key(T, N, 99));
    TEST_ASSERT_NULL(setting_by_name(T, N, "dut"));
    TEST_ASSERT_NULL(setting_by_name(T, N, nullptr));
}

static void test_a_value_is_checked_before_it_is_applied() {
    uint8_t v[32] = {0};
    applied = 0;
    v[0] = 2;   TEST_ASSERT_FALSE(setting_apply(setting_by_key(T, N, 13), v));     // a flag is 0 or 1
    v[0] = 0;   TEST_ASSERT_FALSE(setting_apply(setting_by_key(T, N, 15), v));     // below the range
    v[0] = 101; TEST_ASSERT_FALSE(setting_apply(setting_by_key(T, N, 15), v));
    v[0] = 50; v[1] = 1; TEST_ASSERT_FALSE(setting_apply(setting_by_key(T, N, 15), v));   // bytes after a one-byte value
    TEST_ASSERT_FALSE(setting_apply(nullptr, v));                                  // no such key
    TEST_ASSERT_EQUAL_INT(0, applied);                                             // none reached its function
    v[1] = 0;   TEST_ASSERT_TRUE(setting_apply(setting_by_key(T, N, 15), v));
    TEST_ASSERT_EQUAL_INT32(50, num_v);
    v[0] = 0;   TEST_ASSERT_TRUE(setting_apply(setting_by_key(T, N, 13), v));
    TEST_ASSERT_EQUAL_INT32(0, flag_v);
    // two bytes, and a rule of its own on top of the range (0, or 5 and up)
    v[0] = 0x58; v[1] = 0x02; TEST_ASSERT_TRUE(setting_apply(setting_by_key(T, N, 3), v));   // 600
    TEST_ASSERT_EQUAL_INT32(600, small_v);
    v[0] = 0x59; TEST_ASSERT_FALSE(setting_apply(setting_by_key(T, N, 3), v));     // 601
    v[0] = 3; v[1] = 0; TEST_ASSERT_FALSE(setting_apply(setting_by_key(T, N, 3), v));        // in range, refused by the function
    // a signed byte
    memset(v, 0, 32); v[0] = (uint8_t)-9; TEST_ASSERT_TRUE(setting_apply(setting_by_key(T, N, 12), v));
    TEST_ASSERT_EQUAL_INT32(-9, signed_v);
    v[0] = (uint8_t)-10; TEST_ASSERT_FALSE(setting_apply(setting_by_key(T, N, 12), v));
    v[0] = 23; TEST_ASSERT_FALSE(setting_apply(setting_by_key(T, N, 12), v));
    // OTHER: the function decides
    memset(v, 0xFF, 32); TEST_ASSERT_FALSE(setting_apply(setting_by_key(T, N, 2), v));
    v[0] = 'x'; TEST_ASSERT_TRUE(setting_apply(setting_by_key(T, N, 2), v));
    flag_v = 1; num_v = 100; small_v = 0;
}

static void test_console_words() {
    uint8_t v[32];
    const Setting* relay = setting_by_name(T, N, "relay"); const Setting* duty = setting_by_name(T, N, "duty");
    TEST_ASSERT_TRUE(setting_from_text(*relay, "off", v));  TEST_ASSERT_EQUAL_UINT8(0, v[0]);
    TEST_ASSERT_TRUE(setting_from_text(*relay, "on", v));   TEST_ASSERT_EQUAL_UINT8(1, v[0]);
    TEST_ASSERT_TRUE(setting_from_text(*relay, "1", v));
    TEST_ASSERT_FALSE(setting_from_text(*relay, "yes", v));
    TEST_ASSERT_FALSE(setting_from_text(*relay, nullptr, v));
    TEST_ASSERT_TRUE(setting_from_text(*duty, "25", v));    TEST_ASSERT_EQUAL_UINT8(25, v[0]);
    TEST_ASSERT_FALSE(setting_from_text(*duty, "0", v));
    TEST_ASSERT_FALSE(setting_from_text(*duty, "101", v));
    TEST_ASSERT_FALSE(setting_from_text(*duty, "25x", v));
    TEST_ASSERT_FALSE(setting_from_text(*duty, "", v));
    TEST_ASSERT_TRUE(setting_from_text(*setting_by_name(T, N, "beacon"), "600", v));
    TEST_ASSERT_EQUAL_UINT8(0x58, v[0]); TEST_ASSERT_EQUAL_UINT8(0x02, v[1]);
    TEST_ASSERT_TRUE(setting_from_text(*setting_by_name(T, N, "power"), "-9", v)); TEST_ASSERT_EQUAL_UINT8(0xF7, v[0]);
    TEST_ASSERT_TRUE(setting_from_text(*setting_by_name(T, N, "restart"), nullptr, v));
    TEST_ASSERT_FALSE(setting_from_text(*setting_by_name(T, N, "restart"), "now", v));
    TEST_ASSERT_FALSE(setting_from_text(*setting_by_name(T, N, "name"), "abc", v));   // has a command of its own
}

static void test_the_list_in_a_status_reply() {
    flag_v = 0; num_v = 25; small_v = 300;
    uint8_t l[SET_LIST_MAX];
    uint16_t n = settings_list(T, N, l, sizeof(l));
    // relay, duty, beacon; not the action, the ones without `now`, or the one this node has not
    const uint8_t want[] = { 3,  13, 1, 0,  15, 1, 25,  3, 2, 0x2C, 0x01 };
    TEST_ASSERT_EQUAL_UINT16(sizeof(want), n);
    TEST_ASSERT_EQUAL_MEMORY(want, l, n);
    TEST_ASSERT_TRUE(settings_list_ok(l, n));
    TEST_ASSERT_EQUAL_UINT16(0, settings_list(T, N, l, (uint16_t)(n - 1)));        // does not fit: none
    char t[80];
    settings_list_text(T, N, l, n, t, sizeof(t));
    TEST_ASSERT_EQUAL_STRING(" relay=0 duty=25 beacon=300", t);
    flag_v = 1; num_v = 100; small_v = 0;
}

// A newer node's list at an older gateway: what it knows by name, the rest by key.
static void test_a_reader_with_an_older_table() {
    const uint8_t l[] = { 3,  13, 1, 1,  77, 2, 0xAB, 0x01,  15, 1, 100 };
    char t[80];
    settings_list_text(T, N, l, sizeof(l), t, sizeof(t));
    TEST_ASSERT_EQUAL_STRING(" relay=1 k77=AB01 duty=100", t);
    // a key it knows with another length: by key, not misread
    const uint8_t l2[] = { 1,  15, 2, 100, 0 };
    settings_list_text(T, N, l2, sizeof(l2), t, sizeof(t));
    TEST_ASSERT_EQUAL_STRING(" k15=6400", t);
    // no room for all: whole entries only
    char s[12];
    settings_list_text(T, N, l, sizeof(l), s, sizeof(s));
    TEST_ASSERT_EQUAL_STRING(" relay=1", s);
}

static void test_a_damaged_list_is_refused() {
    char t[40] = "x";
    const uint8_t cut[] = { 2,  13, 1, 1,  15, 1 };              // the second value is missing
    TEST_ASSERT_FALSE(settings_list_ok(cut, sizeof(cut)));
    TEST_ASSERT_EQUAL_UINT16(0, settings_list_text(T, N, cut, sizeof(cut), t, sizeof(t)));
    TEST_ASSERT_EQUAL_STRING("", t);
    const uint8_t more[] = { 1,  13, 1, 1,  9 };                 // a byte after the last entry
    TEST_ASSERT_FALSE(settings_list_ok(more, sizeof(more)));
    const uint8_t lies[] = { 1,  13, 200, 1 };                   // a length past the end
    TEST_ASSERT_FALSE(settings_list_ok(lies, sizeof(lies)));
    TEST_ASSERT_FALSE(settings_list_ok(lies, 0));
    const uint8_t none[] = { 0 };
    TEST_ASSERT_TRUE(settings_list_ok(none, 1));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_rows_are_found_by_key_and_name);
    RUN_TEST(test_a_value_is_checked_before_it_is_applied);
    RUN_TEST(test_console_words);
    RUN_TEST(test_the_list_in_a_status_reply);
    RUN_TEST(test_a_reader_with_an_older_table);
    RUN_TEST(test_a_damaged_list_is_refused);
    return UNITY_END();
}
