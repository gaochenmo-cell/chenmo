/*
 * 宿主机回归：三档等分。未校准用 0.15 V～2.80 V。
 * 红 = 静止端，绿 = 中点，蓝 = 按下端。没有 0.20 V 内缩。
 * 停在静止端时三档都松开。非扫描时霍尔采样不能把输出按下。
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
    static const uint16_t k_mv[3] = { 150, 1475, 2800 };
    uint16_t rest = MV_TO_ADC(HALL_V_LOW_MV);
    uint16_t bottom = MV_TO_ADC(HALL_V_HIGH_MV);
    uint16_t k_adc[3];
    for (uint8_t i = 0; i < 3U; i++) {
        k_adc[i] = (uint16_t)(rest + ((uint32_t)(bottom - rest) * i) / 2U);
    }

    key_engine_init();
    /* 上电还没进入正常扫描：霍尔按到底也不能把 PB2 拉高（J3 保持高）。 */
    assert(g_key_out == 0);
    assert(!key_engine_update(bottom, now++));
    assert(g_key_out == 0);
    assert(!key_engine_pressed());
    assert(!key_engine_update(0, now++));
    assert(g_key_out == 0);

    assert(GEAR_COUNT == 3);
    assert(GEAR_DEFAULT == 2);
    assert(key_engine_get_gear() == 2);
    assert(rest == 186);
    assert(bottom == 3474);
    assert(k_adc[0] == rest);
    assert(k_adc[1] == 1830);
    assert(k_adc[2] == bottom);

    key_engine_set_live(true);
    for (uint8_t g = 1; g <= GEAR_COUNT; g++) {
        assert(key_engine_gear_voltage_mv(g) == k_mv[g - 1]);
        assert(key_engine_gear_threshold_adc(g) == k_adc[g - 1]);
    }

    /* 停在 0.15 V：三档都松开。红档要离开这一格才按下。 */
    for (uint8_t g = 1; g <= GEAR_COUNT; g++) {
        key_engine_set_gear(g);
        assert(!key_engine_update(rest, now++));
        assert(g_key_out == 0);
        assert(!key_engine_pressed());
    }
    key_engine_set_gear(1);
    assert(key_engine_update((uint16_t)(rest + 1U), now++));
    assert(g_key_out == 1);
    key_engine_set_gear(2);
    assert(!key_engine_update((uint16_t)(rest + 1U), now++));
    assert(g_key_out == 0);
    key_engine_set_gear(3);
    assert(!key_engine_update((uint16_t)(k_adc[2] - 1U), now++));
    assert(g_key_out == 0);
    assert(key_engine_update(k_adc[2], now++));
    assert(g_key_out == 1);

    /* 低一计数松开，到达阈值按下。按下时 PB2 为高（J3 低）。 */
    for (uint8_t g = 1; g <= GEAR_COUNT; g++) {
        key_engine_set_gear(g);
        uint16_t trip = k_adc[g - 1];
        if (trip == rest) trip = (uint16_t)(rest + 1U);
        assert(!key_engine_update((uint16_t)(trip - 1U), now++));
        assert(g_key_out == 0);
        assert(key_engine_update(trip, now++));
        assert(key_engine_pressed());
        assert(g_key_out == 1);
        assert(!key_engine_update(rest, now++));
        assert(g_key_out == 0);
    }

    assert(!key_engine_is_calibrated());

    /* 三击：静止 200，按到底 3000。电压升高。第三次松开才确认。 */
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
    assert(key_engine_cal_rest() == 200);
    assert(key_engine_cal_pressed() == 3000);

    key_cal_t span = { key_engine_cal_rest(), key_engine_cal_pressed() };
    key_engine_set_cal(&span);
    assert(key_engine_is_calibrated());
    assert(key_engine_gear_threshold_adc(1) == 200U);
    assert(key_engine_gear_threshold_adc(2) == 1600U);
    assert(key_engine_gear_threshold_adc(3) == 3000U);
    for (uint8_t g = 1; g <= GEAR_COUNT; g++) {
        key_engine_set_gear(g);
        assert(!key_engine_update(200, now++));
        assert(g_key_out == 0);
    }
    key_engine_set_gear(1);
    assert(key_engine_update(201, now++));
    assert(g_key_out == 1);
    key_engine_set_gear(3);
    assert(!key_engine_update(2999, now++));
    assert(g_key_out == 0);
    assert(key_engine_update(3000, now++));
    assert(g_key_out == 1);

    /* 按下电压降低：静止在高端。蓝档必须在按下的低端，停在静止不能按下。 */
    key_engine_cal_begin();
    assert(!key_engine_cal_feed(2800));
    assert(!key_engine_cal_feed(400));
    assert(!key_engine_cal_feed(2800));
    assert(!key_engine_cal_feed(500));
    assert(!key_engine_cal_feed(2780));
    assert(!key_engine_cal_feed(800));
    assert(key_engine_cal_feed(2800));
    assert(key_engine_cal_rest() == 2800);
    assert(key_engine_cal_pressed() == 400);
    key_cal_t inverted = { 2800, 400 };
    key_engine_set_cal(&inverted);
    assert(key_engine_gear_threshold_adc(1) == 2800U);
    assert(key_engine_gear_threshold_adc(2) == 1600U);
    assert(key_engine_gear_threshold_adc(3) == 400U);
    for (uint8_t g = 1; g <= GEAR_COUNT; g++) {
        key_engine_set_gear(g);
        assert(!key_engine_update(2800, now++));
        assert(g_key_out == 0);
    }
    key_engine_set_gear(1);
    assert(key_engine_update(2799, now++));
    assert(g_key_out == 1);
    key_engine_set_gear(3);
    assert(!key_engine_update(401, now++));
    assert(g_key_out == 0);
    assert(key_engine_update(400, now++));
    assert(g_key_out == 1);

    /* 短跨度也不内缩：红档就是静止端，蓝档就是按下端 */
    key_cal_t short_span = { 1000, 1200 };
    key_engine_set_cal(&short_span);
    assert(key_engine_gear_threshold_adc(1) == 1000U);
    assert(key_engine_gear_threshold_adc(2) == 1100U);
    assert(key_engine_gear_threshold_adc(3) == 1200U);
    key_engine_set_gear(1);
    assert(!key_engine_update(1000, now++));
    assert(g_key_out == 0);
    assert(key_engine_update(1001, now++));
    assert(g_key_out == 1);

    /* 清除校准后回到 0.15 V～2.80 V 等分，静止端仍然松开 */
    key_engine_set_cal(0);
    assert(!key_engine_is_calibrated());
    assert(key_engine_gear_threshold_adc(1) == k_adc[0]);
    assert(key_engine_gear_threshold_adc(2) == k_adc[1]);
    assert(key_engine_gear_threshold_adc(3) == k_adc[2]);
    key_engine_set_gear(1);
    assert(!key_engine_update(rest, now++));
    assert(g_key_out == 0);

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

    /* 调节/校准期间忽略霍尔：磁轴按着也保持松开（PB2 低 = J3 高） */
    key_engine_set_cal(0);
    key_engine_set_gear(1);
    key_engine_set_live(true);
    assert(key_engine_update(bottom, now++));
    assert(g_key_out == 1);
    key_engine_set_live(false);
    assert(!key_engine_update(bottom, now++));
    assert(g_key_out == 0);
    assert(!key_engine_pressed());
    assert(!key_engine_update(bottom, now++));
    assert(g_key_out == 0);
    key_engine_set_live(true);
    assert(key_engine_update(bottom, now++));
    assert(g_key_out == 1);

    puts("key_engine host test OK");
    return 0;
}
