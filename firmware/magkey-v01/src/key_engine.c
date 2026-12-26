#include "key_engine.h"
#include "config.h"
#ifdef HOST_TEST
#include "host_stubs.h"
#else
#include "board.h"
#include "py32f002b_ll_bus.h"
#endif

static const uint16_t k_gear_mv[GEAR_COUNT] = GEAR_VOLTAGE_MV;

static uint8_t   s_gear = GEAR_DEFAULT;
static uint16_t  s_depth;
static bool      s_pressed;
static bool      s_live;                /* 只有正常扫描才为真。校准和档位灯期间霍尔不能按下 */
static bool      s_press_high = true;   /* 按下时 ADC 升高。为假则 ADC 降低，比较方向反过来 */
static uint16_t  s_rest_level;          /* 静止端。等于这个值不算按下 */
static bool      s_calibrated;
static key_cal_t s_cal;
static uint16_t  s_thr[GEAR_COUNT];

static bool     s_capturing;
static bool     s_stroke;
static bool     s_seen;
static uint8_t  s_strokes;
static uint16_t s_cap_min;
static uint16_t s_cap_max;
static uint16_t s_rest_ref;
static uint16_t s_press_ext;

static inline void key_out_write(bool pressed)
{
#if KEY_OUT_ACTIVE_HIGH
    /* PB2 高 → Q1 导通 → J3.KEY1 低 */
    if (pressed) LL_GPIO_SetOutputPin(KEY_OUT_GPIO_PORT, KEY_OUT_GPIO_PIN);
    else         LL_GPIO_ResetOutputPin(KEY_OUT_GPIO_PORT, KEY_OUT_GPIO_PIN);
#else
    /* PB2 低 → Q1 关断 → J3.KEY1 被 R5 拉高 = 按下。
     * PB2 高 → Q1 导通 → J3.KEY1 低 = 松开。 */
    if (pressed) LL_GPIO_ResetOutputPin(KEY_OUT_GPIO_PORT, KEY_OUT_GPIO_PIN);
    else         LL_GPIO_SetOutputPin(KEY_OUT_GPIO_PORT, KEY_OUT_GPIO_PIN);
#endif
}

void key_engine_init(void)
{
    LL_IOP_GRP1_EnableClock(LL_IOP_GRP1_PERIPH_GPIOB);
    s_pressed = false;
    s_live = false;
    s_calibrated = false;
    s_capturing = false;
    s_press_high = (CAL_DEFAULT_BOTTOM_ADC >= CAL_DEFAULT_REST_ADC);
    s_rest_level = CAL_DEFAULT_REST_ADC;
    s_cal.rest_adc = CAL_DEFAULT_REST_ADC;
    s_cal.bottom_adc = CAL_DEFAULT_BOTTOM_ADC;
    key_out_write(false);
    LL_GPIO_SetPinMode(KEY_OUT_GPIO_PORT, KEY_OUT_GPIO_PIN, LL_GPIO_MODE_OUTPUT);
    LL_GPIO_SetPinOutputType(KEY_OUT_GPIO_PORT, KEY_OUT_GPIO_PIN, LL_GPIO_OUTPUT_PUSHPULL);
    LL_GPIO_SetPinSpeed(KEY_OUT_GPIO_PORT, KEY_OUT_GPIO_PIN, LL_GPIO_SPEED_FREQ_LOW);
    LL_GPIO_SetPinPull(KEY_OUT_GPIO_PORT, KEY_OUT_GPIO_PIN, LL_GPIO_PULL_NO);
}

static uint16_t adc_dist(uint16_t a, uint16_t b)
{
    return (a > b) ? (uint16_t)(a - b) : (uint16_t)(b - a);
}

/* 未校准：0.15 V 到 2.80 V 的两端和中点。不套校准后的内三档。 */
static uint16_t factory_point(uint8_t gear)
{
    uint8_t i = (uint8_t)(gear - 1U);
    uint16_t lo = CAL_DEFAULT_REST_ADC;
    uint16_t hi = CAL_DEFAULT_BOTTOM_ADC;
    if (hi >= lo) {
        return (uint16_t)(lo + ((uint32_t)(hi - lo) * i) / (GEAR_COUNT - 1U));
    }
    return (uint16_t)(lo - ((uint32_t)(lo - hi) * i) / (GEAR_COUNT - 1U));
}

/* 校准后：静止到按下分成 5 步（i = 0..4）。红/绿/蓝取 i = 1、2、3。
 * 0 和 4 不是档。按下电压升高时，这就是最低到最高的次低、中点、次高。 */
static uint16_t inner_point(uint16_t rest, uint16_t pressed, uint8_t gear)
{
    if (pressed >= rest) {
        return (uint16_t)(rest + ((uint32_t)(pressed - rest) * gear) / 4U);
    }
    return (uint16_t)(rest - ((uint32_t)(rest - pressed) * gear) / 4U);
}

static void scale_thresholds(uint16_t rest, uint16_t pressed)
{
    s_press_high = (pressed >= rest);
    s_rest_level = rest;
    for (uint8_t i = 0; i < GEAR_COUNT; i++) {
        s_thr[i] = inner_point(rest, pressed, (uint8_t)(i + 1U));
    }
}

void key_engine_set_cal(const key_cal_t *cal)
{
    if (cal == 0 || cal->bottom_adc == cal->rest_adc) {
        s_calibrated = false;
        s_press_high = (CAL_DEFAULT_BOTTOM_ADC >= CAL_DEFAULT_REST_ADC);
        s_rest_level = CAL_DEFAULT_REST_ADC;
        s_cal.rest_adc = CAL_DEFAULT_REST_ADC;
        s_cal.bottom_adc = CAL_DEFAULT_BOTTOM_ADC;
        return;
    }
    s_cal = *cal;
    s_calibrated = true;
    scale_thresholds(cal->rest_adc, cal->bottom_adc);
}

const key_cal_t *key_engine_get_cal(void)
{
    return &s_cal;
}

bool key_engine_is_calibrated(void)
{
    return s_calibrated;
}

uint16_t key_engine_effective_rest(void)
{
    return s_calibrated ? s_cal.rest_adc : MV_TO_ADC(HALL_V_LOW_MV);
}

void key_engine_cal_begin(void)
{
    s_capturing = true;
    s_stroke = false;
    s_seen = false;
    s_strokes = 0;
    s_cap_min = 0;
    s_cap_max = 0;
    s_rest_ref = 0;
    s_press_ext = 0;
}

bool key_engine_cal_feed(uint16_t adc)
{
    if (!s_capturing) {
        return false;
    }
    if (!s_seen) {
        s_cap_min = adc;
        s_cap_max = adc;
        s_rest_ref = adc;
        s_press_ext = adc;
        s_seen = true;
        return false;
    }
    if (adc < s_cap_min) s_cap_min = adc;
    if (adc > s_cap_max) s_cap_max = adc;

    /* 离开静止超过约 0.10 V 算按下，不论电压是升还是降。回到静止附近算松开。
     * 按到底的一端取三次里离静止最远的采样，蓝档放在这一端，不放在静止端。 */
    uint16_t delta = MV_TO_ADC(CAL_PRESS_DELTA_MV);
    uint16_t away = adc_dist(adc, s_rest_ref);
    if (!s_stroke) {
        if (away >= delta) {
            s_stroke = true;
            if (away > adc_dist(s_press_ext, s_rest_ref)) {
                s_press_ext = adc;
            }
            if (s_strokes < 255U) s_strokes++;
        }
    } else {
        if (away > adc_dist(s_press_ext, s_rest_ref)) {
            s_press_ext = adc;
        }
        if (away <= (delta / 4U)) {
            s_stroke = false;
            if (s_strokes >= CAL_PRESS_COUNT) {
                s_capturing = false;
                return true;
            }
        }
    }
    return false;
}

uint16_t key_engine_cal_min(void)
{
    return s_cap_min;
}

uint16_t key_engine_cal_max(void)
{
    return s_cap_max;
}

uint16_t key_engine_cal_rest(void)
{
    return s_rest_ref;
}

uint16_t key_engine_cal_pressed(void)
{
    return s_press_ext;
}

uint8_t key_engine_cal_presses(void)
{
    return s_strokes;
}

void key_engine_set_gear(uint8_t gear)
{
    if (gear < 1U) gear = 1U;
    if (gear > GEAR_COUNT) gear = GEAR_COUNT;
    s_gear = gear;
}

uint8_t key_engine_get_gear(void)
{
    return s_gear;
}

uint16_t key_engine_gear_voltage_mv(uint8_t gear)
{
    if (gear < 1U || gear > GEAR_COUNT) return 0;
    if (!s_calibrated) return k_gear_mv[gear - 1U];
    return (uint16_t)(((uint32_t)s_thr[gear - 1U] * ADC_VREF_MV) / ADC_FULL_SCALE);
}

uint16_t key_engine_gear_travel(uint8_t gear)
{
    uint32_t span_mv = HALL_V_HIGH_MV - HALL_V_LOW_MV;
    uint16_t mv = key_engine_gear_voltage_mv(gear);
    uint32_t dm = (mv > HALL_V_LOW_MV) ? ((uint32_t)mv - HALL_V_LOW_MV) : 0U;
    return (uint16_t)((dm * SWITCH_TOTAL_TRAVEL + span_mv / 2U) / span_mv);
}

uint16_t key_engine_gear_threshold_adc(uint8_t gear)
{
    if (gear < 1U || gear > GEAR_COUNT) return 0;
    if (!s_calibrated) {
        return factory_point(gear);
    }
    return s_thr[gear - 1U];
}

static uint16_t adc_to_depth(uint16_t adc)
{
    uint16_t rest = MV_TO_ADC(HALL_V_LOW_MV);
    uint16_t bottom = MV_TO_ADC(HALL_V_HIGH_MV);
    uint32_t span = (uint32_t)(bottom - rest);
    if (adc <= rest || span == 0U) return 0;
    uint32_t depth = ((uint32_t)(adc - rest) * SWITCH_TOTAL_TRAVEL + span / 2U) / span;
    if (depth > SWITCH_TOTAL_TRAVEL) depth = SWITCH_TOTAL_TRAVEL;
    return (uint16_t)depth;
}

void key_engine_set_live(bool live)
{
    s_live = live;
    if (!live) {
        key_engine_force_release();
    }
}

bool key_engine_update(uint16_t adc, uint32_t now_ms)
{
    (void)now_ms;
    if (!s_live) {
        /* 非工作模式：这一笔霍尔采样只能把 J3 保持在松开，不能按下。 */
        key_engine_force_release();
        s_depth = adc_to_depth(adc);
        return false;
    }
    uint16_t thr = key_engine_gear_threshold_adc(s_gear);
    /* 静止端本身松开。红档阈值等于静止端时，停在静止电压不会按下。 */
    bool pressed = s_press_high
                       ? ((adc > s_rest_level) && (adc >= thr))
                       : ((adc < s_rest_level) && (adc <= thr));
    if (pressed != s_pressed) {
        s_pressed = pressed;
        key_out_write(pressed);
    }
    s_depth = adc_to_depth(adc);
    return s_pressed;
}

void key_engine_force_release(void)
{
    s_pressed = false;
    key_out_write(false);
}

uint16_t key_engine_depth(void)
{
    return s_depth;
}

bool key_engine_pressed(void)
{
    return s_pressed;
}
