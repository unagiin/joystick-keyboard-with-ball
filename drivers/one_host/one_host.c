/*
 * One host at a time (right half / central only). ZMK keeps every bonded Bluetooth host
 * connected even when keystrokes go elsewhere, and a connected keyboard makes Android hide its
 * on-screen keyboard. This drops the hosts that are not receiving keystrokes; see
 * one_host_logic.h for the rule.
 *
 * Two things ZMK does not expose are worked around:
 * - The output setting (USB or Bluetooth) has no getter, so the calls from the &out behavior are
 *   wrapped at link time (-Wl,--wrap, see CMakeLists.txt) and the saved value is read at start.
 * - ZMK restarts advertising whenever a host disconnects. Stopping it directly leaves ZMK
 *   thinking it still advertises, so it does not restart it; zmk_ble_set_device_name() is ZMK's
 *   own way to stop and restart advertising, used here to resume.
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include <zmk/ble.h>
#include <zmk/endpoints.h>
#include <zmk/event_manager.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/usb.h>

#include "one_host_logic.h"

LOG_MODULE_REGISTER(one_host, CONFIG_ZMK_LOG_LEVEL);

/*
 * Decisions run on the system work queue right after the work ZMK queues for the same connect or
 * disconnect (ZMK's connection callbacks run before these static ones), so advertising that ZMK
 * restarts after a disconnect is stopped again before a dropped host can reconnect.
 */
/* Reads the saved output setting after ZMK has loaded its settings in main(). */
#define START_DELAY_MS 2000

static bool usb_preferred = true; /* ZMK's default when nothing is saved */
static bool started;
static bool paused;

static void enforce(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(enforce_work, enforce);

static void schedule(void) {
    if (started) {
        k_work_reschedule(&enforce_work, K_NO_WAIT);
    }
}

static void resume_advertising(void) {
    char name[CONFIG_BT_DEVICE_NAME_MAX + 1];

    strncpy(name, bt_get_name(), sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    int err = zmk_ble_set_device_name(name);
    if (err) {
        LOG_ERR("Could not restart advertising (%d)", err);
    }
}

static void enforce(struct k_work *work) {
    struct oh_state s = {
        .usb_preferred = usb_preferred,
        .usb_ready = zmk_usb_is_hid_ready(),
        .active_profile = zmk_ble_active_profile_index(),
        .connected_mask = 0,
        .same_as_active_mask = 0,
    };
    /* NULL when the selected profile is open or its host is away. */
    struct bt_conn *active_conn = zmk_ble_active_profile_conn();
    for (int i = 0; i < ZMK_BLE_PROFILE_COUNT && i < 32; i++) {
        if (!zmk_ble_profile_is_connected(i)) {
            continue;
        }
        s.connected_mask |= (uint32_t)1 << i;
        if (active_conn != NULL) {
            struct bt_conn *conn = bt_conn_lookup_addr_le(BT_ID_DEFAULT, zmk_ble_profile_address(i));
            if (conn == active_conn) {
                s.same_as_active_mask |= (uint32_t)1 << i;
            }
            if (conn != NULL) {
                bt_conn_unref(conn);
            }
        }
    }
    if (active_conn != NULL) {
        bt_conn_unref(active_conn);
    }

    struct oh_action a = oh_decide(s);
    LOG_DBG("usb pref %d ready %d active %d conn 0x%x -> pause %d drop 0x%x", s.usb_preferred,
            s.usb_ready, s.active_profile, s.connected_mask, a.pause_advertising,
            a.disconnect_mask);

    if (a.pause_advertising) {
        /* Repeated every time: ZMK may have started it again after a disconnect. */
        int err = bt_le_adv_stop();
        if (err) {
            LOG_WRN("Could not stop advertising (%d)", err);
        }
        paused = true;
    } else if (paused) {
        paused = false;
        resume_advertising();
    }

    for (int i = 0; i < ZMK_BLE_PROFILE_COUNT && i < 32; i++) {
        if (a.disconnect_mask & ((uint32_t)1 << i)) {
            LOG_INF("Dropping the host of profile %d", i);
            zmk_ble_prof_disconnect(i);
        }
    }
}

/* ---- the output setting ---------------------------------------------------------------------- */

int __real_zmk_endpoints_select_transport(enum zmk_transport transport);
int __real_zmk_endpoints_toggle_transport(void);

int __wrap_zmk_endpoints_select_transport(enum zmk_transport transport) {
    usb_preferred = (transport == ZMK_TRANSPORT_USB);
    int ret = __real_zmk_endpoints_select_transport(transport);
    schedule();
    return ret;
}

int __wrap_zmk_endpoints_toggle_transport(void) {
    usb_preferred = !usb_preferred;
    int ret = __real_zmk_endpoints_toggle_transport();
    schedule();
    return ret;
}

static int read_saved_output(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg,
                             void *param) {
    enum zmk_transport saved;

    if (strcmp(key, "preferred") != 0 && strcmp(key, "endpoints/preferred") != 0) {
        return 0;
    }
    if (len == sizeof(saved) && read_cb(cb_arg, &saved, sizeof(saved)) == sizeof(saved)) {
        usb_preferred = (saved == ZMK_TRANSPORT_USB);
    }
    return 0;
}

static void start(struct k_work *work) {
    int err = settings_load_subtree_direct("endpoints", read_saved_output, NULL);
    if (err) {
        LOG_WRN("Could not read the saved output (%d); assuming USB", err);
    }
    started = true;
    LOG_INF("One host at a time: output %s", usb_preferred ? "USB" : "Bluetooth");
    k_work_reschedule(&enforce_work, K_NO_WAIT);
}

static K_WORK_DELAYABLE_DEFINE(start_work, start);

static int one_host_init(void) {
    k_work_schedule(&start_work, K_MSEC(START_DELAY_MS));
    return 0;
}

SYS_INIT(one_host_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

/* ---- triggers -------------------------------------------------------------------------------- */

static int one_host_listener(const zmk_event_t *eh) {
    schedule();
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(one_host, one_host_listener);
ZMK_SUBSCRIPTION(one_host, zmk_endpoint_changed);
ZMK_SUBSCRIPTION(one_host, zmk_ble_active_profile_changed);
ZMK_SUBSCRIPTION(one_host, zmk_usb_conn_state_changed);

static void on_connected(struct bt_conn *conn, uint8_t err) { schedule(); }

static void on_disconnected(struct bt_conn *conn, uint8_t reason) { schedule(); }

BT_CONN_CB_DEFINE(one_host_conn_cb) = {
    .connected = on_connected,
    .disconnected = on_disconnected,
};
