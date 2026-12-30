// Host unit tests for the noise a node hears.
//
//   pio test -e native -f test_noise_floor

#include <unity.h>
#include "noise_floor.h"

using namespace mesh;

void setUp() {}
void tearDown() {}

static void feed(NoiseFloor& f, int n, float dbm) { for (int i = 0; i < n; i++) f.add(dbm, 0); }

static void test_unknown_until_64_readings() {
    NoiseFloor f;
    feed(f, 63, -112.0f); TEST_ASSERT_EQUAL_INT8(0, f.dbm());
    feed(f, 1, -112.0f);  TEST_ASSERT_EQUAL_INT8(-112, f.dbm());
}

static void test_frames_on_the_air_do_not_count() {
    NoiseFloor f;
    for (int i = 0; i < 64; i++) f.add(i % 10 < 7 ? -40.0f : -110.0f - (i % 3), 0);
    TEST_ASSERT_TRUE(f.dbm() <= -110 && f.dbm() >= -112);
}

static void test_follows_the_noise_both_ways() {
    NoiseFloor f;
    feed(f, 64 * 32, -118.0f); TEST_ASSERT_EQUAL_INT8(-118, f.dbm());
    // a real change: half the figures later the median has it (under two minutes)
    feed(f, 64 * 16, -70.0f); TEST_ASSERT_EQUAL_INT8(-118, f.dbm());
    feed(f, 64, -70.0f);      TEST_ASSERT_EQUAL_INT8(-70, f.dbm());
    feed(f, 64 * 15, -70.0f);
    feed(f, 64 * 17, -118.0f); TEST_ASSERT_EQUAL_INT8(-118, f.dbm());
}

static void test_no_reading_and_restart() {
    NoiseFloor f;
    feed(f, 200, -127.5f); feed(f, 200, 0.0f); feed(f, 9, 0.0f / 1.0f); TEST_ASSERT_EQUAL_INT8(0, f.dbm());
    // the receiver set up again: the figure in progress is dropped, the ones made stay
    feed(f, 64, -100.0f); feed(f, 40, -50.0f); f.restart(); TEST_ASSERT_EQUAL_INT8(-100, f.dbm());
    feed(f, 63, -104.0f); TEST_ASSERT_EQUAL_INT8(-100, f.last());
    feed(f, 1, -104.0f);  TEST_ASSERT_EQUAL_INT8(-104, f.last());
    f.clear(); TEST_ASSERT_EQUAL_INT8(0, f.dbm()); TEST_ASSERT_EQUAL_INT8(0, f.peak()); TEST_ASSERT_EQUAL_INT8(0, f.last());
}

// One loud window (a neighbour on the air for most of six seconds) does not move the figure
// a node reports; it shows as the peak. Noise in bursts shows there too.
static void test_a_loud_window_is_the_peak_not_the_noise() {
    NoiseFloor f;
    feed(f, 64 * 3, -104.0f); feed(f, 64, -26.0f);
    TEST_ASSERT_EQUAL_INT8(-104, f.dbm()); TEST_ASSERT_EQUAL_INT8(-26, f.peak()); TEST_ASSERT_EQUAL_INT8(-26, f.last());
    for (int i = 0; i < 40; i++) feed(f, 64, i % 5 == 0 ? -85.0f : -110.0f);     // a burst every fifth window
    TEST_ASSERT_EQUAL_INT8(-110, f.dbm()); TEST_ASSERT_EQUAL_INT8(-85, f.peak());
    // the loud window leaves the peak when it is 32 figures old
    feed(f, 64 * 32, -110.0f); TEST_ASSERT_EQUAL_INT8(-110, f.peak());
}

// The first figures after a start: known from the first one on.
static void test_few_figures() {
    NoiseFloor f;
    feed(f, 64, -100.0f); TEST_ASSERT_EQUAL_INT8(-100, f.dbm()); TEST_ASSERT_EQUAL_INT8(-100, f.peak());
    feed(f, 64, -90.0f);  TEST_ASSERT_EQUAL_INT8(-100, f.dbm()); TEST_ASSERT_EQUAL_INT8(-90, f.peak());
    feed(f, 64, -90.0f);  TEST_ASSERT_EQUAL_INT8(-90, f.dbm());
}

static void test_pace() {
    NoiseFloor f; f.add(-100.0f, 0xFFFFFFF0u);
    TEST_ASSERT_FALSE(f.due(0xFFFFFFF0u + 99)); TEST_ASSERT_TRUE(f.due(0xFFFFFFF0u + 100));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_unknown_until_64_readings);
    RUN_TEST(test_frames_on_the_air_do_not_count);
    RUN_TEST(test_follows_the_noise_both_ways);
    RUN_TEST(test_no_reading_and_restart);
    RUN_TEST(test_a_loud_window_is_the_peak_not_the_noise);
    RUN_TEST(test_few_figures);
    RUN_TEST(test_pace);
    return UNITY_END();
}
