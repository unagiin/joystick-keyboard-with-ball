/*
 * SPDX-License-Identifier: MIT
 */

#include "ball_tune_logic.h"

struct bt_values bt_defaults(int default_cpi) {
    struct bt_values v = {
        .version = BT_VALUES_VERSION,
        .scroll = BT_SCROLL_DEFAULT,
        .cpi = (uint16_t)default_cpi,
        .speed = BT_SPEED_DEFAULT,
    };
    return v;
}

static int snap(int value, int step, int min, int max) {
    if (value < min) {
        value = min;
    }
    if (value > max) {
        value = max;
    }
    return min + (value - min) / step * step;
}

struct bt_values bt_sanitize(struct bt_values v, int default_cpi) {
    if (v.version != BT_VALUES_VERSION) {
        return bt_defaults(default_cpi);
    }
    v.cpi = (uint16_t)snap(v.cpi, BT_CPI_STEP, BT_CPI_MIN, BT_CPI_MAX);
    v.speed = (uint16_t)snap(v.speed, BT_SPEED_STEP, BT_SPEED_MIN, BT_SPEED_MAX);
    v.scroll = (uint8_t)snap(v.scroll, 1, BT_SCROLL_MIN, BT_SCROLL_MAX);
    return v;
}

int bt_sanitize_fn(int fn) { return snap(fn, BT_FN_STEP, BT_FN_MIN, BT_FN_MAX); }

int bt_step(int value, int dir, int step, int min, int max) {
    if (dir > 0) {
        value += step;
    } else if (dir < 0) {
        value -= step;
    }
    if (value < min) {
        return min;
    }
    if (value > max) {
        return max;
    }
    return value;
}

int bt_scale(int value, int num, int den, int *rem) {
    int total = value * num + *rem;
    int out = total / den; /* C division truncates toward zero, so both directions match */
    *rem = total - out * den;
    return out;
}

static size_t put_str(char *buf, size_t size, size_t pos, const char *s) {
    while (*s) {
        if (pos + 1 < size) {
            buf[pos] = *s;
        }
        pos++;
        s++;
    }
    return pos;
}

static size_t put_uint(char *buf, size_t size, size_t pos, unsigned value, int min_digits) {
    char tmp[10];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value > 0 || n < min_digits);
    while (n > 0) {
        if (pos + 1 < size) {
            buf[pos] = tmp[n - 1];
        }
        pos++;
        n--;
    }
    return pos;
}

static size_t put_hundredths(char *buf, size_t size, size_t pos, unsigned value) {
    pos = put_uint(buf, size, pos, value / 100, 1);
    pos = put_str(buf, size, pos, ".");
    return put_uint(buf, size, pos, value % 100, 2);
}

static size_t format(char *buf, size_t size, struct bt_values v, int fn, int with_fn) {
    size_t pos = 0;
    pos = put_str(buf, size, pos, "cpi ");
    pos = put_uint(buf, size, pos, v.cpi, 1);
    pos = put_str(buf, size, pos, " speed ");
    pos = put_hundredths(buf, size, pos, v.speed);
    pos = put_str(buf, size, pos, " scroll ");
    pos = put_uint(buf, size, pos, v.scroll, 1);
    pos = put_str(buf, size, pos, "/");
    pos = put_uint(buf, size, pos, BT_SCROLL_DEN, 1);
    if (with_fn) {
        pos = put_str(buf, size, pos, " fn ");
        pos = put_hundredths(buf, size, pos, (unsigned)fn);
    }
    if (size > 0) {
        buf[pos < size ? pos : size - 1] = '\0';
    }
    return pos < size ? pos : size - 1;
}

size_t bt_format(char *buf, size_t size, struct bt_values v) { return format(buf, size, v, 0, 0); }

size_t bt_format_with_fn(char *buf, size_t size, struct bt_values v, int fn) {
    return format(buf, size, v, fn, 1);
}

uint8_t bt_hid_usage(char c) {
    if (c >= 'a' && c <= 'z') {
        return (uint8_t)(0x04 + (c - 'a'));
    }
    if (c >= '1' && c <= '9') {
        return (uint8_t)(0x1E + (c - '1'));
    }
    switch (c) {
    case '0':
        return 0x27;
    case ' ':
        return 0x2C;
    case '.':
        return 0x37;
    case '/':
        return 0x38;
    default:
        return 0;
    }
}
