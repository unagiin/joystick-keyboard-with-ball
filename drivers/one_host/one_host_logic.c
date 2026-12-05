/*
 * SPDX-License-Identifier: MIT
 */

#include "one_host_logic.h"

struct oh_action oh_decide(struct oh_state s) {
    struct oh_action a = {.pause_advertising = false, .disconnect_mask = 0};

    if (s.usb_preferred && s.usb_ready) {
        a.pause_advertising = true;
        a.disconnect_mask = s.connected_mask;
        return a;
    }

    if (s.active_profile >= 0 && s.active_profile < 32) {
        uint32_t active_bit = (uint32_t)1 << s.active_profile;
        if (s.connected_mask & active_bit) {
            a.disconnect_mask = s.connected_mask & ~active_bit & ~s.same_as_active_mask;
        }
    }
    return a;
}
