/*
 * key_engine.h - 霍尔 ADC 采样与当前档阈值比较，驱动 KEY_OUT
 *
 * 未校准：红 0.15 V、绿中点、蓝 2.80 V。
 * 校准后：最低到最高五等分，红/绿/蓝是第 1/2/3 步，两端不是档。
 * 按下电压升高时，要离开静止并且 ADC >= 阈值才按下。
 * 按下电压降低时，要离开静止并且 ADC <= 阈值才按下。蓝档靠按下的那一端。
 * 没有行程重映射，也没有快速触发。
 */
#ifndef KEY_ENGINE_H
#define KEY_ENGINE_H

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint16_t rest_adc;      /* 静止 ADC。未校准时为名义 0.15 V */
    uint16_t bottom_adc;    /* 按到底的 ADC。可以低于 rest（按下电压下降） */
} key_cal_t;

void key_engine_init(void);

/* rest 与 bottom 不同才启用校准。bottom 是按到底的一端，不一定更大。 */
void key_engine_set_cal(const key_cal_t *cal);
const key_cal_t *key_engine_get_cal(void);
bool key_engine_is_calibrated(void);
uint16_t key_engine_effective_rest(void);

/* 三击采样。cal_feed 在第三次按压松开时返回 true。 */
void key_engine_cal_begin(void);
bool key_engine_cal_feed(uint16_t adc);
uint16_t key_engine_cal_min(void);
uint16_t key_engine_cal_max(void);
uint16_t key_engine_cal_rest(void);
uint16_t key_engine_cal_pressed(void);
uint8_t key_engine_cal_presses(void);

void    key_engine_set_gear(uint8_t gear);
uint8_t key_engine_get_gear(void);

/* 档位的绝对触发电压（mV）和对应的 12 位 ADC 计数（3.3 V） */
uint16_t key_engine_gear_voltage_mv(uint8_t gear);
uint16_t key_engine_gear_travel(uint8_t gear);
uint16_t key_engine_gear_threshold_adc(uint8_t gear);

/* false：忽略霍尔，每次采样都把输出保持在松开（J3 高）。true：正常扫描才比较。
 * 上电默认 false。校准和短按后的 5 秒都不许霍尔把 J3 拉低。 */
void key_engine_set_live(bool live);

/* 用这一次的 ADC 采样和当前档阈值决定按下/松开 */
bool key_engine_update(uint16_t adc, uint32_t now_ms);

void key_engine_force_release(void);

/* 仅供串口显示，不参与判定 */
uint16_t key_engine_depth(void);
bool     key_engine_pressed(void);

#endif /* KEY_ENGINE_H */
