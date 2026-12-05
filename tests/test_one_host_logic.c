/*
 * Host test for the one-host logic. No C library, so it also builds for WebAssembly:
 *   node run_wasm_test.mjs <path to clang> one_host
 */

#include "one_host_logic.h"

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

static struct oh_action run_same(bool usb_pref, bool usb_ready, int active, uint32_t connected,
                                 uint32_t same) {
    struct oh_state s = {.usb_preferred = usb_pref,
                         .usb_ready = usb_ready,
                         .active_profile = active,
                         .connected_mask = connected,
                         .same_as_active_mask = same};
    return oh_decide(s);
}

static struct oh_action run(bool usb_pref, bool usb_ready, int active, uint32_t connected) {
    return run_same(usb_pref, usb_ready, active, connected, 0);
}

/* The reported case: PC on USB, tablet (profile 1) still connected and selected. */
static void test_usb_drops_everyone(void) {
    struct oh_action a = run(true, true, 1, 0x02);
    EXPECT(a.pause_advertising, 1);
    EXPECT(a.disconnect_mask, 0x02);

    a = run(true, true, 0, 0x0B);
    EXPECT(a.pause_advertising, 1);
    EXPECT(a.disconnect_mask, 0x0B);

    /* Nothing connected: still keep the hosts away. */
    a = run(true, true, 0, 0);
    EXPECT(a.pause_advertising, 1);
    EXPECT(a.disconnect_mask, 0);
}

/* USB set but only a charger (or a sleeping PC) on the port: Bluetooth works as usual. */
static void test_usb_not_ready_falls_back(void) {
    struct oh_action a = run(true, false, 1, 0x02);
    EXPECT(a.pause_advertising, 0);
    EXPECT(a.disconnect_mask, 0);

    a = run(true, false, 1, 0x03);
    EXPECT(a.pause_advertising, 0);
    EXPECT(a.disconnect_mask, 0x01);
}

/* Bluetooth output chosen while plugged into a PC: never cut the selected host off. */
static void test_ble_preferred_with_usb(void) {
    struct oh_action a = run(false, true, 1, 0x02);
    EXPECT(a.pause_advertising, 0);
    EXPECT(a.disconnect_mask, 0);

    /* Selected host not back yet: leave advertising on so it can return. */
    a = run(false, true, 2, 0x01);
    EXPECT(a.pause_advertising, 0);
    EXPECT(a.disconnect_mask, 0);
}

/* Bluetooth only: once the selected host is in, the others go. */
static void test_ble_selected_host_connected(void) {
    struct oh_action a = run(false, false, 0, 0x07);
    EXPECT(a.pause_advertising, 0);
    EXPECT(a.disconnect_mask, 0x06);

    a = run(false, false, 4, 0x10);
    EXPECT(a.disconnect_mask, 0);
}

/* Selected host absent: do not drop the others yet (they could be all the user has). */
static void test_ble_selected_host_absent(void) {
    struct oh_action a = run(false, false, 0, 0x06);
    EXPECT(a.pause_advertising, 0);
    EXPECT(a.disconnect_mask, 0);
}

static void test_bad_profile_index(void) {
    struct oh_action a = run(false, false, -1, 0x03);
    EXPECT(a.disconnect_mask, 0);
    a = run(false, false, 40, 0x03);
    EXPECT(a.disconnect_mask, 0);
}

/*
 * The tablet bonded into profiles 1 and 2, profile 2 selected: both show as connected through the
 * same link. Dropping "profile 1" would drop the tablet (seen 2026-12-05, reason 0x13).
 */
static void test_same_host_in_two_profiles(void) {
    struct oh_action a = run_same(true, false, 2, 0x06, 0x06);
    EXPECT(a.pause_advertising, 0);
    EXPECT(a.disconnect_mask, 0);

    /* Another host (profile 0) is still dropped. */
    a = run_same(false, false, 2, 0x07, 0x06);
    EXPECT(a.disconnect_mask, 0x01);

    /* With a computer on USB everything still goes. */
    a = run_same(true, true, 2, 0x06, 0x06);
    EXPECT(a.pause_advertising, 1);
    EXPECT(a.disconnect_mask, 0x06);
}

int run_tests(void) {
    failures = 0;
    test_usb_drops_everyone();
    test_usb_not_ready_falls_back();
    test_ble_preferred_with_usb();
    test_ble_selected_host_connected();
    test_ble_selected_host_absent();
    test_bad_profile_index();
    test_same_host_in_two_profiles();
    return failures;
}
