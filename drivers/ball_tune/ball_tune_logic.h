/*
 * Trackball tuning: the parts that need no Zephyr, so a host test can check them.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

/* PMW3610 resolution: 200 to 3200 counts per inch in steps of 200. */
#define BT_CPI_MIN 200
#define BT_CPI_MAX 3200
#define BT_CPI_STEP 200

/* Cursor speed in percent of the sensor's counts. */
#define BT_SPEED_MIN 25
#define BT_SPEED_MAX 400
#define BT_SPEED_STEP 25
#define BT_SPEED_DEFAULT 100

/* Scroll speed in 32nds of the sensor's counts; 4/32 matches the old fixed 1/8. */
#define BT_SCROLL_DEN 32
#define BT_SCROLL_MIN 1
#define BT_SCROLL_MAX 32
#define BT_SCROLL_DEFAULT 4

/* Stored as is in flash: change BT_VALUES_VERSION if the layout ever changes. */
#define BT_VALUES_VERSION 1
struct bt_values {
    uint8_t version;
    uint8_t scroll;
    uint16_t cpi;
    uint16_t speed;
};

struct bt_values bt_defaults(int default_cpi);

/* Puts every field back into range and onto its step; a wrong version gives the defaults. */
struct bt_values bt_sanitize(struct bt_values v, int default_cpi);

/* One step up (dir > 0) or down (dir < 0), clamped to [min, max]. */
int bt_step(int value, int dir, int step, int min, int max);

/* value * num / den, carrying the remainder in *rem so slow movement is not lost. */
int bt_scale(int value, int num, int den, int *rem);

/*
 * Writes "cpi 800 speed 1.00 scroll 4/32" into buf (always NUL terminated) and returns the
 * length. Only characters that type the same on US and JIS layouts are used.
 */
size_t bt_format(char *buf, size_t size, struct bt_values v);

/* HID keyboard usage ID that types c, or 0 if c is not one of a-z 0-9 space . / */
uint8_t bt_hid_usage(char c);
