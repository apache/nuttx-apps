#!/usr/bin/env python3
############################################################################
# apps/games/sega_genesis/tools/test_tcm.py
#
# SPDX-License-Identifier: Apache-2.0
#
# Licensed to the Apache Software Foundation (ASF) under one or more
# contributor license agreements.  See the NOTICE file distributed with
# this work for additional information regarding copyright ownership.  The
# ASF licenses this file to you under the Apache License, Version 2.0 (the
# "License"); you may not use this file except in compliance with the
# License.  You may obtain a copy of the License at
#
#   http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
# License for the specific language governing permissions and limitations
# under the License.
#
############################################################################

"""@file test_tcm.py
@brief Check the deployed layout of the mthCoreH743-v1 flat Genesis build.
"""

import re
import subprocess
import sys
import tempfile
from pathlib import Path

elf = Path(sys.argv[1])
image = Path(str(elf) + ".bin").read_bytes()


def arm(tool, *args):
    return subprocess.check_output(["arm-none-eabi-" + tool, *args, elf], text=True)


symbols = {
    name: int(addr, 16)
    for addr, name in re.findall(r"^(\w{8}) . (\S+)$", arm("nm"), re.M)
}
for name in (
    "m68k_execute",
    "genesis_render_paced",
    "genesis_run",
    "genesis_vdp_advance",
):
    assert 0x100 <= symbols[name] < 65536, (name, hex(symbols[name]))
for name in ("m68ki_cpu", "g_tile_stamp", "g_dispatch"):
    assert 0x2001C000 <= symbols[name] < 0x20020000, name
# A spilled stamp base was reloaded as a framebuffer pointer on the H743.
# Reject a stack-derived lookup or renewed inlining into the fused renderer.
lookup = arm("objdump", "-d", "--disassemble=tile_row_cached")
assert "<tile_row_cached>:" in lookup, "tile lookup must be isolated"
assert 0x100 <= symbols["tile_row_cached"] < 65536
assert not re.search(r"ldr\S*\s+\w+, \[sp", lookup), lookup
assert hex(symbols["g_tile_stamp"]) in lookup
# GCC can inline the compositor into genesis_render_paced. Check the
# call sites with inline debug frames rather than requiring a symbol.
calls = re.findall(
    r"^\s*([0-9a-f]+):.*\bbl\S*\s+\w+ <tile_row_cached>",
    arm("objdump", "-d", "-j", ".itcm"),
    re.M,
)
assert calls
frames = subprocess.check_output(
    ["arm-none-eabi-addr2line", "-fi", "-e", elf, *calls], text=True
)
assert "fused_scanline_fullscroll" in frames or "genesis_render_paced" in frames
print("PASS isolated tile lookup, no stack reload")
assert symbols["_sdtcm"] == 0x2001C000 and symbols["_edtcm"] <= 0x20020000
assert symbols["_ebss"] < 0x24080000
assert symbols["_stext"] == 0x8000000
assert symbols["_sitcm"] == 0x100 and symbols["_eitcm"] <= 65536
start = symbols["_fitcm"] - symbols["_stext"]
size = symbols["_eitcm"] - symbols["_sitcm"]
assert size and start > 0 and start + size <= len(image)
with tempfile.TemporaryDirectory() as work:
    section = Path(work) / "itcm.bin"
    subprocess.check_call(
        ["arm-none-eabi-objcopy", "-O", "binary", "-j", ".itcm", elf, section]
    )
    assert section.read_bytes() == image[start : start + size]
heap = arm("objdump", "-d", "--disassemble=arm_addregion")
assert "0x1c000" in heap and "0x20000000" in heap
boot = arm("objdump", "-d", "--disassemble=__start")
before_cache = boot[:boot.index("<up_enable_icache>")]
if "<stm32_tcmenable>" not in before_cache:
    # GCC can inline the enable routine. Verify both SCB control stores
    # using the same system-control base, followed by the barriers.
    base = re.search(r"mov(?:\.w)?\s+(r\d+), [^\n]*0xe000e000", before_cache)
    assert base, "missing SCB base before I-cache enable"
    reg = base.group(1)
    stores = before_cache[base.end():]
    for offset in (0xF90, 0xF94):
        store = re.search(rf"str(?:\.w)?\s+r\d+, \[{reg}, #{offset}\]", stores)
        assert store, f"missing TCM control write at {offset:#x}"
        stores = stores[store.end():]
    assert stores.index("dsb") < stores.index("isb")
if "--blocks" in sys.argv:
    blocks = symbols["g_blocks"]
    assert 0x24000000 <= blocks <= 0x24080000 - 9728
    assert re.search(r" 00002600 b g_blocks$", arm("nm", "-S"), re.M)
    print("PASS 128 decoded ROM blocks in AXI SRAM")
if "--axi-frames" in sys.argv:
    frames = symbols.get("g_axi_frames", 0)
    assert 0x24000000 <= frames <= 0x24080000 - 3 * 320 * 224, "native frames outside AXI SRAM"
    assert frames % 32 == 0 and frames + 3 * 320 * 224 <= symbols["_ebss"]
    assert re.search(r" 00034800 b g_axi_frames$", arm("nm", "-S"), re.M)
    assert symbols["_ebss"] <= 0x24060000, "leave at least 128 KiB for stack and heap"
    print("PASS three aligned AXI frames; free after BSS:", 0x24080000 - symbols["_ebss"])
if "--serial-bands" in sys.argv:
    assert (
        "g_dma_band" not in symbols and "genesis_prepare_band" not in symbols
    ), "serial mode must not overlap scaling and DMA2D writes"
    slot = re.search(r"^([0-9a-f]+) 00002000 b band\.\d+$", arm("nm", "-S"), re.M)
    assert slot and 0x24000000 <= int(slot[1], 16) <= 0x24080000 - 8192
    assert int(slot[1], 16) % 32 == 0
    assert "stm32_dma2d_genesis_copy_l8x2" in symbols
    assert "g_fifo_windows" in symbols
    print("PASS single AXI band, synchronous copy and scanout diagnostics")
if "--pipeline" in sys.argv:
    band = symbols["g_dma_band"]
    assert band % 32 == 0 and 0x24000000 <= band <= 0x24080000 - 16384
    assert re.search(r" 00004000 b g_dma_band$", arm("nm", "-S"), re.M)
    assert 0x100 <= symbols["genesis_prepare_band"] < 65536
    dma = arm("objdump", "-d", "--disassemble=stm32_dma2d_genesis_pipeline")
    # At -O2 nxmutex_lock/unlock inline to the semaphore primitives.
    lock, unlock = ("<nxmutex_lock>", "<nxmutex_unlock>")
    if lock not in dma:
        lock, unlock = ("<nxsem_wait>", "<nxsem_post>")
    assert (
        dma.index(lock)
        < dma.index("blx")
        < dma.index("<nxsem_wait_uninterruptible>")
        < dma.index(unlock)
    )
    print("PASS double AXI band and DMA callback order")
print("PASS ITCM bytes", size, "DTCM bytes", symbols["_edtcm"] - symbols["_sdtcm"])
