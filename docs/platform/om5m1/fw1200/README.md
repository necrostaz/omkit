# OM-5 Mark I firmware 1.2 (`om5m1/fw1200`)

Platform driver, loader patch, release metadata and platform notes for the **OM SYSTEM OM-5 Mark I (`E144`)**,
firmware **1.2 (`fw1200`)**.

- Driver: `src/platform/om5m1/fw1200/`
- Loader patch: `src/stub/platform/om5m1/fw1200/`
- Release definition: `release/platforms/om5m1/fw1200/`
- Extension header: `src/ext/include/omk_om5m1.h` (`OM5M1_EXT_LEVEL`)

No changes are made to `src/core/`, `src/sdk/`, `src/modules/`, or `src/platform/om5m2/`.

## Basis labels

Statements below follow the conventions of [`docs/platform/om5m2/README.md`](../../om5m2/README.md):

| Label | Meaning |
|---|---|
| **code** | Read directly in the decompressed `E144` v1.2 firmware image |
| **emulator** | Observed running in `om-emu` (`OM_EMU_MODEL=E144`, strict cache mode `OM_STRICT=cache`) |
| **camera** | Observed or measured on a real OM-5 Mark I running firmware 1.2 |
| **inference** | Follows from the above; not yet exercised directly on hardware |

## 1. Firmware identity

| Item | Value | Basis |
|---|---|---|
| Camera / model code | OM-5 Mark I, `E144` (`container_model` `1440`, `hard_code` `OLYE144000000000`) | code |
| Version | 1.2 (`1200`) | code |
| Official file | `OLY_E_144_1200_0000_0000.BIN`, 92,274,688 bytes, SHA-256 `a0c91f3ac7caaf0925b2af609e711183cf3b5982b3333224bcef26c0c5943d11` | code |
| Main payload (`0x0100`) | Flash `0x40780000`, 24,903,616 bytes; DRAM cached base `0x60021020`, expanded end `0x617e0fe0` | code |
| Sections | 10 BCS sections (sections 6 and 7 LZ4-compressed); loaded mask `omk_sections` at `0xa2693fa0` (`0x3ff` when complete) | code |
| Card update file | `DCOLYMP/E1449999.BIN` | code, camera |

All firmware addresses in `src/platform/om5m1/fw1200/` are cached execution addresses (`0x6...`); the uncached DRAM
alias is `+ 0x40000000` (`0xa...`).

## 2. Memory layout, caches and guard rules

| Region / rule | Value | Basis |
|---|---|---|
| Resource Record 0 free gap | `0xa36638ce..0xa3791000` (1,234,738 bytes; Record 0 base `0xa3091000`, size `0x005d28ce`, next record `0xa3791000`) | code |
| `OMK_BUF` / `core.ld` ceiling | Loader reads `CORE.BIN` to `0xa3670000` (cached `0x63670000`); `___image_end <= 0x636e0000` | code, camera |
| Module arena | `max(align4k(__image_end + 0x40000000), 0xa3690000)` to `0xa3780000 - ARENA_TAIL` (`0x800` release, `0x20900` debug) | code, camera |
| `W1` spare memory | `0xa17e2000..0xa19e0000` (2,088,816 bytes usable; between `main.expanded.bin` end `0x617e0fe0` and boot preload copy `0x619e1fe0`); 0 `mov/add imm32` refs in firmware | code, emulator, camera |
| DbgSup protected range | `0x60000200..0x60cbe800` (sections 1-6; identical to `om5m2/fw1100`) | code, camera |
| D-cache eviction source | `EVICT_FROM = 0x61100000` (256 KiB in LZ4 section 7, outside DbgSup and reset-head preload source `0x6002f020..0x6002f9a4`) | code, emulator, camera |
| CPU 1 shared state | `editor.c` (`C3D_SITE = 0x60ccf624`, OpenVG) runs on CPU 1; shared structs and `.rodata` tables are accessed via the uncached alias only | code, camera |

`core` writes to firmware code/data strictly through the uncached alias. The cached `core` image/stack and the uncached
arena are kept on separate 4 KiB pages (`src/platform/om5m1/fw1200/core.ld`). On boots 2->3 and 3->4 on a real camera,
`W1` canary marks survived across reboot (`its marks of the run before found whole`); heavy-DMA scenarios remain to be
stress-tested (see section 5).

## 3. Loader patch and identity checks

| Item | Address / detail | Basis |
|---|---|---|
| `FastEndCb` hook site | `0x601afcb2` (5 bytes -> `jmp 0x606205c0`, single 16 B I-cache line) | code, camera |
| Trampoline / `omk_hook` | `0x606205c0` (42 B) / `0x60620610` (312 B) in section 3 `0xff` tail | code, camera |
| `omk_done` | `0x615e9f00` (4 B) in section 9 (avoids referenced tail start `0x615e9848`) | code, camera |
| Safe boot key | Holding `OK` at power-on skips `CORE.BIN` and runs stock firmware | code, camera |
| Firmware fingerprint | 35 8-byte function prologues checked in `drv.c` before calling firmware functions (25 release + 10 `OMK_DEBUG`) | code, emulator, camera |
| Hook broker site list | 32 single-line jump sites + 2 data spans (34 entries total) in `sites.c` | code, emulator, camera |
| Platform service name | `om5m1` (`OM5M1` reserved in `tools/mkmod.py` `PLATFORM_NAMES`) | code |

File I/O (`fopen`..`findclose`, `0x606ab541..0x606acb9e`) is shifted `+0x1182` relative to `om5m2/fw1100`. All 32
jump sites fit within a single 16 B I-cache line.

## 4. Differences from `om5m2/fw1100`

- **No stock Color/Mono Profiles (`CREATPRF`)**: `E144` firmware setting descriptors (`0x6050a2a0`, 1439 entries) do
  not contain profile cells `904..1029`. `CREATPRF` is omitted from `RELEASE_MODULES` for `om5m1/fw1200`.
- **Film Look UI on `0x0202` Color Creator**: `E144` has no left editor column on `0x0407` and no items
  `5373..5377`. `pictprof.c` and `editor.c` host a 6-page editor (Film, Grain, Filter, Tone, Saturation, Highlights/Shadows)
  inside `SS_REC/ID_ST_SETVAL` (`0x0202`, item `5029`) with a CPU 1 OpenVG cassette renderer and page-tab bar.
- **Timer 500 auto-exit suppression (`pictprof.c`)**: `0x0202` arms GUI Timer 500 (`8000 ms`, handler `0x60d7da60`)
  which emits `EVT_END_DIRECT_SELECT (0x972b)`. A hook at `0x60d7da66` calls `f_gui_timer_stop (0x60d5147c)` and skips
  to the dispatcher epilogue (`0x60d7e9e0`) only when Film Look is active on `0x0202` item `5029`; all other `0x0202`
  items keep stock 8 s timeout behaviour.
- **Live ND32 (`nddrv.c`)**: Enables ND32 via UI virtualization (`1682`) and full 32-frame ISEQ job-11 merge. The
  buffer release helper entry is `f_buf_release = 0x6040ddbf` (`call [],4`, matching all 89 stock callers; `0x6040ddbc`
  is an earlier `add -4,sp` and caused a stack-corrupting reboot on real hardware before correction).
- **Film Grain (`graindrv.c`)**: `SET_SITE` is placed at `0x6036b230` (`+2 B` relative to `om5m2`) to keep the 5 B
  jump patch within a single 16 B I-cache line.
- **Stubbed subsystems (`stubs.c`)**: RAW-phase DSP/optics (`drv_dsp_*`, `drv_fxr_*`, `drv_fx_*`, `drv_look_lens*`,
  `drv_look_optics`, `drv_look_rows`), `core.draw` (`drv_draw_*`), `om5m1.still` (`drv_still_drop`), and `import`
  (`drv_imp_stats`) are not ported on `om5m1/fw1200`. `release/build_release.py` omits `DSP/` and `LENS/` for this
  platform, and `tools/buildcheck.py --no-raw` skips the `om5m2` RAW-phase required-symbol check.

## 5. Building and verification status

Always pass `PLATFORM=om5m1/fw1200` (the default in `Makefile` is `om5m2/fw1100`):

```sh
make PLATFORM=om5m1/fw1200 BUILD=release card
make PLATFORM=om5m1/fw1200 BUILD=debug all
python3 tools/buildcheck.py --no-raw --kind release --map build/core.map build/card/OMKIT/CORE.BIN build/card/OMKIT/MODULES/*.OMM
```

### Verified on camera (`E144` fw 1.2)
- Loader flash (`DCOLYMP/E1449999.BIN`, 24,903,680 B) succeeded on first attempt; camera boots stock without an OMKit card.
- Core-only boot (`enabled = off`): started in 1709 ms, RTC valid, `ready, api 26`, clean `power-off` / `card off` (`waited 0 ms`).
- `W1` spare memory canary intact across reboot (`its marks of the run before found whole`); 589,840 / 2,088,816 B used for grain tiles alongside 247,632 / 874,480 B arena.
- `FILMLOOK` 1.15: 32 presets and cassette images, 11 grain tiles (`GRAIN.IDX` in 69 ms), hot-switching `CINE500.GRN` (768x768) and `CINE250.GRN` (512x512), allocator large-layout mode toggle across strength `0..3`, table-restore hook reinstallation (`hooks put back (1)`), and idle editor sessions of 15.8 s / 13.3 s / 16.5 s without auto-exit.
- `LIVEND` 1.0: consecutive ND32 shots with `32 of 32 frames merged`, no reboot or dropped frames.
- Clean `power-off` -> `card off, core ready, waited 0 ms`, 0 error-level log lines.

### Not yet tested on real hardware
- Heavy-DMA stress for arena and `W1` (Pro Capture, High Res Shot, 4K video, simultaneous Wi-Fi/BLE).
- Full sleep/wake cycle and live USB PTP debug session on hardware (covered in `om-emu` only).
- Clean release build `CORE.BIN` (`133,096` B) was rebuilt from the exact same code after the commit cleanup.
