#!/usr/bin/env python3
"""
用 Unicorn 跑镜像里真实的键扫描（0x080069CC）与 RAW 帧打包（0x080065EC），
再跑 HID 类请求处理（0x0800A248）的 GET_REPORT 分支，核对上位机调试页
实际能拿到的 "AMRAW" 报文里到底带了几路采样。

  python3 firmware/tests/emu_raw_frame.py firmware/PADUEX5_V3.4.bin
  python3 firmware/tests/emu_raw_frame.py firmware/PADUEX4_V3.4.bin

结论（两个镜像相同）：
  * 扫描尾部在 RAW 模式标志置位时调用 0x080065EC(RAW 表, 36)，把 36 路
    全部按大端写进回包缓冲 pdata+0x11E：[0..4]="AMRAW" [5..6]=KeyCode
    [7]=0xAA [8+2i..9+2i]=RAW[i]，共 80 字节；
  * GET_REPORT 只回 min(wLength, 64) 字节，所以上位机一次拿到第 0～27 路，
    第 5 键的第 16～19 路位于报文第 40～47 字节，在 64 字节之内。
只给 printf、USB 发包、灯带打桩，其余均为镜像原字节。
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R5, UC_ARM_REG_SP

BASE = 0x08004000
RAM = 0x20000000
STACK_TOP = 0x20006000
STOP = 0x0800FFF0

APPUSER = 0x200019D0
RAW = APPUSER + 0x26          # u16[36]  0x200019F6
SENSI = APPUSER + 0xFE
DTICK = APPUSER + 0x18E
KEYCODE = APPUSER + 0x1D6
ADC_NEW = 0x20001BAE
CONFIGMODE = 0x20000008

UDEV = 0x20001730             # 0x080065EC 里 ldr r4,=0x20001730 ; ldr r6,[r4,#4] ; ldr r0,[r6,#0x24]
CLASS_HANDLER = 0x2000000C
PDATA = 0x20000178
REPLY = PDATA + 0x11E         # GET_REPORT 回包缓冲

FN_SCAN = 0x080069CC
FN_CLASS_REQ = 0x0800A248
FN_CTRL_SEND = 0x0800B960
FN_PRINTF = 0x08004390
FN_REPORT_NORMAL = 0x08005D48
FN_REPORT_HID = 0x08005C20
FN_LED = 0x08005018
STUBS = (FN_PRINTF, FN_REPORT_NORMAL, FN_REPORT_HID, FN_LED, FN_CTRL_SEND)


class Board:
    def __init__(self, image: bytes):
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        self.uc.mem_map(0x08000000, 0x20000)
        self.uc.mem_map(RAM, 0x10000)
        self.uc.mem_write(BASE, image)
        self.uc.mem_write(CONFIGMODE, bytes([0x10]))
        self.uc.mem_write(SENSI, b"".join(struct.pack("<H", 200) for _ in range(36)))
        self.uc.mem_write(DTICK, b"\x00" * 72)
        self.uc.mem_write(UDEV + 4, struct.pack("<I", CLASS_HANDLER))
        self.uc.mem_write(CLASS_HANDLER + 0x24, struct.pack("<I", PDATA))
        self.ctrl_sends: list[tuple[int, int]] = []
        self.uc.hook_add(UC_HOOK_CODE, self._hook)

    def _hook(self, uc: Uc, addr: int, size: int, _):
        if addr in STUBS:
            if addr == FN_CTRL_SEND:
                self.ctrl_sends.append((uc.reg_read(UC_ARM_REG_R1), uc.reg_read(UC_ARM_REG_R2)))
            uc.reg_write(UC_ARM_REG_R0, 0)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def set_raw_mode(self, on: bool) -> None:
        flags = self.uc.mem_read(APPUSER + 1, 1)[0]
        flags = (flags | 1) if on else (flags & ~1)
        self.uc.mem_write(APPUSER + 1, bytes([flags]))

    def scan(self, adc: list[int]) -> None:
        self.uc.mem_write(ADC_NEW, b"".join(struct.pack("<H", v) for v in adc))
        self.uc.reg_write(UC_ARM_REG_SP, STACK_TOP)
        self.uc.reg_write(UC_ARM_REG_LR, STOP | 1)
        self.uc.emu_start(FN_SCAN | 1, STOP, count=200000)

    def get_report(self, wlength: int) -> tuple[int, int]:
        """HID 类请求 GET_REPORT(Input, 接口 3)，返回 ctrl_send 的 (buf, len)。"""
        setup = 0x20005F00
        self.uc.mem_write(setup, struct.pack("<BBHHH", 0xA1, 0x01, 0x0100, 0x0003, wlength))
        self.ctrl_sends.clear()
        self.uc.reg_write(UC_ARM_REG_R0, UDEV)
        self.uc.reg_write(UC_ARM_REG_R1, setup)
        self.uc.reg_write(UC_ARM_REG_SP, STACK_TOP)
        self.uc.reg_write(UC_ARM_REG_LR, STOP | 1)
        self.uc.emu_start(FN_CLASS_REQ | 1, STOP, count=20000)
        assert len(self.ctrl_sends) == 1, self.ctrl_sends
        return self.ctrl_sends[0]

    def reply(self, n: int) -> bytes:
        return bytes(self.uc.mem_read(REPLY, n))


def main() -> int:
    img_path = Path(sys.argv[1] if len(sys.argv) > 1 else "firmware/PADUEX5_V3.4.bin")
    img = img_path.read_bytes()
    fails = 0

    def check(name: str, got, want) -> None:
        nonlocal fails
        ok = got == want
        fails += 0 if ok else 1
        print(f"[{'PASS' if ok else 'FAIL'}] {name}: got {got!r} want {want!r}")

    adc = [0x1000 + i * 0x11 for i in range(36)]      # 36 路各不相同，便于逐路核对
    b = Board(img)
    b.set_raw_mode(False)
    b.scan(adc)
    check("非 RAW 模式不写回包缓冲", b.reply(8), b"\x00" * 8)

    b = Board(img)
    b.set_raw_mode(True)
    b.scan(adc)
    frame = b.reply(80)
    check("帧头 AMRAW", frame[:5], b"AMRAW")
    check("[7] = 0xAA", frame[7], 0xAA)
    keycode = struct.unpack("<H", b.uc.mem_read(KEYCODE, 2))[0]
    check("[5..6] = KeyCode 大端", (frame[5] << 8) | frame[6], keycode)
    got = [(frame[8 + 2 * i] << 8) | frame[9 + 2 * i] for i in range(36)]
    check("36 路全部按大端写入 [8..79]", got, adc)
    k5 = [(frame[40 + 2 * j] << 8) | frame[41 + 2 * j] for j in range(4)]
    check("第 5 键第 16～19 路位于字节 40～47", k5, adc[16:20])

    buf, n = b.get_report(64)
    check("GET_REPORT(wLength=64) 回包来自 pdata+0x11E", hex(buf), hex(REPLY))
    check("GET_REPORT(wLength=64) 长度", n, 64)
    buf, n = b.get_report(80)
    check("GET_REPORT(wLength=80) 被截到 64", n, 64)
    buf, n = b.get_report(48)
    check("GET_REPORT(wLength=48) 原样回 48", n, 48)

    print(f"\n{img_path.name}: {'ALL PASS' if fails == 0 else f'{fails} FAIL'}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
