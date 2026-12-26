/*
 * main.c - ADX-Magkey-V01 静音可调磁轴按键固件
 *
 * 功能概要：
 *   - 霍尔 ADC 采样与当前档的绝对电压阈值比较 -> KEY_OUT (PB2 -> Q1 -> J3.KEY1 高 = 按下)
 *   - S1 短按：档位 1..3（红绿蓝）循环，默认第 2 档绿。
 *     切档当下把档位写入 Flash。LED6 显示新档颜色 5 秒后熄灭。这 5 秒里按键保持松开（J3 低），PA3 拉低。
 *     按住 S1 5 秒仍是校准，和这次亮灯计时无关。
 *   - 每次上电，进入正常扫描之前先做一次校准（Flash 里已有记录也不跳过）。
 *     LED6 品红连续闪（亮 500 ms、灭 500 ms），磁轴按 3 次，黄灯闪三下，然后 LED6 熄灭，才进入正常模式。
 *     校准全程（含磁轴按着）J3 保持松开（低）。只有正常扫描才允许霍尔把 J3 拉高。
 *   - S1 按住 5 s：再次校准。同样品红连续闪，然后黄灯三闪，LED6 熄灭，同时恢复按键和灯带电源。
 *   - 上电按住 S1 3 s：恢复出厂设置，然后仍然做上电校准
 *   - DEBUG2 串口 115200：status / gears / gear n / cal / raw / led / reset / light(预留)
 *   - LED1~LED3 游戏灯链：不产生灯效。PA3 只开关 +5V_RGB
 */
#include "py32f0xx.h"
#include "config.h"
#include "board.h"
#include "systick.h"
#include "hall_adc.h"
#include "key_engine.h"
#include "led_indicator.h"
#include "button.h"
#include "storage.h"
#include "console.h"
#include "py32f002b_ll_bus.h"

typedef enum {
    APP_RUN = 0,
    APP_CAL,
} app_state_t;

static settings_t  s_settings;
static app_state_t s_state = APP_RUN;
static bool        s_save_pending;
static uint32_t    s_save_due_ms;
static bool        s_gear_unsaved;  /* 切档当下写入失败时，亮灯窗口结束再写一次 */
static bool        s_cal_hold;      /* 校准全程，含黄灯闪完之前 */
static bool        s_outputs_cut;

static const rgb_t k_white   = { 255, 255, 255 };
static const rgb_t k_green   = { 0, 255, 0 };
static const rgb_t k_magenta = { 255, 0, 255 }; /* 校准中连续闪，不是档位颜色 */
static const rgb_t k_yellow  = { 255, 255, 0 }; /* 校准完成，闪三下 */

static void apply_settings(void)
{
    if (s_settings.calibrated && s_settings.bottom_adc != s_settings.rest_adc) {
        key_cal_t cal = { s_settings.rest_adc, s_settings.bottom_adc };
        key_engine_set_cal(&cal);
    } else {
        key_engine_set_cal(0);
    }
    key_engine_set_gear(s_settings.gear);
}

static void rgb_power_init(void)
{
    LL_IOP_GRP1_EnableClock(LL_IOP_GRP1_PERIPH_GPIOA);
    /* 先拉高再切成输出，避免上电瞬间把灯带关掉。R10 另有下拉。 */
    LL_GPIO_SetOutputPin(RGB_EN_GPIO_PORT, RGB_EN_GPIO_PIN);
    LL_GPIO_SetPinMode(RGB_EN_GPIO_PORT, RGB_EN_GPIO_PIN, LL_GPIO_MODE_OUTPUT);
    LL_GPIO_SetPinOutputType(RGB_EN_GPIO_PORT, RGB_EN_GPIO_PIN, LL_GPIO_OUTPUT_PUSHPULL);
    LL_GPIO_SetPinSpeed(RGB_EN_GPIO_PORT, RGB_EN_GPIO_PIN, LL_GPIO_SPEED_FREQ_LOW);
    LL_GPIO_SetPinPull(RGB_EN_GPIO_PORT, RGB_EN_GPIO_PIN, LL_GPIO_PULL_NO);
}

static void rgb_power_set(bool on)
{
    if (on) LL_GPIO_SetOutputPin(RGB_EN_GPIO_PORT, RGB_EN_GPIO_PIN);
    else    LL_GPIO_ResetOutputPin(RGB_EN_GPIO_PORT, RGB_EN_GPIO_PIN);
}

/* 调节或校准期间：按键保持松开，灯带断电。 */
static void cut_outputs(void)
{
    s_outputs_cut = true;
    key_engine_set_live(false);
    rgb_power_set(false);
}

static void restore_outputs(void)
{
    s_outputs_cut = false;
    key_engine_set_live(true);
    rgb_power_set(true);
}

static void refresh_outputs(void)
{
    bool hold = s_cal_hold || s_save_pending || (s_state == APP_CAL);
    if (hold && !s_outputs_cut) cut_outputs();
    if (!hold && s_outputs_cut) restore_outputs();
}

static void schedule_save(uint32_t now_ms)
{
    s_save_pending = true;
    s_save_due_ms = now_ms + GEAR_SAVE_DELAY_MS;
}

static void save_gear_now(void)
{
    if (!storage_save(&s_settings)) {
        s_gear_unsaved = true;
        console_puts("flash save failed\n");
    } else {
        s_gear_unsaved = false;
    }
}

static void save_now(void)
{
    s_save_pending = false;
    /* 正常情况切档时已经写过。只有那一次失败才在这里补写。 */
    if (s_gear_unsaved) {
        save_gear_now();
    }
}

void app_request_gear(uint8_t gear)
{
    if (gear < 1U || gear > GEAR_COUNT) return;
    s_settings.gear = gear;
    key_engine_set_gear(gear);
    led_show_gear(gear);
    save_gear_now(); /* 短按和串口 gear 都走这里，当下写入，不等 5 秒 */
    schedule_save(millis());
    refresh_outputs(); /* 这 5 秒立刻松开，不等下一圈循环 */
}

static void cal_start(uint32_t now_ms)
{
    (void)now_ms;
    s_state = APP_CAL;
    s_cal_hold = true;
    key_engine_cal_begin();
    /* 底色先熄灭，品红连续闪才不会在停下时留一盏常亮 */
    led_stop_blink();
    led_off();
    led_blink(k_magenta, CAL_ACTIVE_BLINK_MS, 0);
    refresh_outputs(); /* 立刻松开按键并关掉 +5V_RGB，不等下一圈循环 */
    console_puts("cal: press the magnetic key 3 times\n");
}

void app_request_calibration(void)
{
    if (s_state == APP_RUN) {
        cal_start(millis());
    }
}

void app_request_factory_reset(void)
{
    storage_erase_all();
    storage_defaults(&s_settings);
    apply_settings();
    s_save_pending = false;
}

static void cal_finish(uint32_t now_ms)
{
    (void)now_ms;
    s_state = APP_RUN;
    uint16_t rest = key_engine_cal_rest();
    uint16_t pressed = key_engine_cal_pressed();
    if (pressed != rest) {
        s_settings.calibrated = 1;
        s_settings.rest_adc = rest;
        s_settings.bottom_adc = pressed;
        key_cal_t cal = { rest, pressed };
        key_engine_set_cal(&cal);
        s_save_pending = false;
        if (!storage_save(&s_settings)) {
            s_gear_unsaved = true;
            console_puts("flash save failed\n");
        } else {
            s_gear_unsaved = false;
        }
        console_puts("cal ok rest=");
        console_put_uint(rest);
        console_puts(" pressed=");
        console_put_uint(pressed);
        console_puts("\n");
    } else {
        console_puts("cal ignored (no span)\n");
    }
    /* 黄灯闪完恢复到熄灭，不回到档位颜色，也不留品红或黄 */
    led_off();
    led_blink(k_yellow, CAL_DONE_BLINK_MS, 3);
}

/* 上电按住 S1 达 BTN_BOOT_RESET_MS -> 恢复出厂 */
static void boot_factory_reset_check(void)
{
    /* 上电等待和恢复出厂都还不是正常扫描，按键保持松开。 */
    key_engine_force_release();
    if (!button_raw_down()) return;
    uint32_t t0 = millis();
    led_blink(k_white, 300, 0);
    while (button_raw_down()) {
        led_task(millis());
        if (elapsed_ms(t0) >= BTN_BOOT_RESET_MS) {
            led_stop_blink();
            app_request_factory_reset();
            led_blink(k_green, 250, 3);
            while (button_raw_down()) {
                led_task(millis());
            }
            return;
        }
    }
    led_stop_blink();
}

int main(void)
{
    LL_APB1_GRP2_EnableClock(LL_APB1_GRP2_PERIPH_SYSCFG);
    LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_PWR);

    systick_init();
    key_engine_init();      /* 先把 KEY_OUT 置为松开，并且先不扫描 */
    rgb_power_init();       /* 上电默认 +5V_RGB 开 */
    led_init();
    button_init();
    hall_adc_init();
    console_init();

    storage_load(&s_settings);
    apply_settings();
    boot_factory_reset_check();
    apply_settings();
    /* 每次上电都校准。不看 s_settings.calibrated，旧的 min/max 只保留到这次采完被覆盖。 */
    cal_start(millis());

    for (;;) {
        uint32_t now = millis();

        btn_event_t evt = button_poll(now);
        if (evt == BTN_EVT_SHORT && s_state == APP_RUN) {
            uint8_t g = key_engine_get_gear() + 1U;
            if (g > GEAR_COUNT) g = 1U;
            app_request_gear(g);
        } else if (evt == BTN_EVT_LONG && s_state == APP_RUN) {
            cal_start(now);
        }

        if (s_save_pending && (int32_t)(now - s_save_due_ms) >= 0) {
            save_now();
            /* 5 秒档位灯结束。校准中的品红或黄灯不要被这次收尾关掉。 */
            if (!s_cal_hold && s_state == APP_RUN && !led_is_blinking()) {
                led_off();
            }
        }

        led_task(now);
        /* 黄灯闪完才算校准结束。短按后的 5 秒（GEAR_SAVE_DELAY_MS）只是亮灯窗口。 */
        if (s_cal_hold && s_state == APP_RUN && !led_is_blinking()) {
            s_cal_hold = false;
            if (!s_save_pending) {
                led_off();
            }
        }
        /* 先按当前模式松开或恢复，再读霍尔。非工作模式的这一笔采样不能把 J3 拉高。 */
        refresh_outputs();

        uint16_t adc = hall_adc_read();
        if (s_state == APP_CAL && key_engine_cal_feed(adc)) {
            cal_finish(now);
            refresh_outputs();
        }
        key_engine_update(adc, now);
        console_task(now);
    }
}
