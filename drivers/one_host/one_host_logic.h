/*
 * One host at a time: decides which Bluetooth hosts to drop so that only the host receiving
 * keystrokes still sees the keyboard. A host that stays connected without receiving anything
 * (for example an Android tablet while typing on the PC over USB) hides its on-screen keyboard.
 *
 * No Zephyr here, so a host test can check it.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

struct oh_state {
    bool usb_preferred;      /* output set to USB (&out OUT_USB), ZMK's default */
    bool usb_ready;          /* a computer is using the USB port */
    int active_profile;      /* selected Bluetooth profile */
    uint32_t connected_mask; /* bit n set: the host of profile n is connected */
};

struct oh_action {
    bool pause_advertising;   /* stop advertising, so dropped hosts cannot connect again */
    uint32_t disconnect_mask; /* bit n set: disconnect the host of profile n */
};

/*
 * USB output with a computer on the port: every Bluetooth host is dropped and advertising stops.
 * Otherwise advertising runs as ZMK wants, and once the selected profile's host is connected the
 * other hosts are dropped (ZMK stops advertising by itself then, so they stay away).
 */
struct oh_action oh_decide(struct oh_state s);
