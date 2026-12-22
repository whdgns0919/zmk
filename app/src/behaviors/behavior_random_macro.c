#define DT_DRV_COMPAT zmk_behavior_random_macro

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/hid.h>
#include <zmk/endpoints.h>
#include <dt-bindings/zmk/hid_usage.h>
#include <dt-bindings/zmk/hid_usage_pages.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

/* 프리셋 구조체 정의 */
struct macro_preset {
    uint32_t d_press_min;
    uint32_t d_press_max;
    uint32_t d_wait_min;
    uint32_t d_wait_max;
    uint32_t right_press_min;
    uint32_t right_press_max;
    uint32_t cycle_wait_min;
    uint32_t cycle_wait_max;
};

/* 프리셋 목록 */
static const struct macro_preset presets[] = {
    { 60, 110,  80, 150,  60, 110, 200, 400 },
    { 70, 130, 100, 180,  70, 130, 250, 450 },
    { 50,  95,  70, 130,  55, 100, 180, 350 },
};

#define NUM_PRESETS ARRAY_SIZE(presets)

/* 상태 머신 단계 정의 */
enum macro_state {
    STATE_IDLE = 0,
    STATE_BASE_D_DOWN,
    STATE_BASE_D_UP,
    STATE_BASE_R_DOWN,
    STATE_BASE_R_UP,
    STATE_EXTRA_1_RF_DOWN,
    STATE_EXTRA_1_RF_UP,
    STATE_EXTRA_2_LEFT_DOWN,
    STATE_EXTRA_2_LEFT_UP,
    STATE_EXTRA_3_R_UP_LOOP_START,
    STATE_EXTRA_3_UP_PULSE,
    STATE_EXTRA_3_R_END,
    STATE_EXTRA_4_R_ONLY_END,
    STATE_EXTRA_5_R_UP_LOOP_START,
    STATE_EXTRA_5_UP_PULSE,
    STATE_EXTRA_5_R_UP_LOOP_END,
};

struct behavior_random_macro_data {
    bool active;
    enum macro_state state;
    struct k_work_delayable work;
    uint8_t current_preset;
    uint32_t next_extra_time_ms;
    uint8_t extra_run_count;
    uint8_t extra_target_count;
    uint32_t extra_step_end_ms;
    bool up_pressed;
};

/* 자체 내장 난수 생성기 (별도 CONFIG 없이 동작) */
static uint32_t custom_rand32(void) {
    static uint32_t seed = 0;
    if (seed == 0) {
        seed = k_uptime_get_32() ^ 0x9E3779B9u;
        if (seed == 0) {
            seed = 0x12345678u;
        }
    }
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed + k_cycle_get_32();
}

static uint32_t rand_range(uint32_t min_val, uint32_t max_val) {
    if (max_val <= min_val) {
        return min_val;
    }
    return min_val + (custom_rand32() % (max_val - min_val + 1));
}

/* HID 키 입력/해제 헬퍼 (Keychron ZMK 표준) */
static void press_key(uint32_t usage_id) {
    zmk_hid_keyboard_press(usage_id);
    zmk_endpoints_send_report(HID_USAGE_KEY);
}

static void release_key(uint32_t usage_id) {
    zmk_hid_keyboard_release(usage_id);
    zmk_endpoints_send_report(HID_USAGE_KEY);
}

/* 모든 사용 키 강제 해제 (중지 시 끼임 방지) */
static void release_all_macro_keys(void) {
    zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_D);
    zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_F);
    zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
    zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_LEFTARROW);
    zmk_hid_keyboard_release(HID_USAGE_KEY_KEYBOARD_UPARROW);
    zmk_endpoints_send_report(HID_USAGE_KEY);
}

static void schedule_next_extra(struct behavior_random_macro_data *data) {
    data->next_extra_time_ms = k_uptime_get_32() + rand_range(102500, 107500);
}

static void macro_work_handler(struct k_work *work) {
    struct k_work_delayable *dwork = k_work_delayable_from_work(work);
    struct behavior_random_macro_data *data =
        CONTAINER_OF(dwork, struct behavior_random_macro_data, work);

    if (!data->active) {
        release_all_macro_keys();
        return;
    }

    const struct macro_preset *p = &presets[data->current_preset];
    uint32_t now = k_uptime_get_32();
    uint32_t next_delay = 50;

    switch (data->state) {
    /* ================= 기본 루프 ================= */
    case STATE_BASE_D_DOWN:
        /* 105초 경과 시 0.6~0.9초 무입력 대기 후 추가 패턴 분기 */
        if ((int32_t)(now - data->next_extra_time_ms) >= 0) {
            data->state = STATE_EXTRA_1_RF_DOWN;
            next_delay = rand_range(600, 900);
            break;
        }
        press_key(HID_USAGE_KEY_KEYBOARD_D);
        data->state = STATE_BASE_D_UP;
        next_delay = rand_range(p->d_press_min, p->d_press_max);
        break;

    case STATE_BASE_D_UP:
        release_key(HID_USAGE_KEY_KEYBOARD_D);
        data->state = STATE_BASE_R_DOWN;
        next_delay = rand_range(p->d_wait_min, p->d_wait_max);
        break;

    case STATE_BASE_R_DOWN:
        press_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        data->state = STATE_BASE_R_UP;
        next_delay = rand_range(p->right_press_min, p->right_press_max);
        break;

    case STATE_BASE_R_UP:
        release_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        data->state = STATE_BASE_D_DOWN;
        next_delay = rand_range(p->cycle_wait_min, p->cycle_wait_max);
        break;
    /* ================= 추가 패턴 ================= */
    /* 1단계: 오른쪽 화살표 + F 동시 입력 (0.7~1.2초 유지) */
    case STATE_EXTRA_1_RF_DOWN:
        press_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        press_key(HID_USAGE_KEY_KEYBOARD_F);
        data->state = STATE_EXTRA_1_RF_UP;
        next_delay = rand_range(700, 1200);
        break;

    case STATE_EXTRA_1_RF_UP:
        release_key(HID_USAGE_KEY_KEYBOARD_F);
        release_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        data->state = STATE_EXTRA_2_LEFT_DOWN;
        next_delay = rand_range(80, 140);
        break;

    /* 2단계: 왼쪽 화살표 1.5초 유지 */
    case STATE_EXTRA_2_LEFT_DOWN:
        press_key(HID_USAGE_KEY_KEYBOARD_LEFTARROW);
        data->state = STATE_EXTRA_2_LEFT_UP;
        next_delay = rand_range(1450, 1550);
        break;

    case STATE_EXTRA_2_LEFT_UP:
        release_key(HID_USAGE_KEY_KEYBOARD_LEFTARROW);
        data->state = STATE_EXTRA_3_R_UP_LOOP_START;
        next_delay = rand_range(80, 140);
        break;

    /* 3단계: 오른쪽 화살표(4초) 유지 중 위쪽 화살표 반복 연타 (0.1~0.2초 누름 / 0.2~0.3초 뗌) */
    case STATE_EXTRA_3_R_UP_LOOP_START:
        press_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        data->extra_step_end_ms = now + rand_range(3950, 4050);
        data->up_pressed = false;
        data->state = STATE_EXTRA_3_UP_PULSE;
        next_delay = rand_range(50, 100);
        break;

    case STATE_EXTRA_3_UP_PULSE:
        if ((int32_t)(now - data->extra_step_end_ms) >= 0) {
            if (data->up_pressed) {
                release_key(HID_USAGE_KEY_KEYBOARD_UPARROW);
                data->up_pressed = false;
            }
            data->state = STATE_EXTRA_3_R_END;
            next_delay = 10;
            break;
        }

        if (!data->up_pressed) {
            press_key(HID_USAGE_KEY_KEYBOARD_UPARROW);
            data->up_pressed = true;
            next_delay = rand_range(100, 200);
        } else {
            release_key(HID_USAGE_KEY_KEYBOARD_UPARROW);
            data->up_pressed = false;
            next_delay = rand_range(200, 300);
        }
        break;

    case STATE_EXTRA_3_R_END:
        release_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        press_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        data->state = STATE_EXTRA_4_R_ONLY_END;
        /* 4단계: 오른쪽 화살표 단독 3초 유지 */
        next_delay = rand_range(2950, 3050);
        break;

    /* 4단계: 오른쪽 화살표 단독 3초 유지 종료 */
    case STATE_EXTRA_4_R_ONLY_END:
        release_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        data->state = STATE_EXTRA_5_R_UP_LOOP_START;
        next_delay = rand_range(60, 110);
        break;

    /* 5단계: 오른쪽 화살표(3초) 유지 중 위쪽 화살표 반복 연타 (0.1~0.2초 누름 / 0.2~0.3초 뗌) */
    case STATE_EXTRA_5_R_UP_LOOP_START:
        press_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);
        data->extra_step_end_ms = now + rand_range(2950, 3050);
        data->up_pressed = false;
        data->state = STATE_EXTRA_5_UP_PULSE;
        next_delay = rand_range(50, 100);
        break;

    case STATE_EXTRA_5_UP_PULSE:
        if ((int32_t)(now - data->extra_step_end_ms) >= 0) {
            if (data->up_pressed) {
                release_key(HID_USAGE_KEY_KEYBOARD_UPARROW);
                data->up_pressed = false;
            }
            data->state = STATE_EXTRA_5_R_UP_LOOP_END;
            next_delay = 10;
            break;
        }

        if (!data->up_pressed) {
            press_key(HID_USAGE_KEY_KEYBOARD_UPARROW);
            data->up_pressed = true;
            next_delay = rand_range(100, 200);
        } else {
            release_key(HID_USAGE_KEY_KEYBOARD_UPARROW);
            data->up_pressed = false;
            next_delay = rand_range(200, 300);
        }
        break;

    case STATE_EXTRA_5_R_UP_LOOP_END:
        release_key(HID_USAGE_KEY_KEYBOARD_RIGHTARROW);

        /* 프리셋 로테이션 (3~5회마다 변경) */
        data->extra_run_count++;
        if (data->extra_run_count >= data->extra_target_count) {
            data->current_preset = (data->current_preset + 1) % NUM_PRESETS;
            data->extra_run_count = 0;
            data->extra_target_count = rand_range(3, 5);
        }

        schedule_next_extra(data);
        data->state = STATE_BASE_D_DOWN;
        next_delay = rand_range(150, 250);
        break;

    default:
        data->state = STATE_BASE_D_DOWN;
        next_delay = 50;
        break;
    }

    k_work_reschedule(&data->work, K_MSEC(next_delay));
}

static int on_keymap_binding_pressed(struct zmk_behavior_binding *binding,
                                     struct zmk_behavior_binding_event event) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    struct behavior_random_macro_data *data = dev->data;

    data->active = !data->active;

    if (data->active) {
        data->current_preset = custom_rand32() % NUM_PRESETS;
        data->extra_run_count = 0;
        data->extra_target_count = rand_range(3, 5);
        schedule_next_extra(data);
        data->state = STATE_BASE_D_DOWN;
        k_work_reschedule(&data->work, K_MSEC(50));
    } else {
        k_work_cancel_delayable(&data->work);
        release_all_macro_keys();
    }

    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_keymap_binding_released(struct zmk_behavior_binding *binding,
                                      struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static int behavior_random_macro_init(const struct device *dev) {
    struct behavior_random_macro_data *data = dev->data;
    data->active = false;
    data->state = STATE_IDLE;
    k_work_init_delayable(&data->work, macro_work_handler);
    return 0;
}

static const struct behavior_driver_api behavior_random_macro_driver_api = {
    .binding_pressed = on_keymap_binding_pressed,
    .binding_released = on_keymap_binding_released,
};

#define RANDOM_MACRO_INST(n)                                                    \
    static struct behavior_random_macro_data behavior_random_macro_data_##n = {}; \
    BEHAVIOR_DT_INST_DEFINE(n, behavior_random_macro_init, NULL,                \
                            &behavior_random_macro_data_##n, NULL, POST_KERNEL, \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,                \
                            &behavior_random_macro_driver_api);

DT_INST_FOREACH_STATUS_OKAY(RANDOM_MACRO_INST)
