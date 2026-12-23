#define DT_DRV_COMPAT zmk_behavior_random_macro

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <dt-bindings/zmk/keys.h>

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
    STATE_EXTRA_LEFT_START,
    STATE_EXTRA_UP_PULSE_1,
    STATE_EXTRA_UP_GAP,
    STATE_EXTRA_UP_PULSE_2,
    STATE_EXTRA_LEFT_HOLD_END,
};

struct behavior_random_macro_data {
    bool active;
    enum macro_state state;
    struct k_work_delayable work;
    uint8_t current_preset;
    uint32_t next_extra_time_ms;
    uint8_t extra_run_count;
    uint8_t extra_target_count;
    uint32_t left_end_ms;
    uint32_t up_burst_end_ms;
    bool up_pressed;
};

/* 자체 내장 난수 생성기 */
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

/* Keychron ZMK 표준 키 입력/해제 헬퍼 */
static void press_key(uint32_t keycode) {
    raise_zmk_keycode_state_changed_from_encoded(keycode, true, k_uptime_get());
}

static void release_key(uint32_t keycode) {
    raise_zmk_keycode_state_changed_from_encoded(keycode, false, k_uptime_get());
}

/* 모든 사용 키 강제 해제 (중지 시 끼임 방지) */
static void release_all_macro_keys(void) {
    int64_t ts = k_uptime_get();
    raise_zmk_keycode_state_changed_from_encoded(D, false, ts);
    raise_zmk_keycode_state_changed_from_encoded(RIGHT, false, ts);
    raise_zmk_keycode_state_changed_from_encoded(LEFT, false, ts);
    raise_zmk_keycode_state_changed_from_encoded(UP, false, ts);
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
        if ((int32_t)(now - data->next_extra_time_ms) >= 0) {
            /* 사전 대기: 1.5 ~ 2.0초 */
            data->state = STATE_EXTRA_LEFT_START;
            next_delay = rand_range(1500, 2000);
            break;
        }
        press_key(D);
        data->state = STATE_BASE_D_UP;
        next_delay = rand_range(p->d_press_min, p->d_press_max);
        break;

    case STATE_BASE_D_UP:
        release_key(D);
        data->state = STATE_BASE_R_DOWN;
        next_delay = rand_range(p->d_wait_min, p->d_wait_max);
        break;

    case STATE_BASE_R_DOWN:
        press_key(RIGHT);
        data->state = STATE_BASE_R_UP;
        next_delay = rand_range(p->right_press_min, p->right_press_max);
        break;

    case STATE_BASE_R_UP:
        release_key(RIGHT);
        data->state = STATE_BASE_D_DOWN;
        next_delay = rand_range(p->cycle_wait_min, p->cycle_wait_max);
        break;

    /* ================= 추가 패턴 ================= */
    /* 1단계: <- (LEFT) 16~18초 유지 시작 + 0.2~0.5초 후 1차 UP 연타 예약 */
    case STATE_EXTRA_LEFT_START: {
        uint32_t left_duration = rand_range(16000, 18000);
        uint32_t first_up_delay = rand_range(200, 500);

        press_key(LEFT);
        data->left_end_ms = now + left_duration;
        data->up_burst_end_ms = now + first_up_delay + rand_range(2300, 2700);
        data->up_pressed = false;
        data->state = STATE_EXTRA_UP_PULSE_1;
        next_delay = first_up_delay;
        break;
    }

    /* 2단계: 1차 UP 연타 (2.3~2.7초 동안 100~200ms 누름 / 200~300ms 뗌) */
    case STATE_EXTRA_UP_PULSE_1:
        if ((int32_t)(now - data->left_end_ms) >= 0) {
            if (data->up_pressed) {
                release_key(UP);
                data->up_pressed = false;
            }
            data->state = STATE_EXTRA_LEFT_HOLD_END;
            next_delay = 1;
            break;
        }

        if ((int32_t)(now - data->up_burst_end_ms) >= 0) {
            if (data->up_pressed) {
                release_key(UP);
                data->up_pressed = false;
            }
            /* 연타 종료 후 1.5 ~ 2.5초 대기 */
            data->state = STATE_EXTRA_UP_GAP;
            next_delay = rand_range(1500, 2500);
            break;
        }

        if (!data->up_pressed) {
            press_key(UP);
            data->up_pressed = true;
            next_delay = rand_range(100, 200);
        } else {
            release_key(UP);
            data->up_pressed = false;
            next_delay = rand_range(200, 300);
        }
        break;
    /* 3단계: 1.5~2.5초 대기 후 2차 UP 연타 (2.8~4.2초) 준비 */
    case STATE_EXTRA_UP_GAP:
        if ((int32_t)(now - data->left_end_ms) >= 0) {
            data->state = STATE_EXTRA_LEFT_HOLD_END;
            next_delay = 1;
            break;
        }
        data->up_burst_end_ms = now + rand_range(2800, 4200);
        data->up_pressed = false;
        data->state = STATE_EXTRA_UP_PULSE_2;
        next_delay = 1;
        break;

    /* 4단계: 2차 UP 연타 (2.8~4.2초 동안 100~200ms 누름 / 200~300ms 뗌) */
    case STATE_EXTRA_UP_PULSE_2:
        if ((int32_t)(now - data->left_end_ms) >= 0 ||
            (int32_t)(now - data->up_burst_end_ms) >= 0) {
            if (data->up_pressed) {
                release_key(UP);
                data->up_pressed = false;
            }
            data->state = STATE_EXTRA_LEFT_HOLD_END;
            if ((int32_t)(data->left_end_ms - now) > 0) {
                next_delay = data->left_end_ms - now;
            } else {
                next_delay = 1;
            }
            break;
        }

        if (!data->up_pressed) {
            press_key(UP);
            data->up_pressed = true;
            next_delay = rand_range(100, 200);
        } else {
            release_key(UP);
            data->up_pressed = false;
            next_delay = rand_range(200, 300);
        }
        break;

    /* 5단계: <- (LEFT) 해제 및 타이머 재설정 / 프리셋 로테이션 */
    case STATE_EXTRA_LEFT_HOLD_END:
        if (data->up_pressed) {
            release_key(UP);
            data->up_pressed = false;
        }
        release_key(LEFT);

        /* 프리셋 로테이션 (3~5회마다 변경) */
        data->extra_run_count++;
        if (data->extra_run_count >= data->extra_target_count) {
            data->current_preset = (data->current_preset + 1) % NUM_PRESETS;
            data->extra_run_count = 0;
            data->extra_target_count = rand_range(3, 5);
        }

        /* <- 키를 뗀 시점부터 다음 추가 패턴 타이머(102.5~107.5초) 재설정 */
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
        data->up_pressed = false;
        schedule_next_extra(data);
        data->state = STATE_BASE_D_DOWN;
        k_work_reschedule(&data->work, K_MSEC(50));
    } else {
        k_work_cancel_delayable(&data->work);
        data->up_pressed = false;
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
    data->up_pressed = false;
    k_work_init_delayable(&data->work, macro_work_handler);
    return 0;
}

static const struct behavior_driver_api behavior_random_macro_driver_api = {
    .binding_pressed = on_keymap_binding_pressed,
    .binding_released = on_keymap_binding_released,
};

#define RANDOM_MACRO_INST(n)                                                      \
    static struct behavior_random_macro_data behavior_random_macro_data_##n = {}; \
    BEHAVIOR_DT_INST_DEFINE(n, behavior_random_macro_init, NULL,                  \
                            &behavior_random_macro_data_##n, NULL, POST_KERNEL,   \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,                  \
                            &behavior_random_macro_driver_api);

DT_INST_FOREACH_STATUS_OKAY(RANDOM_MACRO_INST)
