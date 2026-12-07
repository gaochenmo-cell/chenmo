/*
 * 宿主机回归：五档等分。未校准用 0.15 V～2.80 V 的两端，校准后用实测 min/max。
 * 没有 0.20 V 内缩。红档就是低端，白档就是高端。
 */
#include <assert.h>
#include <stdio.h>
#include "key_engine.h"
#include "button.h"
#include "config.h"

int g_key_out;
int g_sw1_down;

int main(void)
{
    uint32_t now = 0;
    static const uint16_t k_mv[5] = { 150, 812, 1475, 2137, 2800 };
    uint16_t rest = MV_TO_ADC(HALL_V_LOW_MV);
    uint16_t bottom = MV_TO_ADC(HALL_V_HIGH_MV);
    uint16_t k_adc[5];
    for (uint8_t i = 0; i < 5U; i++) {
        k_adc[i] = (uint16_t)(rest + ((uint32_t)(bottom - rest) * i) / 4U);
    }

    key_engine_init();
    /* KEY_OUT_ACTIVE_HIGH=1：松开时 PB2 为低（Q1 关，J3 被 R5 拉高） */
    assert(g_key_out == 0);
    assert(GEAR_COUNT == 5);
    assert(GEAR_DEFAULT == 3);
    assert(key_engine_get_gear() == 3);
    assert(rest == 186);
    assert(bottom == 3474);
    assert(k_adc[0] == rest);
    assert(k_adc[4] == bottom);

    for (uint8_t g = 1; g <= GEAR_COUNT; g++) {
        assert(key_engine_gear_voltage_mv(g) == k_mv[g - 1]);
        assert(key_engine_gear_threshold_adc(g) == k_adc[g - 1]);
    }

    /* 低于 0.15 V：五档都松开。正好 0.15 V：只有红档按下。 */
    for (uint8_t g = 1; g <= GEAR_COUNT; g++) {
        key_engine_set_gear(g);
        assert(!key_engine_update(0, now++));
        assert(!key_engine_update((uint16_t)(rest - 1U), now++));
        assert(g_key_out == 0);
        if (g == 1U) {
            assert(key_engine_update(rest, now++));
            assert(g_key_out == 1);
        } else {
            assert(!key_engine_update(rest, now++));
            assert(g_key_out == 0);
        }
    }

    /* 低一计数松开，到达阈值按下。按下时 PB2 为高（J3 低）。 */
    for (uint8_t g = 1; g <= GEAR_COUNT; g++) {
        key_engine_set_gear(g);
        assert(!key_engine_update((uint16_t)(k_adc[g - 1] - 1U), now++));
        assert(g_key_out == 0);
        assert(key_engine_update(k_adc[g - 1], now++));
        assert(key_engine_pressed());
        assert(g_key_out == 1);
        if (k_adc[g - 1] > 0U) {
            assert(!key_engine_update((uint16_t)(k_adc[g - 1] - 1U), now++));
            assert(g_key_out == 0);
        }
    }

    /* 未写入校准前，阈值保持出厂表 */
    assert(!key_engine_is_calibrated());

    /* 三击：最低 180，最高 3000。第三次松开才确认。 */
    key_engine_cal_begin();
    assert(!key_engine_cal_feed(200));
    assert(!key_engine_cal_feed(2000));
    assert(!key_engine_cal_feed(200));
    assert(key_engine_cal_presses() == 1);
    assert(!key_engine_cal_feed(180));
    assert(!key_engine_cal_feed(3000));
    assert(!key_engine_cal_feed(180));
    assert(key_engine_cal_presses() == 2);
    assert(!key_engine_cal_feed(2500));
    assert(key_engine_cal_feed(190));
    assert(key_engine_cal_presses() == 3);
    assert(key_engine_cal_min() == 180);
    assert(key_engine_cal_max() == 3000);

    key_cal_t span = { key_engine_cal_min(), key_engine_cal_max() };
    key_engine_set_cal(&span);
    assert(key_engine_is_calibrated());
    assert(key_engine_gear_threshold_adc(1) == 180U);
    assert(key_engine_gear_threshold_adc(5) == 3000U);
    assert(key_engine_gear_threshold_adc(2) == (uint16_t)(180U + (3000U - 180U) / 4U));
    assert(key_engine_gear_threshold_adc(3) == (uint16_t)(180U + (3000U - 180U) / 2U));
    assert(key_engine_gear_threshold_adc(4) == (uint16_t)(180U + ((3000U - 180U) * 3U) / 4U));
    for (uint8_t g = 1; g <= GEAR_COUNT; g++) {
        key_engine_set_gear(g);
        if (g == 1U) {
            assert(key_engine_update(180, now++));
            assert(g_key_out == 1);
        } else {
            assert(!key_engine_update(180, now++));
            assert(g_key_out == 0);
        }
        assert(key_engine_update(key_engine_gear_threshold_adc(g), now++));
        assert(g_key_out == 1);
        key_engine_force_release();
    }

    /* 短跨度也不内缩：红档就是最低，白档就是最高 */
    key_cal_t short_span = { 1000, 1200 };
    key_engine_set_cal(&short_span);
    assert(key_engine_gear_threshold_adc(1) == 1000U);
    assert(key_engine_gear_threshold_adc(5) == 1200U);
    key_engine_set_gear(1);
    assert(key_engine_update(1000, now++));

    /* 清除校准后回到 0.15 V～2.80 V 等分 */
    key_engine_set_cal(0);
    assert(!key_engine_is_calibrated());
    assert(key_engine_gear_threshold_adc(2) == k_adc[1]);
    assert(key_engine_gear_threshold_adc(3) == k_adc[2]);

    /* S1 按住 5 s 才是长按；4.999 s 不是，松开仍是短按 */
    g_sw1_down = 0;
    button_init();
    button_poll(0);
    g_sw1_down = 1;
    button_poll(1000);
    assert(button_poll(1000 + BTN_DEBOUNCE_MS) == BTN_EVT_NONE);
    uint32_t held = 1000U + BTN_DEBOUNCE_MS;
    assert(BTN_LONG_PRESS_MS == 5000U);
    assert(GEAR_SAVE_DELAY_MS == 5000U);
    assert(button_poll(held + 4999U) == BTN_EVT_NONE);
    assert(button_poll(held + 5000U) == BTN_EVT_LONG);
    g_sw1_down = 0;
    button_poll(held + 5000U);
    assert(button_poll(held + 5000U + BTN_DEBOUNCE_MS) == BTN_EVT_NONE);

    g_sw1_down = 1;
    button_poll(20000);
    button_poll(20000 + BTN_DEBOUNCE_MS);
    g_sw1_down = 0;
    button_poll(20100);
    assert(button_poll(20100 + BTN_DEBOUNCE_MS) == BTN_EVT_SHORT);

    /* 调节/校准期间忽略霍尔：输出保持松开（PB2 低 = J3 高） */
    key_engine_set_gear(1);
    assert(key_engine_update(k_adc[0], now++));
    assert(g_key_out == 1);
    key_engine_set_live(false);
    assert(!key_engine_update(4000, now++));
    assert(g_key_out == 0);
    assert(!key_engine_pressed());
    key_engine_set_live(true);
    assert(key_engine_update(k_adc[0], now++));
    assert(g_key_out == 1);

    puts("key_engine host test OK");
    return 0;
}
