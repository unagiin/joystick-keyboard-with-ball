/*
 * Trackball tuning from the keyboard itself: keys that step the sensor CPI, the cursor speed and
 * the scroll speed, reset them, or type the current values. The values are kept in flash.
 *
 * The behaviors and input processors are defined on both halves, because the shared keymap and
 * listener refer to them; only the right half (central, with the sensor) ever runs them.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include <drivers/behavior.h>
#include <drivers/input_processor.h>
#include <zmk/behavior.h>
#include <zmk/events/keycode_state_changed.h>

#include "ball_tune_logic.h"

LOG_MODULE_REGISTER(ball_tune, CONFIG_ZMK_LOG_LEVEL);

#define SENSOR_NODE DT_NODELABEL(trackball)
#define HAS_SENSOR DT_NODE_HAS_STATUS(SENSOR_NODE, okay)

#if HAS_SENSOR
#define DEFAULT_CPI DT_PROP(SENSOR_NODE, cpi)
#else
#define DEFAULT_CPI 800
#endif

/* enum pmw3610_attribute in the badjeff driver: PMW3610_ATTR_CPI is its first entry. */
#define PMW3610_ATTR_CPI_ID 0

/* Commands, matching the "command" property of each behavior node. */
enum ball_tune_command {
    BT_CMD_CPI_UP = 0,
    BT_CMD_CPI_DOWN = 1,
    BT_CMD_SPEED_UP = 2,
    BT_CMD_SPEED_DOWN = 3,
    BT_CMD_SCROLL_UP = 4,
    BT_CMD_SCROLL_DOWN = 5,
    BT_CMD_RESET = 6,
    BT_CMD_SHOW = 7,
    BT_CMD_FN_UP = 8,
    BT_CMD_FN_DOWN = 9,
};

static struct bt_values values = {
    .version = BT_VALUES_VERSION,
    .scroll = BT_SCROLL_DEFAULT,
    .cpi = DEFAULT_CPI,
    .speed = BT_SPEED_DEFAULT,
};

/* Cursor speed in percent while the Fn layer is held (see the Fn override in the keymap). */
static int fn_speed = BT_FN_DEFAULT;

/* ---- sensor CPI ------------------------------------------------------------------------------ */

static void apply_cpi_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(apply_cpi_work, apply_cpi_fn);
static int apply_cpi_tries;

static void apply_cpi_fn(struct k_work *work) {
#if HAS_SENSOR
    const struct device *dev = DEVICE_DT_GET(SENSOR_NODE);
    struct sensor_value val = {.val1 = values.cpi, .val2 = 0};
    int err = sensor_attr_set(dev, SENSOR_CHAN_ALL, (enum sensor_attribute)PMW3610_ATTR_CPI_ID,
                              &val);

    /* The sensor finishes its own start-up a second or two after boot and answers -EBUSY. */
    if (err == -EBUSY && ++apply_cpi_tries < 40) {
        k_work_reschedule(&apply_cpi_work, K_MSEC(500));
        return;
    }
    apply_cpi_tries = 0;
    if (err) {
        LOG_ERR("Setting CPI %d failed: %d", values.cpi, err);
    } else {
        LOG_INF("CPI set to %d", values.cpi);
    }
#endif
}

static void apply_cpi(k_timeout_t delay) {
    apply_cpi_tries = 0;
    k_work_reschedule(&apply_cpi_work, delay);
}

/* ---- flash ----------------------------------------------------------------------------------- */

#if IS_ENABLED(CONFIG_SETTINGS)
static void save_fn(struct k_work *work) {
    int err = settings_save_one("ballt/v", &values, sizeof(values));
    if (err) {
        LOG_ERR("Saving trackball settings failed: %d", err);
    }
    uint16_t fn = (uint16_t)fn_speed;
    err = settings_save_one("ballt/f", &fn, sizeof(fn));
    if (err) {
        LOG_ERR("Saving the Fn speed failed: %d", err);
    }
}
static K_WORK_DELAYABLE_DEFINE(save_work, save_fn);

static int ballt_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    const char *next;
    if (settings_name_steq(name, "v", &next) && !next) {
        struct bt_values stored;
        if (len != sizeof(stored)) {
            return -EINVAL;
        }
        int rc = read_cb(cb_arg, &stored, sizeof(stored));
        if (rc < 0) {
            return rc;
        }
        values = bt_sanitize(stored, DEFAULT_CPI);
        return 0;
    }
    if (settings_name_steq(name, "f", &next) && !next) {
        uint16_t stored;
        if (len != sizeof(stored)) {
            return -EINVAL;
        }
        int rc = read_cb(cb_arg, &stored, sizeof(stored));
        if (rc < 0) {
            return rc;
        }
        fn_speed = bt_sanitize_fn(stored);
        return 0;
    }
    return -ENOENT;
}

static int ballt_commit(void) {
    if (values.cpi != DEFAULT_CPI) {
        apply_cpi(K_SECONDS(2));
    }
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(ball_tune, "ballt", NULL, ballt_set, ballt_commit, NULL);
#endif

/* Saving waits for a pause in key presses, so a run of steps writes flash once. */
static void schedule_save(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    k_work_reschedule(&save_work, K_SECONDS(5));
#endif
}

/* ---- typing the values ------------------------------------------------------------------------ */

static char show_text[48];
static size_t show_len;
static size_t show_pos;
static bool show_key_down;

static void type_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(type_work, type_fn);

/* Key events exist only where the keymap runs: on the central, or on a keyboard that isn't split.
 * The left half (peripheral) links without them, so it never types. */
#define RUNS_KEYMAP (!IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))

static void type_fn(struct k_work *work) {
#if RUNS_KEYMAP
    if (show_pos >= show_len) {
        return;
    }
    uint32_t usage = ((uint32_t)0x07 << 16) | bt_hid_usage(show_text[show_pos]);

    if (!show_key_down) {
        raise_zmk_keycode_state_changed_from_encoded(usage, true, k_uptime_get());
        show_key_down = true;
        k_work_reschedule(&type_work, K_MSEC(30));
    } else {
        raise_zmk_keycode_state_changed_from_encoded(usage, false, k_uptime_get());
        show_key_down = false;
        show_pos++;
        k_work_reschedule(&type_work, K_MSEC(15));
    }
#endif
}

static void show_values(void) {
    if (show_pos < show_len) {
        return; /* still typing the last one */
    }
    show_len = bt_format_with_fn(show_text, sizeof(show_text), values, fn_speed);
    show_pos = 0;
    show_key_down = false;
    k_work_reschedule(&type_work, K_NO_WAIT);
}

/* ---- commands --------------------------------------------------------------------------------- */

static void run_command(int command) {
    switch (command) {
    case BT_CMD_CPI_UP:
    case BT_CMD_CPI_DOWN:
        values.cpi = (uint16_t)bt_step(values.cpi, command == BT_CMD_CPI_UP ? 1 : -1, BT_CPI_STEP,
                                       BT_CPI_MIN, BT_CPI_MAX);
        apply_cpi(K_NO_WAIT);
        break;
    case BT_CMD_SPEED_UP:
    case BT_CMD_SPEED_DOWN:
        values.speed = (uint16_t)bt_step(values.speed, command == BT_CMD_SPEED_UP ? 1 : -1,
                                         BT_SPEED_STEP, BT_SPEED_MIN, BT_SPEED_MAX);
        break;
    case BT_CMD_SCROLL_UP:
    case BT_CMD_SCROLL_DOWN:
        values.scroll = (uint8_t)bt_step(values.scroll, command == BT_CMD_SCROLL_UP ? 1 : -1, 1,
                                         BT_SCROLL_MIN, BT_SCROLL_MAX);
        break;
    case BT_CMD_FN_UP:
    case BT_CMD_FN_DOWN:
        fn_speed = bt_step(fn_speed, command == BT_CMD_FN_UP ? 1 : -1, BT_FN_STEP, BT_FN_MIN,
                           BT_FN_MAX);
        break;
    case BT_CMD_RESET:
        values = bt_defaults(DEFAULT_CPI);
        fn_speed = BT_FN_DEFAULT;
        apply_cpi(K_NO_WAIT);
        break;
    case BT_CMD_SHOW:
        show_values();
        return;
    default:
        LOG_ERR("Unknown ball tune command %d", command);
        return;
    }
    LOG_INF("cpi %d speed %d%% scroll %d/32 fn %d%%", values.cpi, values.speed, values.scroll,
            fn_speed);
    schedule_save();
}

/* ---- behaviors -------------------------------------------------------------------------------- */

#define DT_DRV_COMPAT joyball42_behavior_ball_tune

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

struct behavior_ball_tune_config {
    int command;
};

static int ball_tune_pressed(struct zmk_behavior_binding *binding,
                             struct zmk_behavior_binding_event event) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    const struct behavior_ball_tune_config *cfg = dev->config;
    run_command(cfg->command);
    return ZMK_BEHAVIOR_OPAQUE;
}

static int ball_tune_released(struct zmk_behavior_binding *binding,
                              struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_ball_tune_api = {
    .binding_pressed = ball_tune_pressed,
    .binding_released = ball_tune_released,
    .locality = BEHAVIOR_LOCALITY_CENTRAL,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define BALL_TUNE_BEHAVIOR_INST(n)                                                                 \
    static const struct behavior_ball_tune_config behavior_ball_tune_config_##n = {                \
        .command = DT_INST_PROP(n, command),                                                       \
    };                                                                                             \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, &behavior_ball_tune_config_##n, POST_KERNEL,      \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_ball_tune_api);

DT_INST_FOREACH_STATUS_OKAY(BALL_TUNE_BEHAVIOR_INST)

#endif

/* ---- input processors ------------------------------------------------------------------------- */

#undef DT_DRV_COMPAT
#define DT_DRV_COMPAT joyball42_input_processor_ball_tune

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

/* channel 0: cursor (speed), channel 1: scroll, channel 2: cursor while Fn is held. */
struct ip_ball_tune_config {
    int channel;
};

struct ip_ball_tune_data {
    int remainder[2];
};

static int ip_ball_tune_handle_event(const struct device *dev, struct input_event *event,
                                     uint32_t param1, uint32_t param2,
                                     struct zmk_input_processor_state *state) {
    const struct ip_ball_tune_config *cfg = dev->config;
    struct ip_ball_tune_data *data = dev->data;

    if (event->type != INPUT_EV_REL) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    int axis;
    if (event->code == INPUT_REL_X) {
        axis = 0;
    } else if (event->code == INPUT_REL_Y) {
        axis = 1;
    } else {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    if (cfg->channel == 0) {
        event->value = bt_scale(event->value, values.speed, 100, &data->remainder[axis]);
    } else if (cfg->channel == 2) {
        event->value = bt_scale(event->value, fn_speed, 100, &data->remainder[axis]);
    } else {
        event->value =
            bt_scale(event->value, values.scroll, BT_SCROLL_DEN, &data->remainder[axis]);
    }
    return ZMK_INPUT_PROC_CONTINUE;
}

static struct zmk_input_processor_driver_api ip_ball_tune_api = {
    .handle_event = ip_ball_tune_handle_event,
};

#define BALL_TUNE_IP_INST(n)                                                                       \
    static const struct ip_ball_tune_config ip_ball_tune_config_##n = {                            \
        .channel = DT_INST_PROP(n, channel),                                                       \
    };                                                                                             \
    static struct ip_ball_tune_data ip_ball_tune_data_##n;                                         \
    DEVICE_DT_INST_DEFINE(n, NULL, NULL, &ip_ball_tune_data_##n, &ip_ball_tune_config_##n,         \
                          POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &ip_ball_tune_api);

DT_INST_FOREACH_STATUS_OKAY(BALL_TUNE_IP_INST)

#endif
