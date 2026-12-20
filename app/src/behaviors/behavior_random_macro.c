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
    uint32_t d_press_min, d_press_max, d_rel_min, d_rel_max;
    uint32_t r_rel_min, r_rel_max, r_press_min, r_press_max;
};

static const struct macro_preset presets[5] = {
    { 1700, 2300, 500, 800, 1700, 2300, 500, 800 },
    { 1600, 2400, 600, 900, 1600, 2400, 600, 900 },
    { 1800, 2200, 700, 1000, 1800, 2200, 700, 1000 },
    { 1900, 2300, 600, 1000, 1900, 2300, 600, 1000 },
    { 1500, 2500, 500, 1000, 1500, 2500, 500, 1000 }
};

static bool is_running = false;
static bool extra_active = false;
static int extra_step = 0;
static uint32_t step_hold_rem_ms = 0;

static bool d_pressed = false;
static bool right_pressed = false;
static bool left_pressed = false;
static bool f_pressed = false;
static bool up_pressed = false;

static int current_preset = 0;
static int extra_exec_count = 0;
static int extra_switch_target = 3;

static struct k_work_delayable d_work;
static struct k_work_delayable right_work;
static struct k_work_delayable extra_work;
static struct k_work_delayable up_work;

static uint32_t rand_range(uint32_t min_ms, uint32_t max_ms) {
    if (max_ms <= min_ms) return min_ms;
    return min_ms + ((uint32_t)rand() % (max_ms - min_ms + 1));
}

static void pick_next_preset(bool allow_same) {
    if (allow_same) {
        current_preset = rand() % 5;
    } else {
        int next = rand() % 4;
        if (next >= current_preset) next += 1;
        current_preset = next;
    }
}

static void release_all_macro_keys(void) {
    bool changed = false;
    if (d_pressed) { zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_D); d_pressed = false; changed = true; }
    if (right_pressed) { zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_RIGHTARROW); right_pressed = false; changed = true; }
    if (left_pressed) { zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_LEFTARROW); left_pressed = false; changed = true; }
    if (f_pressed) { zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_F); f_pressed = false; changed = true; }
    if (up_pressed) { zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_UPARROW); up_pressed = false; changed = true; }
    if (changed) zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
}

static void d_work_handler(struct k_work *work) {
    if (!is_running || extra_active) return;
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
    if (!is_running || extra_active) return;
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

static void up_work_handler(struct k_work *work) {
    if (!is_running || !extra_active) return;
    if (!up_pressed) {
        zmk_hid_keyboard_press(HID_USAGE_KEY_KEYBOARD_UPARROW);
        zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
        up_pressed = true;
    } else {
        zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_UPARROW);
        zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
        up_pressed = false;
    }
    k_work_schedule(&up_work, K_MSEC(rand_range(200, 400)));
}
static void extra_work_handler(struct k_work *work) {
    if (!is_running) return;
    switch (extra_step) {
        case 0: {
            extra_active = true;
            k_work_cancel_delayable(&d_work);
            k_work_cancel_delayable(&right_work);
            release_all_macro_keys();
            uint32_t total_r = rand_range(600, 800);
            uint32_t f_dur = rand_range(500, 700);
            if (f_dur > total_r) f_dur = total_r;
            step_hold_rem_ms = total_r - f_dur;
            zmk_hid_keyboard_press(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
            right_pressed = true;
            zmk_hid_keyboard_press(HID_USAGE_KEY_KEYBOARD_F);
            f_pressed = true;
            zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
            extra_step = 1;
            k_work_schedule(&extra_work, K_MSEC(f_dur));
            break;
        }
        case 1: {
            if (f_pressed) {
                zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_F);
                f_pressed = false;
                zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
            }
            extra_step = 2;
            k_work_schedule(&extra_work, K_MSEC(step_hold_rem_ms));
            break;
        }
        case 2: {
            if (right_pressed) {
                zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
                right_pressed = false;
            }
            zmk_hid_keyboard_press(HID_USAGE_KEY_KEYBOARD_LEFTARROW);
            left_pressed = true;
            zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
            extra_step = 3;
            k_work_schedule(&extra_work, K_MSEC(rand_range(1300, 1700)));
            break;
        }
        case 3: {
            if (left_pressed) {
                zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_LEFTARROW);
                left_pressed = false;
            }
            uint32_t total_r = rand_range(600, 800);
            uint32_t f_dur = rand_range(500, 700);
            if (f_dur > total_r) f_dur = total_r;
            step_hold_rem_ms = total_r - f_dur;
            zmk_hid_keyboard_press(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
            right_pressed = true;
            zmk_hid_keyboard_press(HID_USAGE_KEY_KEYBOARD_F);
            f_pressed = true;
            zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
            extra_step = 4;
            k_work_schedule(&extra_work, K_MSEC(f_dur));
            break;
        }
        case 4: {
            if (f_pressed) {
                zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_F);
                f_pressed = false;
                zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
            }
            extra_step = 5;
            k_work_schedule(&extra_work, K_MSEC(step_hold_rem_ms));
            break;
        }
        case 5: {
            if (!right_pressed) {
                zmk_hid_keyboard_press(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
                right_pressed = true;
                zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
            }
            k_work_schedule(&up_work, K_NO_WAIT);
            extra_step = 6;
            k_work_schedule(&extra_work, K_MSEC(rand_range(3000, 5000)));
            break;
        }
        case 6: {
            k_work_cancel_delayable(&up_work);
            if (up_pressed) {
                zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_UPARROW);
                up_pressed = false;
                zmk_endpoints_send_report(KEYBOARD_USAGE_PAGE);
            }
            extra_step = 7;
            k_work_schedule(&extra_work, K_MSEC(rand_range(2000, 4000)));
            break;
        }
        case 7: {
            k_work_schedule(&up_work, K_NO_WAIT);
            extra_step = 8;
            k_work_schedule(&extra_work, K_MSEC(rand_range(2000, 4000)));
            break;
        }
        case 8: {
            k_work_cancel_delayable(&up_work);
            release_all_macro_keys();
            extra_active = false;
            extra_step = 0;
            extra_exec_count++;
            if (extra_exec_count >= extra_switch_target) {
                pick_next_preset(false);
                extra_exec_count = 0;
                extra_switch_target = (int)rand_range(3, 5);
            }
            k_work_schedule(&extra_work, K_MSEC(rand_range(102500, 107500)));
            const struct macro_preset *p = &presets[current_preset];
            k_work_schedule(&d_work, K_NO_WAIT);
            k_work_schedule(&right_work, K_MSEC(rand_range(p->r_rel_min, p->r_rel_max)));
            break;
        }
    }
}

static int on_keymap_binding_pressed(struct zmk_behavior_binding *binding,
                                     struct zmk_behavior_binding_event event) {
    is_running = !is_running;
    if (is_running) {
        srand((unsigned int)k_uptime_get_32());
        extra_active = false;
        extra_step = 0;
        d_pressed = false;
        right_pressed = false;
        left_pressed = false;
        f_pressed = false;
        up_pressed = false;
        pick_next_preset(true);
        extra_exec_count = 0;
        extra_switch_target = (int)rand_range(3, 5);
        const struct macro_preset *p = &presets[current_preset];
        k_work_schedule(&d_work, K_NO_WAIT);
        k_work_schedule(&right_work, K_MSEC(rand_range(p->r_rel_min, p->r_rel_max)));
        k_work_schedule(&extra_work, K_MSEC(rand_range(102500, 107500)));
    } else {
        k_work_cancel_delayable(&d_work);
        k_work_cancel_delayable(&right_work);
        k_work_cancel_delayable(&extra_work);
        k_work_cancel_delayable(&up_work);
        extra_active = false;
        extra_step = 0;
        release_all_macro_keys();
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
    k_work_init_delayable(&extra_work, extra_work_handler);
    k_work_init_delayable(&up_work, up_work_handler);
    return 0;
}

static const struct behavior_driver_api behavior_random_macro_driver_api = {
    .binding_pressed = on_keymap_binding_pressed,
    .binding_released = on_keymap_binding_released,
};

#define RANDOM_MACRO_INST(n) BEHAVIOR_DT_INST_DEFINE(n, behavior_random_macro_init, NULL, NULL, NULL, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_random_macro_driver_api);

DT_INST_FOREACH_STATUS_OKAY(RANDOM_MACRO_INST)
