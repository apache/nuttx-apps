# Sega Genesis on NuttX

`sega` is a single NSH application for running external cartridge images.
No cartridge data is distributed with the emulator. Use images you have
permission to run. The emulator does not produce audio.

## Requirements

Use a flat Cortex-M7 build with mount points, setjmp support and an 8-bit
indexed framebuffer (`VIDEO_FB` and `FB_CMAP`). Give the application
exclusive use of `/dev/fb0`. The LCD menu uses the 1024x600 layout and
mono 5x8 font; the console also lists the cartridges.

Budget contiguous heap space for the largest cartridge, plus CPU tables,
64 KiB of work RAM, 8 KiB of Z80 RAM, VDP state, rendering buffers and any
heap-backed caches. An L8 framebuffer consumes one byte per pixel before
stride padding. External RAM is normally required. The CPU scaler does not
need a custom DMA driver. The in-tree `mthCoreH743-v1:nxSega` preset enables DMA2D.

## Build on mthCoreH743-v1

From a clean `nuttx` tree with `nuttx-apps` alongside it:

```sh
./tools/configure.sh -l -a ../nuttx-apps mthCoreH743-v1:nxSega
make menuconfig
make -j4
```

Under **Application Configuration → Games → Sega Genesis**, uncheck
**Use DMA2D for STM32H743 L8 display transfers** for CPU-only copies.
This removes the custom L8 copy functions and disables the overlapping
pipeline without turning off the generic STM32 DMA2D driver.

## Install a cartridge

1. On a FAT microSD card make a folder called `sega` in the root. Copy raw,
   non-interleaved `.gen`, `.md` or `.bin` cartridges there. Extract ZIPs first.
2. Insert the card and type `sega` at the NSH prompt. The launcher reuses
   an existing FAT mount at `/mnt` or tries to mount `/dev/mmcsd0p0` there.
   It scans `/mnt/sega` (one level, sorted,
   case-insensitive extensions). It scans `/mnt` instead if the folder is absent.
3. Choose a filename. USB: arrows and Enter; Xbox: D-pad and A or Start;
   NSH: number and Enter. Esc, B or Q respectively close the menu.
   Quit a game to return to the list. Exit the menu and
   run `sega` again after changing files. `sega /mnt/sega/example.gen` skips
   the list and returns directly to NSH after play.

The scanner checks the file size (512 bytes to 8 MiB, even), SEGA header
and reset vector. Only the selected ROM is loaded in full.
All images use the same interpreter and renderer. Timing comes from the
cartridge region header, not its name or checksum. Compatibility
varies: no audio output, cartridge bank switching or persistent cartridge saves.
The silent Z80 runs on demand for shared-RAM handshakes. Write-only drivers
are deferred until the first RAM read, with roughly one frame of catch-up.
Bus grants are sampled once per line; FM status is always ready.

## Build once

Use GNU Make for this application; CMake is not supported.
The Make build runs `bash tools/prepare_cores.sh` automatically. It needs
Bash, curl, GNU tar, sha256sum, patch and a host C compiler. Run the same
script before standalone tests if you have not built the target yet.
For offline builds set `GENESIS_DOWNLOADS` to an absolute directory with
`musashi-<mrev>.tar.gz`, `<zrev>-z80.c`, `<zrev>-z80.h` and `<zrev>-LICENSE`.
The exact revisions, URLs and expected digests are in the script. Existing
cache entries are checked too. See [CPU core notices](patches/README.md).

Under **Application Configuration → Games → Sega Genesis**, set shared
priority (100), stack (16384 bytes) and display resolution. There are
no per-game build settings. Modes: 320x240, 640x480, 800x640, 1024x768 and
1024x600 (default). The viewport is centered and fitted to the physical LCD;
this setting does not reprogram panel timing. The nxSega preset supports FAT
long filenames up to 96 characters. ROMs are not included in the firmware.

## Runtime optimization

The Sega Genesis menu exposes task priority, stack size, startup resolution,
DMA2D on supported hardware, adaptive frame rate and exit statistics.
The remaining optimizations are internal defaults, not user settings.
All scheduling state resets on launch.

- **Show performance statistics on exit** uses the NuttX hardware performance counter (DWT),
  not a debugger. The exit line reports cumulative guest frames/s, display
  submissions/s and the current output target.
  `cpu` includes bus handlers called from Musashi. `vdp+io` covers scanline
  updates, IRQ setup, scheduling and input. `render` includes composition;
  `output` includes the full-screen scale, transfer and page flip path.
  CPU-only scaling can be charged to render. `wait` is intentional pacing.
  Costs are elapsed cycle shares including preemption, not exclusive CPU
  utilization. `idle_hits` and `skipped_cycles` describe accelerated guest
  work, not host cycles saved.
- **Adaptive frame rate** starts at 30 FPS. Six misses over 1.5 ms in ten
  presentations lower the target one step. PAL tries 25 FPS (one frame
  per two updates) before 20 and 15 FPS. NTSC uses 20 and 15 FPS. Three windows
  with at most one miss each and at least 8 ms mean headroom each restore
  one step. This is a target, not a guaranteed rate.
  Every guest update, input sample and IRQ still runs at the original point.
  Turning adaptation off restores fixed 30 Hz pacing.

### Internal CPU optimizations

- **Cache immutable 68000 instruction dispatch** keeps 512 tagged entries
  in 6 KiB of internal RAM. Each entry holds an opcode, its existing Musashi
  handler and its base cycle count. Operand reads, IRQs and device accesses
  remain live. RAM execution and boundary fetches bypass the cache. The
  flat ROM mapping must remain immutable and the bus must not inject external
  bus faults. Revisit caching before adding bank switching or bus faults.
  The private build hook does not modify the pinned upstream tree. Each
  launch and exit clears the entries, even for equal-size cartridges.
  On a PC miss, a 4096-entry opcode table (32 KiB on Cortex-M7) reuses
  the 68000 handler and cycle cost across addresses. It does not cache
  operands or execute successors. Both tables reset on cartridge changes.
  Run `cc -O2 -Isrc tools/test_decode.c -o "$TMPDIR/decode"` and then
  `"$TMPDIR/decode"` with a writable TMPDIR to check all opcode tags.
  With fast dispatch, a separate 10 KiB SRAM buffer serves cartridge data
  and VDP source reads in 16-byte lines. It resets on launch and never
  stores decoded instructions. Partial lines use direct reads. On the
  STM32H743XI with LTDC, cache refills space out external reads to avoid
  starving display fetches. Recheck `fifo_windows` during active gameplay
  after changing CPU clocks, external memory timing or the refill loop.
- **Experimental 68000 ROM block cache** (`CONFIG_GAMES_SEGA_GENESIS_BLOCKS`)
  is disabled in `nxSega` and requires dispatch caching. On a repeated ROM PC,
  learn up to six consecutive decoded instructions from actual execution.
  The 128 slots occupy 9,728 bytes in AXI SRAM on this board. No generated
  native code or cartridge patches are involved. Replay checks each PC and
  stops at the cycle budget, a CPU stop or a different control flow. Changing
  cartridges invalidates the block cache along with dispatch entries.
- **Scanline scheduling** skips display-only register, palette and scroll
  snapshots for frames not due for presentation. CPU budgets, horizontal
  IRQs, vertical blanking, status reads and input still advance normally.
  The reference replay forces full capture to check equivalence.
- **Idle detection** accounts for complete, verified work-RAM poll iterations
  within the current CPU slice. Immediate `BTST` with short `BEQ`/`BNE`
  supports `(An)` and absolute short/long work RAM, never MMIO. The cache
  and idle detector never write to the ROM.

For a slowdown, compare guest rate against 50 PAL or 60 NTSC, not `shown`.
If guest rate remains low at the minimum display target with most time in
`cpu`, skipping more rendering may not solve the bottleneck.

### Rendering acceleration

**Accelerate tile, sprite and LCD rendering** (`CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER`)
is enabled by default. It reuses decoded row coverage until the pattern changes,
skips opaque-covered background fetches on sprite-free lines, and builds the
sprite lists once per sprite-table or width change. Fractional LCD widths
reuse a sampling table.

The VDP captures display registers, scroll values and CRAM at the start of
each visible line. The renderer centers narrow rows in mixed-width frames.
Sprite link order resolves overlaps before plane priority. Off-screen sprites
consume the line fetch budget, and raw X zero masks subsequent sprites after
nonzero X. The raster buffer uses 54,628 bytes of heap during play only.

Constant palettes retain the direct 64-index path. When CRAM changes during
active display, the renderer assigns LCD indices to visible RGB colors in
scan order. After 256 distinct colors, additional colors use the nearest
available RGB entry. This is scanline timing, not dot timing: name tables,
sprite attributes and tile patterns still use end-of-display VRAM.

On the STM32H743 double-buffer path each LCD page keeps its own last native
image. Before scaling an eight-line band, compare the exact source indices
against that page. Unchanged bands require no scaling or DMA. A palette-only
change still updates the LCD palette. Resizes, source width changes and failed
transfers invalidate history. Page flips and pacing still run on static images.
Three 320×224 byte images rotate inside the existing 512 KiB staging allocation;
the renderer does not allocate another framebuffer. The `Genesis DMA:` exit
line reports sent and reused bands, not physical refresh rate.

Run `bash tools/test_render.sh` on Linux for sanitizer-backed pixel, sprite,
partial-cache and alternating-page tests.

### STM32H743 memory and DMA overlap

The `nxSega` profile enables TCM, AXI frame storage and overlapping DMA.
The LCD still uses two SDRAM pages with vertical-blank changes.
`fifo_windows` counts intervals with at least one LTDC FIFO underrun,
not individual events.

- `CONFIG_GAMES_SEGA_GENESIS_AXI_FRAMES` reserves 210 KiB of AXI SRAM
  for the working frame and two native 320×224 page histories. This keeps
  scaling reads off the external bus. This and the pipeline follow the DMA2D setting.
- `CONFIG_GAMES_SEGA_GENESIS_TCM` copies the execution loop and selected
  rendering routines from flash into ITCM at boot. The top 16 KiB of DTCM
  holds zero-initialized CPU state, dispatch entries and tile tags. The
  remaining 112 KiB stays in the NuttX heap. This does not move the tile cache.
- `CONFIG_GAMES_SEGA_GENESIS_PIPELINE` uses two 8 KiB AXI SRAM buffers.
  While DMA2D writes one band, the caller scales the next changed band into
  the other. The driver waits for completion before releasing the slot.
  A failed transfer prevents page publication.

The `nxSega` preset supplies the required memory layout and startup code.
Run `bash tools/test_render.sh` for pixel comparisons and simulated transfer
failures. Check the `nxSega` ELF with
`python3 tools/test_tcm.py ../../../nuttx/nuttx --axi-frames --pipeline`.
Use `--serial-bands` instead of `--pipeline` for synchronous DMA and omit
`--axi-frames` if using SDRAM staging.
Measure actual frame times on the board, not with the host's simulated clock.

## Tile cache

The renderer automatically caches 2048 tiles × 64 bytes. On mthCoreH743-v1
it uses SRAM2 at `0x30020000`. The board ends the D2 heap at that address.
Other boards use heap storage, released when the renderer closes.

## Change resolution without restarting

Press **R** (USB keyboard or NSH) or **Y** (Xbox 360) in the list or
while playing. Each press advances one mode. The menu shows the selected
size. The renderer applies it at the next presentation, without resetting
the cartridge. The selection carries over between games; reboot restores
the menuconfig startup default. On the 1024x600 LCD, 800x640 fits as
750x600 and 1024x768 fits as 800x600. Other choices display at their
requested size.

## Return to the game list

Hold Xbox **Start** or USB keyboard **Enter** continuously for three
seconds. A short press still sends Start to the game. The long hold ends
the current session (no save state) and opens the game list, even after
a direct ROM launch. Release Start before choosing another title.

## In-game controls

NSH: P starts, A/D move, S centers, W/V pulse up/down, Z/X/C map to A/B/C,
Q quits.

## Automatic input selection

Connect USB devices before starting `sega`. The game list and each game
open the first available input: Xbox 360, then USB HID keyboard, then NSH.
The `nxSega` preset includes both USB drivers. No input choice or rebuild
is needed. If a device disconnects during play, NSH takes over until the
next game or menu opens.

## USB keyboard (all games)

Enable `USBHOST_HIDKBD` with raw scancodes and keyboard byte stream disabled.
Connect `/dev/kbda` before launch. Use arrows or WASD to move, Z/X/C for
Genesis A/B/C, Enter for Start and Esc or Q to quit. Hold directions while
pressing actions. If the device is absent or disconnects, use NSH controls.

## Xbox controls (all games)

The `USBHOST_XBOXCONTROLLER` path prefers `/dev/xboxkbda`
keyboard events. Use the D-pad to move, Start to start, and A/B/X for Genesis
A/B/C. Hold Start+A+B+X for 120 guest frames to exit. If the event device is
unavailable, `/dev/xboxa` raw reports also support the left stick. If neither
opens, the launcher tries the keyboard before NSH.

## Maintenance and testing

`sega_main.c` owns discovery and the single-instance guard. The launcher
validates the image and owns its lifetime. The CPU adapter schedules
scanlines, interrupts and input; the VDP records raster state and the
renderer converts it to indexed pixels. Use synthetic fixtures
for host tests and keep game-specific replays outside the source tree. Test both region timings and compare
optimized execution with the reference path when changing the scheduler.

Run these commands from `games/sega_genesis` on Linux after a Make build.
The host tests use GCC, GNU ld, Bash and the address and undefined behavior
sanitizers. No cartridge images are required.

```sh
bash tools/test_mount.sh
bash tools/test_render.sh
bash tools/test_xbox.sh
```

Host display and input tests use mocks. On hardware, check palette changes,
controller disconnect, returning to the list and successive launches.
Report the board, framebuffer format, configuration and compiler version.
Guest updates per second and LCD presentations per second are distinct.
