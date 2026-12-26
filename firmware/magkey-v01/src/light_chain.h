/*
 * light_chain.h - 游戏灯效链路（LED1~LED3 WS2813B）的预留接口 —— 仅占位，不含任何逻辑
 *
 * 硬件事实（ADX-Magkey-V02.sch）：
 *   J1.DIN -> LED1 -> LED2 -> LED3 -> J2.DOUT（J1.BIN -> LED1.BI，LED3.DO 同时到 J2.BOUT）
 *   灯珠电源是 +5V_RGB。Q3 在 RGB_LED_EN 为高时把 +5V_L 接到 +5V_RGB，为低时切断。
 *   数据线仍不进 MCU。固件只开关电源，不产生灯效。
 *
 * 这里保留的函数 / 串口命令只是为了将来硬件改版（例如 MCU 引脚接入 DIN）时有统一的挂接点。
 */
#ifndef LIGHT_CHAIN_H
#define LIGHT_CHAIN_H

#include <stdint.h>
#include <stdbool.h>

/* 本板灯链拓扑常量，供文档 / 上位机查询 */
#define LIGHT_CHAIN_LED_COUNT       3U      /* LED1..LED3 */
#define LIGHT_CHAIN_LED_TYPE        "WS2813B"
#define LIGHT_CHAIN_MCU_CONNECTED   0       /* 0 = MCU 未接入灯链（当前硬件） */

/* 预留：灯效命令 ID（串口协议中 "light" 命令转发到这里） */
typedef enum {
    LIGHT_CMD_RESERVED = 0,
} light_cmd_t;

/* 预留钩子：当前恒返回 false（未实现 / 硬件不支持），不做任何事情。 */
bool light_chain_hook(light_cmd_t cmd, const uint8_t *payload, uint8_t len);

#endif /* LIGHT_CHAIN_H */
