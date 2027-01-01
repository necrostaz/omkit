# OMKIT.INI: settings reference

`OMKIT\OMKIT.INI` on the memory card holds the settings of `core` and of the modules. This page lists every key `core`
reads (core 1.48), what it does, its default and its range, and the rules of the file itself. The settings of a module
are on that module's page (section 9).

**Build kinds.** `core` is built as a release or as a debug build ([build.md](build.md#35-release-and-debug-builds));
releases and their cards are release builds. The keys, values and sections marked **debug build only** below exist only
in a debug build. A release build does not read them: a key of `[core]` gets the usual warning `config: [core] KEY
unknown`, `log_level = debug` gets `config: log_level = debug is only in a debug build, using info`, and the sections
`[debug]` and `[shoot]` get one line for all their keys - `config: N keys are only in a debug build and are not read (the
first: [debug] enabled)`. Nothing else happens.

## 1. Where the file comes from

- `core` reads `OMKIT\OMKIT.INI` once, at power-on. A change takes effect at the next power-on.
- **A release and the card bundle (`make -C OMKit card`) carry an `OMKIT.INI`**: the sample of section 10 with the
  bundled modules on, so they run from the first start with their default settings. The file is made from the sample
  in `core`'s source by `tools/cardini.py`; its `[modules]` section ends with a comment and the lines
  `CREATPRF = on`, `FILMLOOK = on` (section 4). Every other line is the sample's.
- If there is no such file, `core` writes the sample (section 10) and uses it. If the card cannot be written, the defaults
  are used and the log says so.
- **The sample `core` writes loads no modules.** Its `[modules]` section only says `enabled = on`; a module runs only
  after a line `NAME = on` is added for it (section 4). So deleting the file goes back to the defaults of `core` but
  turns the modules off; copy the release's `OMKIT.INI` back instead to return to the release's defaults.
- Updating OMKit with a newer release replaces `OMKIT.INI` with the release's one: if you changed settings, save your
  file first and make your changes again in the new one, at the matching places (the install guide of the platform,
  for example [platform/om5m2/fw1100/install.md](platform/om5m2/fw1100/install.md#6-updating-omkit)).

The first lines of each power-on in `OMKIT\LOG\CORE.LOG` (after its header line `======== OMKit core ...`) say which case it
was:

| Log line | Meaning |
|---|---|
| `config OMKIT.INI` | the file was read |
| `config: no OMKIT.INI, template written, defaults used` | there was none; the sample is now on the card |
| `config: no OMKIT.INI and cannot write template, defaults used` | there was none and the card could not be written, or it is there, is not empty and does not open (it is not written over) |

`core` can set the switches of `[modules]`, and the settings modules list for the menu ([modules.md](modules.md) 1.3),
itself, for the next start (the service `core.modules`, [sdk.md](sdk.md) 4.14d). It writes `1` or `0` and spaces over the old word: the file keeps its length, its comments and everything else,
and is rewritten in place. The new text goes to a journal first, `OMKIT\STORE\OMKIT.SAV`. If the power goes during a
save, the next start finishes it from the journal before reading the file (`config: a save of OMKIT.INI was cut short;
finished from the journal`); if the journal was not complete yet, `OMKIT.INI` is still as it was. A file changed on a
computer since then stays as it is, unless it is exactly what an interrupted save could have left. The log has `config:
OMKIT.INI saved in N ms` for each save (`saved at the power-off in N ms` for the last one), or `config: OMKIT.INI not
saved: REASON`. A save that fails is tried up to three times, then once more after each later change and at the
power-off. The journal may be deleted; `core` makes it again at the next save.

## 2. File rules

| Rule | Detail |
|---|---|
| Encoding | plain ASCII; a UTF-8 byte order mark at the start is skipped. Lines end in CR LF or LF |
| Size | at most 8192 bytes are read; the rest is ignored with the warning `config: OMKIT.INI longer than 8192 bytes, the rest is ignored` |
| Entries | at most 128 `key = value` lines in the whole file; further ones are counted as lines not understood |
| Sections | `[name]` on a line of its own; spaces inside the brackets around the name are ignored. A key belongs to the last section above it; a key above every section belongs to none and is never read. A section may appear more than once |
| Keys | `key = value`; spaces around the key and the value are trimmed. Keys and section names are case-insensitive |
| Comments | a line whose first non-space character is `;` or `#`. There are **no comments at the end of a line**: `log = on ; text` gives the value `on ; text`, which is not understood (the default is taken) |
| Repeats | the last value of a key wins |
| Empty value | `key =` is present with an empty value: a number or switch takes its default; a text key gets the empty text |
| Bad lines | a line that is neither a comment, a section nor `key = value` is skipped; the log says `config: N lines not understood, first at line L` |

### 2.1. Value types

| Type | Accepted | Anything else |
|---|---|---|
| switch | `on`, `yes`, `true`, `1` and `off`, `no`, `false`, `0`, any case | the key's default |
| number | decimal, or hexadecimal with `0x`; an optional `-` | the key's default |
| size | a decimal number of bytes, optionally followed by `K` (x 1024) or `M` (x 1048576), any case: `256K`, `1M`, `65536` | a warning in the log; see the key |
| text | as written, trimmed | - |

## 3. `[core]`

| Key | Type | Default | Range | Effect |
|---|---|---|---|---|
| `log` | switch | `on` | | `off` - nothing is logged and no log file is written. The log `OMKIT\LOG\CORE.LOG` holds the power-ons one after another, each from a header line; `core` never removes it - delete it on a computer when it gets too long. (`run_logs`, a file per power-on, is gone; the key is ignored) |
| `log_level` | text | `info` | `error`, `warn`, `info`, `off`; `debug` - debug build only | how much detail goes to the log. `info`: start, modules, what the user chose, power states, warnings and errors - a few lines a session; `debug` adds the lines that repeat with use (one per picture, per dial step, per second in an editor; counters) and also writes a few boot lines to the card at once, so a crash during start leaves a trace. An unknown value: `info`, with the warning `config: log_level '...' unknown, using info` |
| `fw_heap` | switch | `off` | | `on` - when the module memory (the arena) is full, small module buffers may come from the camera's firmware heap, up to `fw_heap_limit` in total. The heap is shared with shooting and the menus: turn it on only if a module reports that it is out of memory. Needs `fw_heap_limit`, otherwise it stays off with a warning. Code and resources never go there, and `core` always leaves at least a quarter of each heap class to the camera |
| `fw_heap_limit` | size | `256K` in the sample, none without it | | the most the modules may take from the firmware heap. Not a size: a warning, and `fw_heap` stays off |
| `core_events` | switch | `on` | | **debug build only** (a release build always waits on the event flag). How the `core` task waits between its passes: `on` - on an event flag that the power-off and sleep hooks set, so it reacts at once; `off` - a plain 250 ms sleep. A diagnostic switch |
| `power_rescue` | switch | `on` | | **debug build only** (a release build keeps card writes off while the lever is off and does nothing else). Not in the sample. When the power lever is off but the camera does not switch off because it is stuck in a half-press or a transition (the shutter released, nothing being written, 8 s), `core` saves the log and the stores once and asks the firmware for its own power-off with a restart; the camera then starts with the lever off and switches off. If that power-off does not begin, the watchdog resets the camera. `off` - the camera stays on until the battery is taken out. Whatever this key, `core` writes nothing to the card while the lever is off and the camera still runs |
| `dsp_service` | switch | `on` | | Not in the sample. The image engine service of core: programs of our own on the camera's image engine (the effects in RAW, section 6). It is started at power-on when `[optics] effects` is on (a debug build: at every start); it prepares its mailbox and its safe program and changes nothing in the firmware until a program is posted. `off` - not started: no effects in RAW |

The `[core]` keys below are **diagnostics, debug build only**, not in the sample:

| Key | Type | Default | Range | Effect |
|---|---|---|---|---|
| `taskdump` | switch | `on` | | the task dump: when a power-off or sleep does not happen, or the camera stays in a state that normally lasts a moment, `core` writes the state of every firmware task to the log (at most 8 dumps a power-on). It writes nothing without such a trigger |
| `taskdump_every` | number, seconds | `0` (off) | 0..3600 | also a dump every N seconds (at least every 10 s) |
| `taskdump_base` | number, seconds | `0` (off) | 0..3600 | also one dump N seconds after power-on, for comparison |
| `taskdump_stuck` | number, seconds | `6` | 0..600 (0 off) | how long the camera may stay in a passing state before it counts as stuck |
| `fw_cache_inv` | switch | `off` | | for the camera's hooks of the picture mode screen: use the firmware's own cache invalidation `0x608442e6` instead of the default way (reading). Unsafe: it also discards the CPU's bus buffer ([memory.md, section 6](platform/om5m2/memory.md#6-rules-for-core-and-modules)); leave it off |

A number out of range is replaced by the default, with the warning `config: [core] KEY = N out of 0..MAX, using DEF`. A
key in `[core]` that `core` does not know gets the warning `config: [core] KEY unknown` (a typo shows up this way).

## 4. `[modules]`

| Key | Type | Default | Effect |
|---|---|---|---|
| `enabled` | switch | `on` | `off` - no module is loaded at all |
| `NAME` | switch | (none) | `NAME = on` loads the module `OMKIT\MODULES\NAME.OMM`; `off` or no line - it is not loaded |

- The order of the `NAME` lines is the load order.
- A module name is 1-8 characters `A-Z 0-9 _`. At most 16 modules.
- `core` keeps some names for its own folders, INI sections and store: `CORE`, `MODULES`, `EXT`, `LOG`, `STORE`, `GRAIN`, `LENS`, `DSP`, `FX`, `OPTICS`, `DEBUG`, `SHOOT`, `OMKIT`. A module with such a
  name is not loaded, whatever its file: `module NAME: the name is core's (its folder, INI section or store), not
  loaded`. The other modules load as usual.
- A value other than a switch value gets the warning `config: [modules] NAME = value, expected on or off`, and the module
  is not loaded.
- A module that is listed but has no file: `module NAME: no file MODULES\NAME.OMM`.

Both bundled modules, as in the `OMKIT.INI` of a release and of the card bundle:

```ini
[modules]
enabled = on
CREATPRF = on
FILMLOOK = on
```

### 4.1. `[extensions]`

| Key | Type | Default | Effect |
|---|---|---|---|
| `NAME` | switch or `always` | (none) | `NAME = on` loads the platform extension `OMKIT\EXT\NAME.OMX` (docs/extensions.md); `always` - also with `[modules] enabled = off`; `off` or no line - it is not loaded |

- The order of the lines is the load order. At most 4. Extensions load once, before the first module.
- `[modules] enabled = off` turns the extensions off too, except one with `NAME = always`.
- An extension's name follows the module rules above and shares their name space: a config section `[NAME]` (with
  `memory`, section 8), a store, a folder `OMKIT\NAME`. A module of the same name is refused.
- A value other than a switch value or `always` gets the warning `config: [extensions] NAME = value, expected on, off or
  always`.

## 5. `[grain]`

The grain of the film look's stills. `core` owns the grain; a look module (FILMLOOK) lets the user choose a tile and a
strength per preset ([modules/filmlook/grain.md](modules/filmlook/grain.md)). These keys are read only when a look module
takes the grain service at power-on - for FILMLOOK, when its grain is on and `OMKIT\GRAIN\` holds at least one valid tile.

| Key | Type | Default | Range | Effect |
|---|---|---|---|---|
| `mask` | text | `film` | `film`, `flat`, `off` | how the grain's strength follows the tone of the picture: `film` - weaker in the shadows and highlights, as on film (about half of the mid-tone grain in the deep shadows, a little more in the highlights); `flat` - the same in every tone; `off` - the same in every tone by an older route of the camera, the fallback if `film` or `flat` give trouble (stills by that route get no Bloom, Halation or lens, section 6). An unknown value: `film`, with a warning |
| `chroma` | number | `0` | 0..1024 | colour grain: noise in the colour of colour presets, weighted like the grain. 0 - none. Never on a black-and-white preset (the rule: [formats/isp.md](formats/isp.md#51-black-and-white-blocks)). At 100 the colour deviation is about 4 levels. There is no menu item for it |

The keys below are **diagnostics, debug build only**, not in the sample (a release build takes `film` for `mask =
step` or `list`, with a warning, and does not read the others):

| Key | Type | Default | Range | Effect |
|---|---|---|---|---|
| `mask` values `step`, `list` | | | | `step` - no grain below the middle grey, full grain above it (a test of the mask); `list` - the mask route without the grain blend: stills have no grain |
| `mask_test` | text | empty | a list of up to 8 of `off`, `list`, `flat`, `step`, `film`, `chroma`, separated by commas or spaces | a test over power-ons: one level a power-on, each must pass `mask_jobs` grain stills; a power-on that ends without a power-off after a level was armed (a reset of the camera) is recorded against that level. The state is kept on the card (store `GRAIN`) and reported in the log; after the list the camera uses `mask` |
| `mask_jobs` | number | `4` | 1..64 | grain stills a level of `mask_test` must pass |
| `mask_run` | number | `1` | | a run number of `mask_test`: another number starts the list again |
| `chroma_test` | number | `100` | 0..1024 | the colour grain of the `chroma` level of `mask_test` |
| `level_test` | number | `0` | 0..3 | a test of the grain stills without choosing a strength in the camera: a preset with a tile and the strength Off gets this strength (1 Low, 2 Med, 3 High) on its stills; the grain item still shows Off. 0 - none |

A number out of range is replaced by the default with the warning `grain: KEY = N out of LO..HI, DEF taken`. How the mask
and the colour grain work in the camera: [platform/om5m2/grain.md](platform/om5m2/grain.md).

## 6. `[optics]`

Bloom, Halation and the lens on the stills of the film look: the glow of a diffusion filter, the red halo of film around
lamps and the light of an old or a special lens (monocle, kolosov, soft, pinhole, zone plate, sieve). `core` makes them
from the still's RAW on the camera's image engine, before the camera develops it; a look module (FILMLOOK) lets the user
choose them per preset - the rows Bloom and Halation in the look's column, 0 (off) to 5, and the lens item
([modules/filmlook/optics.md](modules/filmlook/optics.md)). **They are on by default, and every preset starts with
Bloom, Halation and the lens off**: the stills do not change until a preset's row or lens is set. The section is read at
power-on.

| Key | Type | Default | Effect |
|---|---|---|---|
| `effects` | switch | `on` | `off` - no Bloom, Halation or lens at all: nothing is started (not the image engine service either), and the look's column has neither the Bloom and Halation rows nor the lens item. `on` takes effect only when a module owns the film look (FILMLOOK) |
| `lens` | switch | `on` | `off` - no lens: the lens tables are not read and the look's column has no lens item; Bloom and Halation stay |

**Only with the film look.** The effects are set up when a module takes the film look (FILMLOOK, at its start): the
programs, the lens tables, the image engine service, the spare memory and the hooks of the stills' jobs. Without such
a module (FILMLOOK not loaded, `FILMLOOK = off`, or its start failed) none of them is started and the firmware is not
changed for them; `effects = on` then does nothing, with one line `fx: effects in RAW not set up: no module owns the
look ([optics] effects alone does nothing)`.

Everything else about them is fixed in `core` (the field-tested settings). **The keys of the CPU's optics layer of
0.2.0** (`layer`, `bloom_*`, `halation_*`, `emission`, `day_*`, `white`, `jobs` and the others, and the sections
`[optics.A]`..`[optics.F]`) are no longer read: an `OMKIT.INI` that still has them gets one line for all of them,
`config: N keys of the optics layer are no longer read (the first: [optics] KEY); [optics] has effects and lens alone`,
and the effects are made as by default.

**What they need on the card.** The programs of the image engine in `OMKIT\DSP` and the lens tables in `OMKIT\LENS`; a
release and the card bundle carry them all:

| Files | What | Without them |
|---|---|---|
| `FXK.DSP`, `FXC.DSP`, `FXM.DSP` | the frame's cells, the copy of the RAW and the mix | no effects at all: one warning at power-on, `fx: effects in RAW off: their programs (OMKIT\DSP) not on the card or not loaded` |
| `FXD.DSP`, `FXG.DSP`, `FXU.DSP` | Bloom's and Halation's layers | no Bloom and no Halation (`Bloom not loaded`, `Halation not loaded` in the start line) |
| `FXP.DSP` | Halation's source | no Halation |
| `FXW.DSP`, `FXH.DSP`, `FXL.DSP`, `FXA.DSP`, `FXGM.DSP`, `FXO.DSP`, `FXB.DSP` | the lens: its halo, its kernel, its levels and ring on the small picture, the kernel of a variant without one | the first three: no lens - a still that asks for one goes without it, with ` RAWFX=32` and a warning at power-on; the last four: no variant that needs them |
| `OMKIT\LENS\<TYPE>.LNS` | a lens type's table (`MONOCLE`, `KOLOSOV`, `SOFT`, `PINHOLE`, `ZONEPL`, `SIEVE`): its variants' records of mode raw | that type is not offered; a variant without its record is offered but its stills go without the lens (a warning at power-on) |

A program that is on the card but fails its checks is named in a warning (`dsp: FILE: ...`, `fx: FILE not loaded`).

**Which stills.** The JPEG of a still made of one frame (not of a mode that merges several frames) taken with the look, while the
preset has Bloom, Halation or a lens. Of a RAW+JPEG press the JPEG gets them; the ORF stays the camera's RAW, and its
preview is the camera's own. A RAW alone gets nothing. Stills with grain taken with `[grain] mask = off` get nothing
either (section 5). Such a still takes longer to save: the camera waits for the effects (the log gives each still's time).

**Memory.** For each such still `core` leases a block of the camera's image work memory (tens of MB: a copy of the RAW
and the effects' work) from before the first development to the end of the last and gives it back; the RAW in the camera's memory and the RAW file are never
changed. When the camera's memory has no room for the lease (a long burst of RAW+JPEG filling its buffer), that still
goes without the effects, with a warning.

**The log.** At power-on: `fx: effects in RAW: Bloom, Halation, lens on (N variants); the look's strengths`, the lens
types read (`lens: TYPE: N of 4 variants on the mosaic ...`) and, on a change of the look's lens, `fx: lens TYPE
VARIANT on the stills (the phase raw)` or `fx: lens none`. Each still with an effect: `fx: still: Bloom B, Halation H, lens NAME; T ms`. A still that went
without them, or without a part of them, gets a warning that says why: `fx: a still without effects: REASON`, `fx:
STAGE left out: REASON`, `fx: lens: REASON`, `fx: a stage failed (STAGES): REASON`.

## 7. `[debug]` (debug build only)

The debug service of `core` 1.40 for developers: a log in RAM that survives a reset, read over USB in the MTP mode,
optionally no card writes by `core` and file updates over USB. **Off by default**, not in the sample and not in a
release's `OMKIT.INI`. With `enabled = on`, anyone who connects the camera by USB can read its RAM and the files of the
`OMKIT` and `DCIM` folders; with `write = on` also replace the files of `OMKIT` and add RAW files to `DCIM`. The keys (`enabled`, `card_writes`,
`write`, `ring_level`, `tasks`, `window_ms`, `window_every`, `stuck_ms`, `stuck_mem`, `restart_mtp`, `session_mtp`), the security notes and the computer's tool:
[debug.md](debug.md). An unknown key in `[debug]` gets the warning `config: [debug] KEY unknown`.

The read-only probes of a still's memory for the effects' pipeline (debug build only, off by default): `fx_probe = read`
logs, for every still of the look on the mask route, the image work heap's state and list and the RAW descriptor - at the
job's creation and, with `fx_before = on`, at a step of its own before the mask's development; `fx_nodes` (1..16, `16`) - the heap's nodes read at most, `fx_idle_ms`
(`5000`, `0` - never) - the heap's state in the log while no still is made. Lines `fx: ...`; not with `mem_probe` on. While the probe is on, the effects in RAW are off.
`fx_lease` (`0` - none; up to `8M`, with `fx_before = on`) - the lease probe: at the step before the mask's development
the JPEG's job of a plain still takes a block of that size from the image work heap without a wait and gives it back at
once (`fx: job N lease ...`: the address, the heap's free blocks before, with it and after, both calls' times). It is
taken only when the allocator is in its mode with its reserve, the heap is the one known, neither of its locks is held,
and the heap keeps after it what the still's own buffers and the playback take later.

The RAW phase of the effects' pipeline (section 6), its modes and settings (debug build only; not with `fx_probe` or
`mem_probe` on): the JPEG's job of a plain still of the look gets a step before its first development and one after its last. The first
leases a block of the image work heap (under the same conditions as `fx_lease`), runs the phase's stages into a copy of
the still's RAW there and gives the developments the copy for their input; the second gives the input and the lease
back (the job's end does it too, if that step did not run). The RAW file is never written. `fx_raw` - the mode;
without the key `effects` when `[optics] effects` is on (as a release build), else `off`. Without the key the phase
waits for the look's owner, as in a release build; with `fx_raw` given (or with `fx_probe` or `mem_probe` on) it is
set up at power-on, with the spare memory, whatever the modules. `fx_raw = lease` - a lease
alone of `fx_hold` bytes (default the copy's size, about 32.8 MB), held through the developments; `copy` - the image
engine copies the RAW into the lease (the program `OMKIT\DSP\FXC.DSP`) and the developments read the copy (`fx_swap =
off`: the copy is made but not given to them); `mark` - the copy and a band of 16 rows across its middle raised, so the
JPEG shows it and the RAW file does not; `cells` - the sums of the RAW's 4 x 4 cells per colour of the mosaic by the
engine (the program `OMKIT\DSP\FXK.DSP`), no copy; `effects` - Bloom and Halation in linear light on the engine: the
cells, each layer (`FXD.DSP`, `FXG.DSP`, `FXU.DSP`: a source above a threshold in the frame's white-balanced light,
blurred on grids of 16 x 16 pixels and coarser, added into the small picture), the mix into the copy (`FXM.DSP`, with
`FXC.DSP` for the rows outside the picture). Bloom's spread is a sum of gaussians on three levels of a pyramid (its long
tail), Halation's a ring around the frame's red light (red lamps and neon give the strongest halo; below); Bloom's
strength sets both its amount and its size, Halation's its amount (the ring keeps one size). On black-and-white colour
tables Halation's colour is neutral. The strengths
are the look's optics rows (0..5, those the still was made with); a strength 0 runs no layer, both 0 and no lens no
phase. It takes the stills of the look without grain by the plain route. The layers' settings over their defaults: `fx_bloom` = threshold, ceiling (permille
of the range white - black), knee margin (codes), emission 0..15, sigmas of the pyramid's levels 1 and 2 (pixels),
their weights (permille) - default `120, 350, 256, 4, 500, 1200, 350, 200`; `fx_bloom_sigma` - the sigma of level 0 for
strengths 1..5 (pixels, default `90, 100, 110, 122, 135`); `fx_bloom_gain` - the gains of strengths 1..5 in 1/10000
(default `1395, 3433, 5230, 7083, 8871`); `fx_black` (`auto`, the default - the
frame's own black level per colour, which the firmware keeps for the still and writes into the RAW file's maker notes,
`256` when it does not look like one; or a number: that black for all colours), `fx_white` (`4095`); `fx_mark = on` - the debug band too;
`fx_wait_ms` (1..300, default `300`) - how long the phase awaits each answer of the engine: below the time a request
takes it probes the timeout (the request left pending, the lease kept until the engine answers), with a warning.
`fx_fail` (`cells`, `lensk`, `lensl`, `bloom`, `halation`, `mix`; empty - none) - that stage refused at its start on
every still, with a warning: a probe of how a still goes on without it (the flag `RAWFX=30`, the rest of the
effects as the plan allows; without the lens's layer the still goes without the lens).
Halation (Halation II; the first version, a ring of two gaussians of the red with its keys `fx_halation`,
`fx_halation_sigma`, `fx_halation_gain` and `fx_halation_model`, is gone - those keys are now unknown): its source the
red of the cells as the RAW gives them, before the lens (right after the cells, in its own 0.56 MB of the lease, 8 blocks more), its
headroom above white kept, a compact light weighed up (a lamp of a few pixels gets a visible halo, the edge of a large
window no more than its own light), a warm core inside the ring and a soft ceiling per colour; it needs
`OMKIT\DSP\FXP.DSP` next to Bloom's programs (without it no Halation: `NO PROGRAM (FXP.DSP)` in the log). Its settings:
`fx_halo2` = threshold, knee margin, emission, the ring's inner sigma and depth (permille), the weight's sigma (pixels),
its reference (permille of a clipped cell's emission), its most (1..64; 1 - no weight) - default `600, 256, 8, 500,
250, 64, 300, 32`; `fx_halo2_sigma` (default `36, 36, 36, 36, 36`), `fx_halo2_gain` (default `412, 644, 925, 1265,
1710`); `fx_halo2_ring`, `fx_halo2_core` - the ring's and the core's colour R, G, B (permille, default `1000, 280, 100`
and `250, 200, 90`); `fx_halo2_cap` - each colour's ceiling (permille of white, default `120, 84, 48`). Each still logs
`fx: raw R job N halation II source: T us` (the source's part, after the cells). Each still's first step logs the frame's black level per colour (`fx: raw R job N
black R Gr Gb B ...`) whatever the setting.
The lens on the mosaic with `fx_raw = effects` (debug build only): `fx_lens = off | on | kernel | layer` (without the
key `[optics] lens`'s `on` or `off`) - the lens's kernel on the RAW (`OMKIT\DSP\FXH.DSP`, `FXL.DSP`: the lateral colour, the softness and the light
the lens keeps, into the copy, before the layers) and its layer (`FXW.DSP` with Bloom's programs: the halo on the small
picture, before Bloom and Halation, which then take the light after the lens), both or one alone (a probe: one alone is
not the lens's light). The variants are the records of mode raw in the lens tables `OMKIT\LENS\<TYPE>.LNS` (the
small picture's width, 1312); the still takes the variant the look's lens item chooses, or `fx_lens_set =
<type>,<variant 1..4>` (for example `monocle,1`) for every still - a set that is not on the card (its table missing)
refuses every still's lens, as a preset's lens whose table is gone (a warning, the flag ` RAWFX=32`); black-and-white
colour tables take the variant's black-and-white tables (no lateral colour). Lines `fx: lens ...` and, per still, `fx: raw R job N lens: ...`.
`fx_plain = on` - in the probes' modes the stills of the look with no grain take the firmware's plain route (no mask's
development) with the phase. `fx_dump` (0..8, `0`) - the first N stills' bands are written to `OMKIT\FX\FXnnnnnn.BIN`:
`fx_dump_rows` rows (2..64, `8`) of the copy at a quarter, the middle and three quarters of the picture, and the cells'
rows under them in the small pictures, copied into memory before the lease's return and written to the card later, when
the camera does not use it (a header of 640 bytes - its second part Halation II's settings and whether M0's right edge was filled - then the bands); `fx_lines` - rows a request of the engine. Lines
`fx: raw ...`. `fx_trace = on` - a debug line at each step of the phase (`fx: W`, `fx: R`, `fx: F`) and before and
after each request of the engine, in the log at once: the RAM log outlives a reset, so a still that stops the camera
shows the step it stopped at.

The memory probe (debug build only, off by default): `mem_probe = read` (page hashes; the pages that change are logged)
or `sample` (a value of each word's address written, the pages not as written are logged) over `mem_probe_lo` ..
`mem_probe_hi` - whole 4 KB pages inside a window the platform allows (default: its first window whole), `mem_probe_pages`
(1..256, `16`) a chunk every 250 ms at most. Lines `mem probe: ...`. The range is kept out of `core`'s spare memory for
that run: a probe of the spare region leaves it to the probe, and its users (the grain's tile) go without it or to the
arena. `spare = off` (debug build only) leaves the platform's spare memory alone for the run altogether, so a
probe of something else meets no unknown of it.

## 8. Keys `core` reads in every module's section

A module's section is named after the module: `[CREATPRF]`, `[FILMLOOK]`. Besides the module's own keys, `core` reads two
kinds of keys there for every module:

| Key | Type | Default | Effect |
|---|---|---|---|
| `memory` | size | no limit | the most memory the module may hold (its image, data, resources, store and allocations). Not a size: `config: [NAME] memory is not a size, no limit` |
| `event_<event>` | `off` or a number | the module's own | `off` disables the module's handlers of that event; a number replaces their priority (higher runs first). Event names: [sdk.md](sdk.md). Anything else: a warning, the module's own priority stays |

These are for developers and troubleshooting; the bundled modules need neither.

## 9. Module settings

| Section | Module | Keys |
|---|---|---|
| `[FILMLOOK]` | film looks in a picture mode slot | `slot`, `name`, `presets`, `scope`, `art`, `save_preset_edits`, `grain`, `grain_tile`, `optics`, `lens`, `lens_default`, `favorites` (lowered below the favourites kept, it removes the last ones added at power-on), `exif`: [modules/filmlook/README.md](modules/filmlook/README.md#5-settings) |
| `[CREATPRF]` | colour and monochrome profiles | `pictures`, `mono_filters`: [modules/creatprf/README.md](modules/creatprf/README.md#4-settings) |
| `[LIVEND]` | Live ND32 and ND64 | `max`, `merge`, `log` (debug build only): [modules/livend/README.md](modules/livend/README.md#3-settings) |
| `[HELLO]` | the example module for developers | `greeting`, `hide`, `fail`: [modules/hello/README.md](modules/hello/README.md) |

## 10. The sample `core` writes

```ini
; OMKit settings. Lines starting with ; or # are comments.
; The file is read when the camera is switched on. Delete it, and core will create this sample again.

[core]
; on | off - whether to write the log OMKIT\LOG\CORE.LOG on the card
log = on
; error | warn | info - how much detail (debug - in a debug build of core only)
log_level = info
; on - if the arena runs out of space, take small module buffers (up to 16K) from the firmware heap.
; Requires fw_heap_limit. The heap is shared with shooting: enable only if the arena is too small for modules
fw_heap = off
fw_heap_limit = 256K

[grain]
; the grain of the film look's stills (a look module such as FILMLOOK picks the tile and the strength).
; film - weaker in the shadows and highlights, as on film; flat - the same in every tone;
; off - the same in every tone by the older route (the fallback if film or flat fail)
mask = film
; colour grain on colour presets, 0..1024 (0 - none; never on black and white presets)
chroma = 0

[optics]
; Bloom, Halation and the lens of the film look's stills, made from the RAW before its development.
; Their strengths are the preset's Bloom and Halation rows and its lens item. off - none of them
effects = on
; off - no lens (Bloom and Halation stay)
lens = on

[modules]
; off - do not load any modules
enabled = on
; NAME = on | off: module from the file OMKIT\MODULES\NAME.OMM, its files are in the folder OMKIT\NAME.
; Line order is load order. Module settings are in its own section [NAME]
; for example: CREATPRF = on
```

(The sample is the same in both build kinds.)

In the `OMKIT.INI` of a release and of the card bundle, the `[modules]` section goes on with the bundled modules, in
the order of `RELEASE_MODULES` in `OMKit/Makefile` (the load order):

```ini
; ON: the bundled modules of this OMKit card (the example above is only a comment; without this file, core writes its sample, which loads none)
CREATPRF = on
FILMLOOK = on
```

## 11. A complete example

Both bundled modules, the film look in the place of i-Enhance, a little colour grain, a log with warnings and errors
only:

```ini
[core]
log = on
log_level = warn

[grain]
mask = film
chroma = 60

[modules]
enabled = on
CREATPRF = on
FILMLOOK = on

[CREATPRF]
mono_filters = alternative

[FILMLOOK]
slot = ienhance
name = Film Look
grain_tile = CLASS400
```

## 12. `[shoot]`: the test scenario (debug build only)

A series of pictures without the user, for testing presets: `core` presses the shutter button itself - by the button's
own path in the camera, half-press first, then the full press - and before each step chooses a preset the way the user
chooses it in the picture mode screen, so the module that owns it (FILMLOOK, CREATPRF) applies it as usual. The camera's
own settings (exposure mode, focus, quality, ISO) stay as set on the camera. Not in the sample: a test tool, off unless
asked for. The camera does not take pictures while it is connected to a computer for data (Storage, MTP): every start
first waits until the camera is in its shooting state (the cable out, or the USB choice that only charges), up to
`arm_wait`, and the start's delay counts from then.

| Key | Type | Default | Range | Effect |
|---|---|---|---|---|
| `run` | text | `off` | `off`, `boot` | `boot` - the scenario starts once after the modules have loaded (at every power-on) |
| `start_delay` | number | `5000` | 0..600000 | milliseconds from the moment the camera shoots (2 s in its shooting state) to the first step |
| `arm_wait` | number | `600000` | 1000..86400000 | the longest wait for the camera to shoot after the start (a cable in the MTP mode, a menu open); then the scenario ends without a picture |
| `steps` | text | empty | up to 16 steps separated by commas | the presets in order: `look:N` - entry N (from 1) of the film look, `look:NAME` - the entry of that name (as the picture mode screen shows it), `prof:cN` / `prof:mN` - colour or monochrome profile N, `stock` - the camera's own picture mode (the look and the profiles off), `keep` - no change, `ui:NAME` - the ui script `OMKIT\UI\NAME.TXT` (12.3). Empty: one step without a change. An unknown step stops the scenario before the first picture, with an error in the log |
| `shots` | number | `1` | 1..20 | pictures per step (200 in a scenario at most) |
| `interval` | number | `3000` | 500..3600000 | milliseconds between two pictures, from the end of the one before |
| `settle` | number | `1500` | 0..60000 | milliseconds after a change of preset before the next picture |
| `trigger` | text | `keys` | `keys`, `wifi` | `keys` - the shutter button's own path; `wifi` - the events the camera's Wi-Fi remote control sends (for comparison) |
| `half` | number | `1500` | 100..10000 | the longest wait for the half-press (focus); without it the full press follows anyway |
| `hold` | number | `150` | 50..2000 | milliseconds the full press is held |
| `write` | number | `20000` | 2000..120000 | the longest wait for a picture to be made and the camera idle again; three pictures in a row not seen made stop the scenario |

A number out of range is taken at the nearest end. Every press is released on every way out - the end, a time limit,
power-off or sleep, a stop. A half-press the camera still shows 3 s after the release gets one more press and release
(`half-press state for ... a press and a release sent`). A half-press of the scenario that the camera drops while it is
held (seen once after the USB choice "charge only") is pressed again, at most twice a picture (`the half-press is gone
from the key image ... pressed again`); the full press follows only once the camera shows the half-press again. A `ui:`
step begins only once the camera is out of a half-press or a transition, at most 10 s later; then the scenario fails. The log
has a line per step and per picture and the result: `shoot: done: N of M pictures made`. A power-off or sleep does not
end the scenario: the camera begins a power-off also when the USB cable is taken out in the MTP mode, and cancels it
because the power lever is on. The scenario releases the keys, waits until the camera shoots again and goes on; a
picture that was under way is taken again.

### 12.1. One scenario at the next power-on: `OMKIT\SHOOT.RUN`

A file `SHOOT.RUN` in the `OMKIT` folder holds `[shoot]` keys for one start: at the next power-on `core` reads it after
`OMKIT.INI` (its keys win over those of `[shoot]`), **removes it from the card** and then starts the scenario as `run =
boot` would. Removed first, the file runs at most once, even if the scenario brings the camera down. Lines of another
section are not used (`shoot: one-shot scenario from SHOOT.RUN (removed from the card), lines not understood in it`);
a file over 1 KB is not used at all. If the file cannot be removed, the scenario does not run (error in the log). The
debug tool writes this file for a test session (`omkdebug.py session --scenario ... --restart`, [debug.md](debug.md)):

```ini
[shoot]
steps = look:Kodak Portra 400, stock
shots = 1
```

### 12.2. Without hands: `hands_free = on` in `SHOOT.RUN`

Two keys are taken **only from `SHOOT.RUN`** (in `OMKIT.INI` they are ignored, with a warning in the log):

| Key | Type | Default | Effect |
|---|---|---|---|
| `hands_free` | on/off | `off` | the scenario runs with the USB cable left in, as if "charge only" had been chosen; a restart at its end |
| `session` | text | empty | a name the computer gives the run (up to 16 characters), written back in the result |

With `hands_free = on`, for that one start:

- **USB is held as charge only.** Early in the start, before the modules, `core` places a hook on the camera's use of
  its USB choice: whatever the choice - the USB dialog's item, or the camera's USB mode setting - the camera takes
  "charge only": it shoots and does not connect to the computer. If the camera shows its USB dialog, `core` presses OK
  and the hook turns the item into "charge only". The camera's settings are not changed.
- **At the end** - the scenario done, failed, stopped or out of time, or the camera's application stuck (30 s after its
  task dump, `[core] taskdump`) - `core` writes the result to `OMKIT\SHOOT.END`, lets USB go and restarts
  the camera: an ordinary power-off for a reboot (the settings saved, the card unmounted) with a wake-up alarm of one
  second, started by a task of the firmware other than the camera's application, so that it works also while the
  application hangs. The restart waits up to 5 s while the camera is in a half-press or a transition (the camera does
  not begin a power-off there). If that power-off does not begin or stops half way, the watchdog resets the camera
  (nothing more is saved).
- **The next start** connects to the computer in the MTP mode: with the camera's USB mode set to MTP by itself; with
  the USB dialog, `core` answers it once with MTP (`SHOOT.END` asks for it, and `core` takes the request off before it
  answers).
- If the camera has connected to the computer before `core` could hold USB (its USB mode set to MTP or Storage: the
  camera chooses at the card's mount, about when `core` starts), the scenario ends at once, the result says so and the
  camera stays connected. **For a session without hands, leave the camera's USB mode at asking (the dialog).**

`OMKIT\SHOOT.END` has a fixed length of 256 bytes (it is rewritten in place) and `key=value` lines: `session`, `run` (the
power-on that ran the scenario), `build`, `result` (`done`, `failed`, `stopped`), `why`, `taken`, `total`, `failed`,
`usb_hook` (how many USB choices the hook changed), `connect` (`mtp` - the next start answers the dialog with MTP; `none`).
It is written also with `[debug] card_writes = off`: like the removal of `SHOOT.RUN`, it is the computer's request.
`omkdebug.py session --hands-free` writes `SHOOT.RUN` with these keys and reads the result ([debug.md](debug.md#6-a-test-session)).

### 12.3. Ui scripts: `ui:NAME`

A step `ui:NAME` (NAME: 1..8 letters, digits or `_`) runs the script `OMKIT\UI\NAME.TXT` instead of taking `shots`
pictures: the keys of the picture mode screen and both dials, pressed by their own paths (as a user would), checks of
what the screen shows, and pictures where the script asks for them. The script is read and checked whole when the
scenario starts: a line not understood stops the scenario before its first step, with the file and the line in the log.
A check not met ends the scenario as failed (the log says what was wanted and what was there), so that the script does
not press on into a screen it does not know; a power-off or sleep during a script ends it too. Every press is released
on every way out.

One action a line; `;` starts a comment; numbers are decimal or `0x` hex; at most 6 KB a file, 64 characters a line, 192
actions in a scenario. The 64 characters hold for comment lines too: a longer line of any kind rejects the whole
scenario before its first step.

| Action | Effect |
|---|---|
| `press KEY [ms]` | KEY pressed for 150 ms and released, then a pause of ms (1500); KEY: `ok`, `info`, `menu`, `play`, `up`, `down`, `left`, `right` (`play`: the playback button) |
| `hold KEY ms [ms2]` | KEY held for ms (a long OK: 2500), released, then ms2 (2000) |
| `dial main\|sub N [ms]` | N detents (-8..8) of the front (`main`) or rear (`sub`) dial, 400 ms apart, then ms (1500) |
| `wait ms` | a pause |
| `expect item ID` | the item under the cursor of the picture mode screen is ID (its setting 2148; the film look's own rows by their numbers) |
| `expect entry N` | the film look's entry (from 1) is N |
| `expect set ID V` | the setting ID's working value is V |
| `find item ID KEY most` | KEY pressed (1.5 s apart) until the item under the cursor is ID, at most `most` presses |
| `find set ID V DIAL most` | one detent of DIAL (`main`, `sub`; `most` below 0: backwards) at a time until the setting ID is V, at most \|most\| |
| `expect gui V` | the camera's screen is V: its screen group times 256 plus the screen in the group, as the log line of `log` shows it (`0x0101` - say - the shooting screen; read the values off the log of a run) |
| `await gui V ms` | the screen read every 100 ms until it is V, at most ms (100..60000): for a screen that comes when the camera has done its work, such as a picture developed in the playback |
| `peek ADDR` | a word of the camera's memory into the log |
| `log TAG` | a line with TAG, the item under the cursor, the entry, the picture mode (setting 111) and the screen (`gui 0x....`) |
| `shot` | a picture as the scenario takes them (the camera idle in its shooting screen), then the next action after 1.5 s |

Each action has a line in the log (`shoot: ui NAME:LINE ...`, a key with the camera's answer, 0 - taken). A picture
needs the shooting screen: close the picture mode screen (`press ok`) before `shot`.

```
; OMKIT\UI\WALK.TXT: to the look's item, the next preset, a picture
press ok
press ok 2000
find item 5029 down 10
dial sub 1 2500
expect entry 2
press ok 2000
shot
```
