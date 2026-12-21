#!/usr/bin/env python3
"""
PADUEX4 V3.5: up / down pads green, left / right pads red, applied at power-up.

Against PADUEX4_V3.4.bin:

  * the only differing bytes are the colour default table, the 22-byte loop that
    replaced the two boot debug prints, and the FVer minor
  * blank config area: boot Color[k*4] = 2,1,1,2 for K1..K4 (K1 up, K2 left,
    K3 right, K4 down); GET_SENS type 1 returns the same
  * a colour page saved by V3.4 (host colours + key map in slot key*4+1) is
    loaded, then slot 0 of every key is replaced by the default while the key
    map survives; Report_Normal still sends the remapped usages
  * SET_SENS type 1 still writes RAM and flash and takes effect at once; the
    next power-up puts the defaults back into slot 0
  * the real LED driver (0x08005018) turns code 2 into (0, Brightness, 0) and
    code 1 into (Brightness, 0, 0); on the wire (GRB) K1 / K4 are green and
    K2 / K3 red, where V3.4 gives purple / purple / yellow / blue

  python3 firmware/tests/emu_led_color_paduex4.py
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP

sys.path.insert(0, str(Path(__file__).resolve().parent))
from emu_report_normal import SENDPACKET_BL_SITE  # noqa: E402
from emu_set_sens import COLOR, CONFIGMODE, PAGES, Board, host_get, host_set  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
BASE = 0x08004000
STOP = 0x0800FFF0
COLOR_TAB = 0x0800CEDC
LOOP_SITE, LOOP_END = 0x080064B0, 0x080064C6
FW_MINOR = 0x0800616A
HVER = 0x0800615E

FN_LED = 0x08005018
FN_REPORT_NORMAL = 0x08005D48
LED_SENDERS = (0x08007572, 0x0800758E, 0x080075AA, 0x080075C6, 0x080075E2)
APPRGB = 0x20001CC4
BRIGHTNESS = APPRGB + 0xD
COLOR3 = 0x2000239B              # u8[9][3] R,G,B per key, computed from Color[key*4]
RGB_BUFFER = 0x200020F8          # u8[5][25][3] wire bytes, G,R,B per LED
LEDS_PER_KEY = 25

R, G, B, W = 1, 2, 4, 7
BRI = 0xFF
DEFAULT_KEYS = (G, R, R, G, B)                       # K1 up, K2 left, K3 right, K4 down, K5 unused
DIRECTION = ("up", "left", "right", "down")


def led_frame(image: bytes, color_ram: bytes, keycode: int) -> tuple[list[tuple[int, int, int]], list[tuple[int, int, int]]]:
    """Run the real LED driver once for `keycode`; return (R,G,B) per key and the first wire pixel per key."""
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    uc.mem_map(0x08000000, 0x20000)
    uc.mem_map(0x20000000, 0x10000)
    uc.mem_write(BASE, image)
    uc.mem_write(COLOR, color_ram)
    uc.mem_write(BRIGHTNESS, bytes([BRI]))

    def hook(uc: Uc, addr: int, size: int, _):
        if addr in LED_SENDERS:
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    uc.hook_add(UC_HOOK_CODE, hook)
    uc.reg_write(UC_ARM_REG_R0, keycode)
    uc.reg_write(UC_ARM_REG_SP, 0x20006000)
    uc.reg_write(UC_ARM_REG_LR, STOP | 1)
    uc.emu_start(FN_LED | 1, STOP, count=200000)
    rgb = [tuple(uc.mem_read(COLOR3 + 3 * k, 3)) for k in range(5)]
    wire = [tuple(uc.mem_read(RGB_BUFFER + 3 * LEDS_PER_KEY * k, 3)) for k in range(5)]
    return rgb, wire


def report_usage(image: bytes, color_ram: bytes, keycode: int) -> bytes:
    """Run the real Report_Normal (keyboard, 1P) and return the report it hands to SendPacket."""
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    uc.mem_map(0x08000000, 0x20000)
    uc.mem_map(0x20000000, 0x10000)
    uc.mem_write(BASE, image)
    uc.mem_write(CONFIGMODE, bytes([0x00]))
    uc.mem_write(COLOR, color_ram)
    captured: dict[str, bytes] = {}

    def hook(uc: Uc, addr: int, size: int, _):
        if addr == SENDPACKET_BL_SITE:
            buf = uc.reg_read(UC_ARM_REG_R0)
            captured["report"] = bytes(uc.mem_read(buf, 8))
            uc.reg_write(UC_ARM_REG_PC, STOP | 1)
            uc.emu_stop()

    uc.hook_add(UC_HOOK_CODE, hook)
    uc.reg_write(UC_ARM_REG_R0, keycode)
    uc.reg_write(UC_ARM_REG_SP, 0x20006000)
    uc.reg_write(UC_ARM_REG_LR, STOP | 1)
    uc.emu_start(FN_REPORT_NORMAL | 1, STOP, count=5000)
    return captured["report"]


def expect_rgb(code: int) -> tuple[int, int, int]:
    return (BRI if code & R else 0, BRI if code & G else 0, BRI if code & B else 0)


def main() -> int:
    fails = 0

    def check(name: str, ok: bool, detail: str = "") -> None:
        nonlocal fails
        fails += 0 if ok else 1
        print(f"[{'PASS' if ok else 'FAIL'}] {name}" + (f": {detail}" if detail else ""))

    old = (ROOT / "firmware" / "PADUEX4_V3.4.bin").read_bytes()
    new = (ROOT / "firmware" / "PADUEX4_V3.5.bin").read_bytes()
    default_ram = [c for c in DEFAULT_KEYS for _ in range(4)]

    check("size and USB vector", len(new) == 37072 and struct.unpack_from("<I", new, 0x14C)[0] == 0x080084A5)
    check("HVer 0x14 unchanged, FVer 3.5", new[HVER - BASE] == 0x14 and new[FW_MINOR - BASE] == 5
          and new[0x08006164 - BASE] == 3)
    diffs = [BASE + i for i, (a, b) in enumerate(zip(old, new)) if a != b]
    allowed = set(range(LOOP_SITE, LOOP_END)) | set(range(COLOR_TAB, COLOR_TAB + 72)) | {FW_MINOR}
    check("diff only at the colour table, the boot loop and FVer", set(diffs) <= allowed,
          " ".join(hex(d) for d in diffs if d not in allowed) or f"{len(diffs)} bytes")
    tab = struct.unpack_from("<36H", new, COLOR_TAB - BASE)
    check("default table K1..K4 = G R R G, K5.. unchanged",
          tab[:20] == tuple(default_ram) and tab[20:] == struct.unpack_from("<36H", old, COLOR_TAB - BASE)[20:], str(tab[:20]))
    check("fifth-key scan bound still 0x10", new[0x08006BE2 - BASE:0x08006BE4 - BASE] == bytes.fromhex("102c"))

    # 1) blank config area
    fresh = Board(new)
    fresh.power_up()
    check("blank boot: Color RAM = default table", fresh.ram(1)[:20] == default_ram, str(fresh.ram(1)[:20]))
    check("blank boot: GET_SENS(Color) = default table", host_get(fresh, 1) == default_ram)
    check("blank boot: no flash access", not fresh.flash_ops and not fresh.errors, "; ".join(fresh.flash_ops + fresh.errors))

    # 2) a page saved by V3.4: host colours R R W B B with the key map Q E S Z C in slot 1
    usages = [0x14, 0x08, 0x16, 0x1D, 0x06]
    saved = []
    for k, code in enumerate((R, R, W, B, B)):
        saved += [code, 0x4B00 | usages[k], code, code]
    donor = Board(old)
    donor.power_up()
    host_set(donor, 1, saved)
    donor.power_up()
    check("V3.4 control: saved colours survive power-up", donor.ram(1)[:20] == saved, str(donor.ram(1)[:4]))
    page = bytes(donor.uc.mem_read(PAGES[1], 0x800))

    upgraded = Board(new)
    upgraded.uc.mem_write(PAGES[1], page)
    upgraded.power_up()
    want = [default_ram[i] if i % 4 == 0 else saved[i] for i in range(20)]
    check("V3.5 boot on that page: slot 0 = default, slots 1..3 = saved", upgraded.ram(1)[:20] == want,
          str(upgraded.ram(1)[:20]))
    check("V3.5 boot: GET_SENS(Color) shows the same", host_get(upgraded, 1) == want)
    check("V3.5 boot: flash page untouched", bytes(upgraded.uc.mem_read(PAGES[1], 0x800)) == page and not upgraded.flash_ops)
    ram = bytes(upgraded.uc.mem_read(COLOR, 72))
    for k in range(4):
        rpt = report_usage(new, ram, 1 << k)
        check(f"V3.5 boot: key map K{k + 1} still sends usage {usages[k]:#04x}", rpt[2] == usages[k], rpt.hex())

    # 3) a colour chosen on the host takes effect at once and until the next power-up
    painted = [W if i % 4 == 0 else want[i] for i in range(20)]
    rsp = host_set(upgraded, 1, painted)
    check("SET_SENS(Color) ACKs and updates RAM", rsp[:3] == bytes([0x57, 0x4F, 0x4B]) and upgraded.ram(1)[:20] == painted,
          str(upgraded.ram(1)[:4]))
    check("SET_SENS(Color) writes the page", f"erase {PAGES[1]:#x}" in upgraded.flash_ops and not upgraded.errors,
          "; ".join(upgraded.errors[:2]))
    upgraded.power_up()
    check("next power-up: slot 0 back to default, key map kept", upgraded.ram(1)[:20] == want, str(upgraded.ram(1)[:20]))

    # 4) the LED driver on the booted RAM: pure green / red per pad
    ram = bytes(upgraded.uc.mem_read(COLOR, 72))
    for k in range(4):
        rgb, wire = led_frame(new, ram, 1 << k)
        code = DEFAULT_KEYS[k]
        r, g, b = expect_rgb(code)
        check(f"LED K{k + 1} ({DIRECTION[k]}) lit = {'green' if code == G else 'red'} (R,G,B) = {expect_rgb(code)}",
              rgb[k] == (r, g, b) and wire[k] == (g, r, b) and all(rgb[j] == (0, 0, 0) for j in range(5) if j != k),
              f"rgb={rgb[:4]} wire={wire[:4]}")
    rgb_all, _ = led_frame(new, ram, 0x0F)
    check("LED all four pads: G R R G", [rgb_all[k] for k in range(4)] == [expect_rgb(c) for c in DEFAULT_KEYS[:4]], str(rgb_all[:4]))
    old_fresh = Board(old)
    old_fresh.power_up()
    rgb_old, _ = led_frame(old, bytes(old_fresh.uc.mem_read(COLOR, 72)), 0x0F)
    check("V3.4 control: purple purple yellow blue",
          [rgb_old[k] for k in range(4)] == [expect_rgb(c) for c in (5, 5, 3, 4)], str(rgb_old[:4]))

    print(f"\n{'ALL PASS' if fails == 0 else f'{fails} FAIL'}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
