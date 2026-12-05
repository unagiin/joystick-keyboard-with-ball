/*
 * Host test for the trackball tuning logic. It uses no C library, so it also builds for
 * WebAssembly; run_wasm_test.mjs builds it with clang and runs it in Node:
 *   node run_wasm_test.mjs <path to clang>
 * Any normal C compiler works too: add a main() that calls run_tests() and prints failures.
 */

#include "ball_tune_logic.h"

/* Supplied by the runner: reports one failed check. */
extern void report_fail(int line, int got, int want);

static int failures;

#define EXPECT(got, want)                                                                          \
    do {                                                                                           \
        int g_ = (int)(got), w_ = (int)(want);                                                     \
        if (g_ != w_) {                                                                            \
            report_fail(__LINE__, g_, w_);                                                         \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

static int str_eq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static void test_step(void) {
    EXPECT(bt_step(800, 1, BT_CPI_STEP, BT_CPI_MIN, BT_CPI_MAX), 1000);
    EXPECT(bt_step(800, -1, BT_CPI_STEP, BT_CPI_MIN, BT_CPI_MAX), 600);
    EXPECT(bt_step(3200, 1, BT_CPI_STEP, BT_CPI_MIN, BT_CPI_MAX), 3200);
    EXPECT(bt_step(200, -1, BT_CPI_STEP, BT_CPI_MIN, BT_CPI_MAX), 200);
    EXPECT(bt_step(100, 1, BT_SPEED_STEP, BT_SPEED_MIN, BT_SPEED_MAX), 105);
    EXPECT(bt_step(100, -1, BT_SPEED_STEP, BT_SPEED_MIN, BT_SPEED_MAX), 95);
    EXPECT(bt_step(5, -1, BT_SPEED_STEP, BT_SPEED_MIN, BT_SPEED_MAX), 5);
    EXPECT(bt_step(200, 1, BT_SPEED_STEP, BT_SPEED_MIN, BT_SPEED_MAX), 200);
    EXPECT(bt_step(1, -1, 1, BT_SCROLL_MIN, BT_SCROLL_MAX), 1);
    EXPECT(bt_step(32, 1, 1, BT_SCROLL_MIN, BT_SCROLL_MAX), 32);
}

static void test_scale(void) {
    int rem = 0;
    /* 1.00 leaves values alone. */
    EXPECT(bt_scale(7, 100, 100, &rem), 7);
    EXPECT(rem, 0);

    /* 4/32 of eight 1-count reports is exactly one count, however they are split. */
    int sum = 0;
    rem = 0;
    for (int i = 0; i < 8; i++) {
        sum += bt_scale(1, 4, 32, &rem);
    }
    EXPECT(sum, 1);
    EXPECT(rem, 0);

    /* Same backwards. */
    sum = 0;
    rem = 0;
    for (int i = 0; i < 8; i++) {
        sum += bt_scale(-1, 4, 32, &rem);
    }
    EXPECT(sum, -1);
    EXPECT(rem, 0);

    /* 1.25 of 4 is 5; 0.25 of 3 three times is 2 with 25 left over. */
    rem = 0;
    EXPECT(bt_scale(4, 125, 100, &rem), 5);
    rem = 0;
    sum = bt_scale(3, 25, 100, &rem) + bt_scale(3, 25, 100, &rem) + bt_scale(3, 25, 100, &rem);
    EXPECT(sum, 2);
    EXPECT(rem, 25);

    /* 0.05 of twenty 1-count reports is one count. */
    sum = 0;
    rem = 0;
    for (int i = 0; i < 20; i++) {
        sum += bt_scale(1, 5, 100, &rem);
    }
    EXPECT(sum, 1);
    EXPECT(rem, 0);

    /* Largest case: a fast flick at 2.00 does not overflow. */
    rem = 0;
    EXPECT(bt_scale(-32768, 200, 100, &rem), -65536);
}

static void test_sanitize(void) {
    struct bt_values v = bt_defaults(800);
    EXPECT(v.cpi, 800);
    EXPECT(v.speed, 100);
    EXPECT(v.scroll, 4);

    struct bt_values bad = {.version = BT_VALUES_VERSION, .scroll = 0, .cpi = 5000, .speed = 133};
    bad = bt_sanitize(bad, 800);
    EXPECT(bad.cpi, 3200);
    EXPECT(bad.speed, 130);
    EXPECT(bad.scroll, 1);

    struct bt_values odd = {.version = BT_VALUES_VERSION, .scroll = 200, .cpi = 0, .speed = 0};
    odd = bt_sanitize(odd, 800);
    EXPECT(odd.cpi, 200);
    EXPECT(odd.speed, 5);
    EXPECT(odd.scroll, 32);

    struct bt_values old = {.version = 99, .scroll = 9, .cpi = 1600, .speed = 150};
    old = bt_sanitize(old, 600);
    EXPECT(old.cpi, 600);
    EXPECT(old.speed, 100);
    EXPECT(old.scroll, 4);
}

static void test_format(void) {
    char buf[64];
    struct bt_values v = bt_defaults(800);
    size_t n = bt_format(buf, sizeof(buf), v);
    EXPECT(str_eq(buf, "cpi 800 speed 1.00 scroll 4/32"), 1);
    EXPECT(n, 30);

    v.cpi = 3200;
    v.speed = 5;
    v.scroll = 32;
    bt_format(buf, sizeof(buf), v);
    EXPECT(str_eq(buf, "cpi 3200 speed 0.05 scroll 32/32"), 1);

    v.speed = 200;
    bt_format(buf, sizeof(buf), v);
    EXPECT(str_eq(buf, "cpi 3200 speed 2.00 scroll 32/32"), 1);

    /* Too small a buffer still ends in NUL and never overruns. */
    char tiny[8];
    tiny[7] = 'X';
    n = bt_format(tiny, 7, v);
    EXPECT(n, 6);
    EXPECT(str_eq(tiny, "cpi 32"), 1);
    EXPECT(tiny[7], 'X');

    /* Every character the format can produce has a key. */
    bt_format(buf, sizeof(buf), bt_defaults(1200));
    for (const char *p = buf; *p; p++) {
        EXPECT(bt_hid_usage(*p) != 0, 1);
    }
}

static void test_usage(void) {
    EXPECT(bt_hid_usage('a'), 0x04);
    EXPECT(bt_hid_usage('z'), 0x1D);
    EXPECT(bt_hid_usage('1'), 0x1E);
    EXPECT(bt_hid_usage('9'), 0x26);
    EXPECT(bt_hid_usage('0'), 0x27);
    EXPECT(bt_hid_usage(' '), 0x2C);
    EXPECT(bt_hid_usage('.'), 0x37);
    EXPECT(bt_hid_usage('/'), 0x38);
    EXPECT(bt_hid_usage('A'), 0);
    EXPECT(bt_hid_usage('%'), 0);
}

/* Fn speed: 0.05-1.00 in steps of 0.05, 0.30 by default; only ever slows the cursor. */
static void test_fn_speed(void) {
    EXPECT(BT_FN_DEFAULT, 30);
    EXPECT(bt_step(30, 1, BT_FN_STEP, BT_FN_MIN, BT_FN_MAX), 35);
    EXPECT(bt_step(5, -1, BT_FN_STEP, BT_FN_MIN, BT_FN_MAX), 5);
    EXPECT(bt_step(100, 1, BT_FN_STEP, BT_FN_MIN, BT_FN_MAX), 100);
    EXPECT(bt_sanitize_fn(0), 5);
    EXPECT(bt_sanitize_fn(33), 30);
    EXPECT(bt_sanitize_fn(250), 100);

    /* 0.30 of ten 1-count reports is three counts. */
    int sum = 0, rem = 0;
    for (int i = 0; i < 10; i++) {
        sum += bt_scale(1, 30, 100, &rem);
    }
    EXPECT(sum, 3);
    EXPECT(rem, 0);
}

static void test_format_with_fn(void) {
    char buf[64];
    size_t n = bt_format_with_fn(buf, sizeof(buf), bt_defaults(800), BT_FN_DEFAULT);
    EXPECT(str_eq(buf, "cpi 800 speed 1.00 scroll 4/32 fn 0.30"), 1);
    EXPECT(n, 38);

    bt_format_with_fn(buf, sizeof(buf), bt_defaults(800), 100);
    EXPECT(str_eq(buf, "cpi 800 speed 1.00 scroll 4/32 fn 1.00"), 1);

    bt_format_with_fn(buf, sizeof(buf), bt_defaults(800), 5);
    EXPECT(str_eq(buf, "cpi 800 speed 1.00 scroll 4/32 fn 0.05"), 1);

    /* Short buffer: NUL terminated, no overrun. */
    char tiny[8];
    tiny[7] = 'X';
    n = bt_format_with_fn(tiny, 7, bt_defaults(800), 30);
    EXPECT(n, 6);
    EXPECT(tiny[7], 'X');

    /* The longest readout still fits the 48-byte buffer the driver types from. */
    struct bt_values big = {.version = BT_VALUES_VERSION, .scroll = 32, .cpi = 3200, .speed = 200};
    n = bt_format_with_fn(buf, sizeof(buf), big, 100);
    EXPECT(n < 48, 1);
    for (const char *p = buf; *p; p++) {
        EXPECT(bt_hid_usage(*p) != 0, 1);
    }
}

int run_tests(void) {
    failures = 0;
    test_step();
    test_scale();
    test_sanitize();
    test_format();
    test_usage();
    test_fn_speed();
    test_format_with_fn();
    return failures;
}
