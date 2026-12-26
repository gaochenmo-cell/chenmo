/*
 * config.h - 可在编译期调整的参数（档位表、触发算法、输出极性、串口等）
 *
 * 所有行程相关的量都以 0.01 mm 为单位（例如 340 = 3.40 mm）。
 * 所有 ADC 相关的量都是 12 位右对齐原始值（0..4095，参考电压 = VCC = 3.3 V）。
 */
#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>

#define FW_VERSION_STR          "MAGKEY-V01 FW 1.0.0"

/* ------------------------------------------------------------------ */
/* 轴体参数（来自《智风V1磁轴 样品承认书》DS-01GM-40，2026-08-22）          */
/* ------------------------------------------------------------------ */
/* 总行程 3.5 +0/-0.4 mm，荷重测试实测平均 3.37 mm；按 3.40 mm 建模。
 * 0.15 V 对应 0 mm，2.80 V 对应 3.40 mm（见下面的可用区间）。 */
#define SWITCH_TOTAL_TRAVEL     340U
/* 霍尔可用区间：浅端 0.15 V，深端 2.80 V（参考电压 3.3 V）。
 * HALL_PRESSED_HIGH = 1：按下电压升高（默认）；0：按下电压降低。
 * 该宏只决定未校准时的默认方向。做过校准后，蓝档放在按到底的那一端。 */
#define HALL_PRESSED_HIGH       1
#define HALL_V_LOW_MV           150U
#define HALL_V_HIGH_MV          2800U
#define ADC_VREF_MV             3300U
#define ADC_FULL_SCALE          4095U
#define MV_TO_ADC(mv)           ((uint16_t)(((uint32_t)(mv) * ADC_FULL_SCALE) / ADC_VREF_MV))

/* 未校准时的默认静止/触底 ADC（0.15 V -> 186，2.80 V -> 3474） */
#if HALL_PRESSED_HIGH
#define CAL_DEFAULT_REST_ADC    MV_TO_ADC(HALL_V_LOW_MV)
#define CAL_DEFAULT_BOTTOM_ADC  MV_TO_ADC(HALL_V_HIGH_MV)
#else
#define CAL_DEFAULT_REST_ADC    MV_TO_ADC(HALL_V_HIGH_MV)
#define CAL_DEFAULT_BOTTOM_ADC  MV_TO_ADC(HALL_V_LOW_MV)
#endif
/* 校准结果必须满足 bottom - rest >= 此值（约 1.0 V），否则视为失败 */
#define CAL_MIN_SPAN_ADC        MV_TO_ADC(1000U)

/* ------------------------------------------------------------------ */
/* 三档灵敏度。档位 1 最灵敏，档位 3 最迟钝。                              */
/* 颜色：红 绿 蓝。短按按此循环。出厂默认第 2 档（绿）。                    */
/* 黄和品红只用于校准，不作为档位颜色。没有紫档和白档。                      */
/* 校准后把采到的最低到最高分成五等分（i = 0..4，两端算进去），只用中间三步。 */
/* 按下电压升高时：红 = i=1（次低），绿 = i=2，蓝 = i=3（次高）。              */
/* i=0 和 i=4 不是档，短按也选不到。按下电压降低时，红仍靠静止、蓝仍靠按下端。 */
/* 还没有校准采样时不套这套内三档，仍是 0.15 V、中点、2.80 V。                 */
/* 比较时静止端本身不算按下，所以停在静止电压时三档都松开。                    */
/* ------------------------------------------------------------------ */
#define GEAR_COUNT              3U
#define GEAR_DEFAULT            2U      /* 出厂默认：第 2 档（绿） */

/* 未校准名义电压（mV）：150 / 1475 / 2800。 */
#define GEAR_MV(i)              (HALL_V_LOW_MV + ((HALL_V_HIGH_MV - HALL_V_LOW_MV) * (i)) / (GEAR_COUNT - 1U))
#define GEAR_VOLTAGE_MV         { GEAR_MV(0), GEAR_MV(1), GEAR_MV(2) }

/* ADC 过采样次数（每次按键扫描对 ADC 连续采样 N 次取平均） */
#define ADC_OVERSAMPLE          8U
/* 一阶 IIR 低通：y += (x - y) / 2^IIR_SHIFT；0 表示不滤波 */
#define ADC_IIR_SHIFT           1U

/* ------------------------------------------------------------------ */
/* 按键输出（J3.KEY1）                                                  */
/* ------------------------------------------------------------------ */
/* PB2 → R7 510R → Q1 2N7002K 栅极（R6 100K 下拉），漏极 = J3.KEY1，R5 10K 上拉到 3.3 V。
 * 1：按下时 PB2 高，Q1 导通，J3.KEY1 被拉低；松开时 PB2 低，Q1 关断，J3.KEY1 被 R5 拉高。
 * 0：相反。出厂镜像使用 0：按下时 PB2 低、Q1 关断，J3.KEY1 被 R5 拉高；
 * 松开时 PB2 高、Q1 导通，J3.KEY1 被拉低。上电、校准和档位灯窗口都保持松开（J3 低）。 */
#define KEY_OUT_ACTIVE_HIGH     0

/* ------------------------------------------------------------------ */
/* S1 按钮交互                                                          */
/* ------------------------------------------------------------------ */
#define BTN_DEBOUNCE_MS         20U
#define BTN_LONG_PRESS_MS       5000U   /* 按住 S1 5 s 进入校准 */
#define BTN_BOOT_RESET_MS       3000U   /* 上电时按住 3 s 恢复出厂设置 */
/* 短按切档后，LED6 显示新档颜色、按键保持松开、灯带断电的时间。
 * 档位在切档当下写入 Flash，不等这 5 秒。连续短按会重新计这 5 秒。
 * 这不是按住 S1：按住 5 s（BTN_LONG_PRESS_MS）进入校准。 */
#define GEAR_SAVE_DELAY_MS      5000U

/* 校准：磁轴按下 3 次。第一笔采样当作静止。离开静止约 0.10 V（升或降）算按下，
 * 回到静止附近算松开。第三次松开即确认。离静止最远的点是按到底的一端。 */
#define CAL_PRESS_COUNT         3U
#define CAL_PRESS_DELTA_MV      100U
/* 校准进行中：LED6 品红连续闪，亮 500 ms、灭 500 ms，直到三次按压结束。
 * 不是档位红绿蓝，也不是完成时的黄灯。上电校准和按住 5 秒校准都用这个。 */
#define CAL_ACTIVE_BLINK_MS     1000U
/* 完成后黄灯闪三下的整周期（亮 200 ms、灭 200 ms） */
#define CAL_DONE_BLINK_MS       400U

/* ------------------------------------------------------------------ */
/* 档位指示灯 LED6                                                      */
/* ------------------------------------------------------------------ */
#define LED_PWM_STEPS           64U     /* 软件 PWM 分辨率 */
#define LED_PWM_TICK_HZ         16000U  /* TIM14 中断频率 -> 刷新率 = 16000/64 = 250 Hz */
/* 总亮度 0..255（LED6 由 1K/510R/330R 限流，电流已经很小，一般保持 255） */
#define LED_BRIGHTNESS          255U

/* ------------------------------------------------------------------ */
/* 调试 / 配置串口（DEBUG2：PB4 TX，PB5 RX）                             */
/* ------------------------------------------------------------------ */
#define CFG_UART_CONSOLE        1
#define UART_BAUDRATE           115200U

/* ------------------------------------------------------------------ */
/* 参数存储（片内 Flash，页大小 128 B）                                  */
/* ------------------------------------------------------------------ */
/* 链接脚本把 Flash 末尾 1 KB（8 页）留给参数区：0x08005C00 .. 0x08005FFF */
#define STORAGE_BASE_ADDR       0x08005C00UL
#define STORAGE_PAGE_SIZE       128UL
#define STORAGE_PAGE_COUNT      8UL

#endif /* CONFIG_H */
