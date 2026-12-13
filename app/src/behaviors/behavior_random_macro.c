#define DT_DRV_COMPAT zmk_behavior_random_macro

#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zephyr/logging/log.h>
#include <zephyr/kernel.h>
#include <stdlib.h>
#include <zmk/behavior.h>
#include <zmk/hid.h>
#include <zmk/endpoints.h>
#include <dt-bindings/zmk/keys.h>

#define KEYBOARD_USAGE_PAGE 0x07

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

struct macro_preset {
    uint32_t d_press_min;
    uint32_t d_press_max;
    uint32_t d_rel_min;
    uint32_t d_rel_max;
    uint32_t r_rel_min;
    uint32_t r_rel_max;
    uint32_t r_press_min;
    uint32_t r_press_max;
};

static const struct macro_preset presets[5] = {
    // 1번 매크로: D(누름 1.7~2.3s, 뗌 0.5~0.8s) / ->(뗌 1.7~2.3s, 누름 0.5~0.8s)
    { 1700, 2300, 500, 800, 1700, 2300, 500, 800 },
    // 2번 매크로: D(누름 1.6~2.4s, 뗌 0.6~0.9s) / ->(뗌 1.6~2.4s, 누름 0.6~0.9s)
    { 1600, 2400, 600, 900, 1600, 2400, 600, 900 },
    // 3번 매크로: D(누름 1.8~2.2s, 뗌 0.7~1.0s) / ->(뗌 1.8~2.2s, 누름 0.7~1.0s)
    { 1800, 2200, 700, 1000, 1800, 2200, 700, 1000 },
    // 4번 매크로: D(누름 1.9~2.3s, 뗌 0.6~1.0s) / ->(뗌 1.9~2.3s, 누름 0.6~1.0s)
    { 1900, 2300, 600, 1000, 1900, 2300, 600, 1000 },
    // 5번 매크로: D(누름 1.5~2.5s, 뗌 0.5~1.0s) / ->(뗌 1.5~2.5s, 누름 0.5~1.0s)
    { 1500, 2500, 500, 1000, 1500, 2500, 500, 1000 }
};

static bool is_running = false;
static bool d_pressed = false;
static bool right_pressed = false;
static int current_preset = 0;

static struct k_work_delayable d_work;
static struct k_work_delayable right_work;
static struct k_work_delayable switch_work;

static uint32_t rand_range(uint32_t min_ms, uint32_t max_ms) {
    if (max_ms <= min_ms) return min_ms;
    return min_ms + ((uint32_t)rand() % (max_ms - min_ms + 1));
}

static void pick_next_preset(bool allow_same) {
    if (allow_same) {
        current_preset = rand() % 5;
    } else {
        int next = rand() % 4;
        if (next >= current_preset) {
            next += 1;
        }
        current_preset = next;
    }
}

static void d_work_handler(struct k_work *work) {
    if (!is_running) return;

    const struct macro_preset *p = &presets[current_preset];

    if (!d_pressed) {
        zmk_hid_keyboard_press(HID_USAGE_KEY_KEYBOARD_D);
        zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
        d_pressed = true;
        k_work_schedule(&d_work, K_MSEC(rand_range(p->d_press_min, p->d_press_max)));
    } else {
        zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_D);
        zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
        d_pressed = false;
        k_work_schedule(&d_work, K_MSEC(rand_range(p->d_rel_min, p->d_rel_max)));
    }
}

static void right_work_handler(struct k_work *work) {
    if (!is_running) return;

    const struct macro_preset *p = &presets[current_preset];

    if (!right_pressed) {
        zmk_hid_keyboard_press(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
        right_pressed = true;
        k_work_schedule(&right_work, K_MSEC(rand_range(p->r_press_min, p->r_press_max)));
    } else {
        zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
        right_pressed = false;
        k_work_schedule(&right_work, K_MSEC(rand_range(p->r_rel_min, p->r_rel_max)));
    }
}

static void switch_work_handler(struct k_work *work) {
    if (!is_running) return;

    pick_next_preset(false);
    k_work_schedule(&switch_work, K_MSEC(rand_range(300000, 600000)));
}

static int on_keymap_binding_pressed(struct zmk_behavior_binding *binding,
                                     struct zmk_behavior_binding_event event) {
    is_running = !is_running;

    if (is_running) {
        srand((unsigned int)k_uptime_get_32());
        d_pressed = false;
        right_pressed = false;

        pick_next_preset(true);
        const struct macro_preset *p = &presets[current_preset];

        k_work_schedule(&d_work, K_NO_WAIT);
        k_work_schedule(&right_work, K_MSEC(rand_range(p->r_rel_min, p->r_rel_max)));
        k_work_schedule(&switch_work, K_MSEC(rand_range(300000, 600000)));
    } else {
        k_work_cancel_delayable(&d_work);
        k_work_cancel_delayable(&right_work);
        k_work_cancel_delayable(&switch_work);

        if (d_pressed) {
            zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_D);
            d_pressed = false;
        }
        if (right_pressed) {
            zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
            right_pressed = false;
        }
        zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_keymap_binding_released(struct zmk_behavior_binding *binding,
                                      struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static int behavior_random_macro_init(const struct device *dev) {
    k_work_init_delayable(&d_work, d_work_handler);
    k_work_init_delayable(&right_work, right_work_handler);
    k_work_init_delayable(&switch_work, switch_work_handler);
    return 0;
}

static const struct behavior_driver_api behavior_random_macro_driver_api = {
    .binding_pressed = on_keymap_binding_pressed,
    .binding_released = on_keymap_binding_released,
};

#define RANDOM_MACRO_INST(n)                                                                       \
    BEHAVIOR_DT_INST_DEFINE(n, behavior_random_macro_init, NULL, NULL, NULL, POST_KERNEL,          \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,                                   \
                            &behavior_random_macro_driver_api);

DT_INST_FOREACH_STATUS_OKAY(RANDOM_MACRO_INST)
