# 四键固件 V3.5：上下绿、左右红的默认灯色，上电固定生效

只改四键镜像。输入 `PADUEX4_V3.4.bin`，输出 `PADUEX4_V3.5.bin`，脚本 `build_paduex4_v3.5.py`。五键镜像不动。

## 固件里的颜色是什么格式

`AppUser.Color[36]`（u16，RAM `0x20001B16`）每个按键占 4 格，灯效函数 `0x08005018` 只读 `Color[key*4]`，
把它当成 3 位色码：bit0 = 红、bit1 = 绿、bit2 = 蓝（上位机 `LED_COLOR_R/G/B = 1/2/4`，白 = 7）。
置位的通道写入 `AppRGB.Brightness`，其它通道写 0，再按 WS2812 的 G、R、B 顺序填进每键 25 颗灯的发送缓冲。
所以不是 RGB 三字节，没有「G255」可填：色码 2 就是纯绿（0，亮度，0），色码 1 就是纯红（亮度，0，0），亮度由固件统一控制。

`Color[key*4+1]` 存键盘改键（见 [`paduex5-keymap.md`](./paduex5-keymap.md)），`+2`、`+3` 没人用。

## 四键板的键号与方向

以 README / `paduex4-no-fifth-key.md` / 上位机四键 Key Map 为准（真机实测）：K1 = ↑、K2 = ←、K3 = →、K4 = ↓。K5 没有插。

| 键 | 方向 | V3.4 默认色码 | V3.5 默认色码 | 颜色 |
|---|---|---|---|---|
| K1（传感器 0～3） | ↑ | 5（红+蓝，紫） | **2** | 绿 |
| K2（传感器 4～7） | ← | 5（红+蓝，紫） | **1** | 红 |
| K3（传感器 8～11） | → | 3（红+绿，黄） | **1** | 红 |
| K4（传感器 12～15） | ↓ | 4（蓝） | **2** | 绿 |
| K5（传感器 16～19） | 无 | 4 | 4，不动 | — |

## 补丁

| 地址 | 原来（V3.4） | 现在 | 说明 |
|---|---|---|---|
| `0x0800CEDC` 起 32 字节 | `5,5,5,5, 5,5,5,5, 3,3,3,3, 4,4,4,4` | `2,2,2,2, 1,1,1,1, 1,1,1,1, 2,2,2,2` | 颜色页空白或校验失败时的默认表（36 × u16），只被 `0x08006508` 引用。后 40 字节不动 |
| `0x080064B0..0x080064C6`（22 字节） | 上电打印 `Sensi RAW`、`Color RAW` 两张表的两次调用 | 循环：`k = 0,4,…,32`，`Color[k] = 默认表[k]` | 位于上电配置加载 `0x08006470` 内、三页加载完之后。只写每键的第 0 格，改键所在的第 1 格原样保留 |
| `0x0800616A` | `movs r1,#4` | `movs r1,#5` | GET_MODE 上报 V3.5。HVer 仍是 `0x14` |

循环（字面量沿用函数原有的池：`0x0800650C` = Color、`0x08006508` = 默认表）：

```
080064b0  movs r4,#0
080064b2  b    80064c2
080064b4  ldr  r0,[pc,#0x54]      ; 0x20001B16 Color
080064b6  ldr  r1,[pc,#0x50]      ; 0x0800CEDC 默认表
080064b8  ldrh.w r2,[r1,r4,lsl #1]
080064bc  strh.w r2,[r0,r4,lsl #1]
080064c0  adds r4,#4
080064c2  cmp  r4,#0x24
080064c4  blt  80064b4
```

相对 V3.4 共 39 字节差异（32 + 22 中与原字节不同的 + 1）。`DTick RAW` 打印、两个标志位清零、V3.4 的 DTick 清零循环、`pop {r4,pc}` 都原样。
扫描、阈值、灯效驱动、改键、USB 命令、Flash 驱动、三张 Flash 页都不在差异里。`0x14C` 仍是 `0x080084A5`，体积 37072。

## 为什么要上电覆盖，而不是只改默认表

上位机「按键映射」页保存时会连同整张颜色表一起写进 `0x08010800`，所以只要用过改键或调色，颜色页就不是空白，
上电走的是保存值而不是默认表。而上位机调色页只提供红 / 白 / 蓝三种颜色，「默认」按钮写的也是上位机自己的红红白蓝蓝表，
用户没有办法从上位机得到绿色。所以 V3.5 在上电加载之后把每键的灯色格覆盖成默认表：

- 不管颜色页里存了什么，上电后 K1/K4 绿、K2/K3 红，`GET_SENS(1)` 读回来也是这个值，上位机显示与灯一致；
- 改键槽位不碰，以前保存的键位照常生效；
- `SET_SENS(1)` 仍写 RAM 和 Flash，上位机调色后立刻生效，但下次上电又回到默认色。

## 构建与验证

```bash
python3 firmware/patches/build_paduex4_v3.5.py                            # PADUEX4_V3.4.bin -> PADUEX4_V3.5.bin
python3 firmware/tests/emu_led_color_paduex4.py                           # 25 项：差异范围、空白页上电、V3.4 保存页升级后覆盖、改键保留、调色即时生效、真实灯效函数输出
python3 firmware/tests/emu_set_sens.py        firmware/PADUEX4_V3.5.bin   # 严格 Flash 模型：颜色页上电后第 0 格为默认、其它格为保存值
python3 firmware/tests/emu_keyscan_paduex4.py firmware/PADUEX4_V3.5.bin   # K5 仍不上报
python3 firmware/tests/emu_report_normal.py   firmware/PADUEX4_V3.5.bin
python3 firmware/tests/emu_keymap_e2e.py      firmware/PADUEX4_V3.5.bin
python3 firmware/tests/emu_get_mode.py        firmware/PADUEX4_V3.5.bin   # 47 mode A2 14 03 05
```

`emu_led_color_paduex4.py` 用 Unicorn 跑镜像里真实的 `0x08005018`（只把五个 WS2812 发送函数打桩），亮度设为 255 时
K1/K4 得到 (R,G,B) = (0,255,0)、K2/K3 得到 (255,0,0)，发送缓冲按 G,R,B 排列；同一段代码跑 V3.4 得到紫、紫、黄、蓝。

回滚：刷回 `PADUEX4_V3.4.bin`。
