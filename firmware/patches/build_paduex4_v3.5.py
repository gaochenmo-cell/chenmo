#!/usr/bin/env python3
"""
Build PADUEX4_V3.5.bin from PADUEX4_V3.4.bin.

Four-key pad: the default LED colour of the up / down pads is blue and of the
left / right pads red, and that default is applied at every power-up.

Colour format (App_RGB): Color[key*4] is a 3-bit code, R = 1, G = 2, B = 4.
The LED driver writes AppRGB.Brightness into every channel whose bit is set
and 0 into the others, so code 4 is pure blue (0, 0, Brightness) and code 1 is
pure red (Brightness, 0, 0). Color[key*4+1] carries the keyboard remap
(paduex5-keymap.md) and Color[key*4+2..3] are unused.

Key -> direction on the four-key board (README / paduex4-no-fifth-key.md):
K1 = up, K2 = left, K3 = right, K4 = down.

  1. Default table 0x0800CEDC (36 x u16), referenced only from 0x08006508
     (the colour page fall-back of the boot config load):
       K1  5,5,5,5 -> 4,4,4,4   (up,    blue)
       K2  5,5,5,5 -> 1,1,1,1   (left,  red)
       K3  3,3,3,3 -> 1,1,1,1   (right, red)
       K4  4,4,4,4 -> 4,4,4,4   (down,  blue, already so in V3.4)
     K5 (4) and the six unused keys are untouched.

  2. 0x080064B0..0x080064C6 (22 bytes) inside the boot config load 0x08006470.
     The two debug prints "Sensi RAW" / "Color RAW" (a print-table call each)
     become a loop that copies Color[k*4] from the default table for k = 0..8,
     after the colour page 0x08010800 has been loaded into RAM:

         movs r4, #0
         b    cmp
       body:
         ldr  r0, [pc, #0x54]     ; 0x0800650C -> 0x20001B16, Color
         ldr  r1, [pc, #0x50]     ; 0x08006508 -> 0x0800CEDC, default table
         ldrh.w r2, [r1, r4, lsl #1]
         strh.w r2, [r0, r4, lsl #1]
         adds r4, #4
       cmp:
         cmp  r4, #0x24
         blt  body

     Only slot 0 of each key is written: a colour saved by the host before the
     upgrade is loaded and then replaced, the key map in slot 1 survives.
     SET_SENS type 1 still writes RAM and flash, so a colour chosen on the host
     takes effect until the next power-up. The "DTick RAW" print and the two
     byte stores that follow it are untouched, as is the V3.4 DTick clear loop.

  3. 0x0800616A  movs r1,#4 -> movs r1,#5. GET_MODE reports V3.5. HVer stays 0x14.

Scan, threshold compare, LED driver, key remap, the flash driver and the three
flash pages are not in the diff. 0x14C stays 0x080084A5. Size stays 37072.
The five-key image is not rebuilt.
"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

from capstone import CS_ARCH_ARM, CS_MODE_THUMB, Cs

BASE = 0x08004000
SIZE = 37072
USB_VECTOR_OFF = 0x14C
USB_VECTOR = 0x080084A5

SRC_NAME = "PADUEX4_V3.4.bin"
DST_NAME = "PADUEX4_V3.5.bin"
HVER = 0x14

COLOR_R, COLOR_G, COLOR_B = 1, 2, 4
COLOR_TAB = 0x0800CEDC
COLOR_TAB_REF = 0x08006508
COLOR_RAM_REF = 0x0800650C
COLOR_RAM = 0x20001B16
TAB_ENTRIES = 36
OLD_TAB = (5,) * 8 + (3,) * 4 + (4,) * 8 + (1,) * 4 + (4,) * 4 + (1,) * 4 + (4,) * 4
# K1 up, K2 left, K3 right, K4 down; K5.. unchanged
NEW_KEYS = (COLOR_B, COLOR_R, COLOR_R, COLOR_B)
NEW_TAB = tuple(c for c in NEW_KEYS for _ in range(4)) + OLD_TAB[16:]

LOOP_SITE = 0x080064B0
LOOP_END = 0x080064C6
LOOP_BYTES = bytes.fromhex(
    "0024"        # movs r4, #0
    "06e0"        # b cmp
    "1548"        # ldr r0, [pc, #0x54]  ; Color
    "1449"        # ldr r1, [pc, #0x50]  ; default table
    "31f81420"    # ldrh.w r2, [r1, r4, lsl #1]
    "20f81420"    # strh.w r2, [r0, r4, lsl #1]
    "0434"        # adds r4, #4
    "242c"        # cmp r4, #0x24
    "f6db"        # blt body
)
# the two print-table calls being replaced
OLD_LOOP_BYTES = bytes.fromhex(
    "2422" "1649" "4839" "19a0" "fef7f4f9"     # movs r2,#0x24; ldr r1,=Color; subs r1,#0x48; adr r0,"Sensi RAW"; bl print_table
    "2422" "1349" "19a0" "fef7eff9"            # movs r2,#0x24; ldr r1,=Color; adr r0,"Color RAW"; bl print_table
)
FW_MINOR_SITE = 0x0800616A
HVER_SITE = 0x0800615E


def off(va: int) -> int:
    return va - BASE


def build(src_name: str = SRC_NAME, dst_name: str = DST_NAME, hver: int = HVER) -> int:
    root = Path(__file__).resolve().parents[1]
    src = (root / src_name).read_bytes()
    buf = bytearray(src)
    assert len(buf) == SIZE
    assert len(LOOP_BYTES) == LOOP_END - LOOP_SITE == len(OLD_LOOP_BYTES)
    assert struct.unpack_from("<I", buf, USB_VECTOR_OFF)[0] == USB_VECTOR
    assert buf[off(HVER_SITE)] == hver, "HVer"
    assert buf[off(FW_MINOR_SITE):off(FW_MINOR_SITE) + 2] == bytes([4, 0x21]), "input must be V3.4"
    assert struct.unpack_from(f"<{TAB_ENTRIES}H", buf, off(COLOR_TAB)) == OLD_TAB
    assert struct.unpack_from("<I", buf, off(COLOR_TAB_REF))[0] == COLOR_TAB
    assert struct.unpack_from("<I", buf, off(COLOR_RAM_REF))[0] == COLOR_RAM
    refs = [BASE + i for i in range(0, SIZE - 3, 4) if struct.unpack_from("<I", buf, i)[0] == COLOR_TAB]
    assert refs == [COLOR_TAB_REF], [hex(r) for r in refs]
    assert buf[off(LOOP_SITE):off(LOOP_END)] == OLD_LOOP_BYTES, "print-table calls"
    # what follows the site must still be the DTick print + the two byte stores
    assert buf[off(LOOP_END):off(LOOP_END) + 12] == bytes.fromhex("2422" "1049" "4831" "19a0" "fef7e9f9")

    struct.pack_into(f"<{TAB_ENTRIES}H", buf, off(COLOR_TAB), *NEW_TAB)
    buf[off(LOOP_SITE):off(LOOP_END)] = LOOP_BYTES
    buf[off(FW_MINOR_SITE)] = 5

    assert len(buf) == SIZE
    assert buf[:0x200] == src[:0x200]
    assert struct.unpack_from("<I", buf, USB_VECTOR_OFF)[0] == USB_VECTOR
    assert buf[off(HVER_SITE)] == hver
    diffs = [BASE + i for i, (a, b) in enumerate(zip(src, buf)) if a != b]
    allowed = set(range(LOOP_SITE, LOOP_END))
    allowed.update(range(COLOR_TAB, COLOR_TAB + 2 * TAB_ENTRIES))
    allowed.add(FW_MINOR_SITE)
    stray = [hex(d) for d in diffs if d not in allowed]
    assert not stray, stray

    dst = root / dst_name
    dst.write_bytes(buf)
    print(f"diff vs {src_name}: {len(diffs)} bytes")
    print(f"wrote {dst} ({len(buf)} bytes), 0x14C = {struct.unpack_from('<I', buf, USB_VECTOR_OFF)[0]:#010x}")
    print(f"colour default table {COLOR_TAB:#010x}: {NEW_TAB[:20]}")
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    print(f"-- {LOOP_SITE:#010x} --")
    for insn in md.disasm(LOOP_BYTES, LOOP_SITE):
        print(f"  {insn.address:#010x}: {insn.mnemonic}\t{insn.op_str}")
    return 0


def main() -> int:
    return build()


if __name__ == "__main__":
    sys.exit(main())
