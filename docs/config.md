# OMKIT.INI: settings reference

`OMKIT\OMKIT.INI` on the memory card holds the settings of `core` and of the modules. This page lists every key `core`
reads (core 1.46), what it does, its default and its range, and the rules of the file itself. The settings of a module
are on that module's page (section 9).

**Build kinds.** `core` is built as a release or as a debug build ([build.md](build.md#35-release-and-debug-builds));
releases and their cards are release builds. The keys, values and sections marked **debug build only** below exist only
in a debug build. A release build does not read them: a key of `[core]` gets the usual warning `config: [core] KEY
unknown`, `log_level = debug` gets `config: log_level = debug is only in a debug build, using info`, and the sections
`[debug]` and `[shoot]` get one line for all their keys - `config: N keys are only in a debug build and are not read (the
first: [debug] enabled)`; `[optics.A]`..`[optics.F]` count as such sections. Nothing else happens.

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
| `config: no OMKIT.INI and cannot write template, defaults used` | there was none and the card could not be written |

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
| `dsp_service` | switch | `on` | | Not in the sample. The image engine service of core: programs of our own on the camera's image engine (the lens of the optics layer, section 6). It is started by the lens when lens tables are on the card (a debug build: at every start); it prepares its mailbox and its safe program and changes nothing in the firmware until a program is posted. `off` - not started: no lens |

The `[core]` keys below are **diagnostics, debug build only**, not in the sample:

| Key | Type | Default | Range | Effect |
|---|---|---|---|---|
| `taskdump` | switch | `on` | | the task dump: when a power-off or sleep does not happen, or the camera stays in a state that normally lasts a moment, `core` writes the state of every firmware task to the log (at most 8 dumps a power-on). It writes nothing without such a trigger |
| `taskdump_every` | number, seconds | `0` (off) | 0..3600 | also a dump every N seconds (at least every 10 s) |
| `taskdump_base` | number, seconds | `0` (off) | 0..3600 | also one dump N seconds after power-on, for comparison |
| `taskdump_stuck` | number, seconds | `6` | 0..600 (0 off) | how long the camera may stay in a passing state before it counts as stuck |
| `fw_cache_inv` | switch | `off` | | for the camera's hooks of the picture mode screen: use the firmware's own cache invalidation instead of the default way. Not tried on the camera; leave it off |

A number out of range is replaced by the default, with the warning `config: [core] KEY = N out of 0..MAX, using DEF`. A
key in `[core]` that `core` does not know gets the warning `config: [core] KEY unknown` (a typo shows up this way).

## 4. `[modules]`

| Key | Type | Default | Effect |
|---|---|---|---|
| `enabled` | switch | `on` | `off` - no module is loaded at all |
| `NAME` | switch | (none) | `NAME = on` loads the module `OMKIT\MODULES\NAME.OMM`; `off` or no line - it is not loaded |

- The order of the `NAME` lines is the load order.
- A module name is 1-8 characters `A-Z 0-9 _`, not `CORE`. At most 16 modules.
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

## 5. `[grain]`

The grain of the film look's stills. `core` owns the grain; a look module (FILMLOOK) lets the user choose a tile and a
strength per preset ([modules/filmlook/grain.md](modules/filmlook/grain.md)). These keys are read only when a look module
takes the grain service at power-on - for FILMLOOK, when its grain is on and `OMKIT\GRAIN\` holds at least one valid tile.

| Key | Type | Default | Range | Effect |
|---|---|---|---|---|
| `mask` | text | `film` | `film`, `flat`, `off` | how the grain's strength follows the tone of the picture: `film` - weaker in the shadows and highlights, as on film (about half of the mid-tone grain in the deep shadows, a little more in the highlights); `flat` - the same in every tone; `off` - the same in every tone by an older route of the camera, the fallback if `film` or `flat` give trouble (stills by that route have no optics layer and no lens). An unknown value: `film`, with a warning |
| `chroma` | number | `0` | 0..1024 | colour grain: noise in the colour of colour presets, weighted like the grain. 0 - none. Never on a black-and-white preset (the rule: [formats/isp.md](formats/isp.md#51-black-and-white-blocks)). At 100 the colour deviation is about 4 levels. Not on the stills with a lens whose grain comes from `LENSG.DSP` (section 6.1): that grain is in Y alone (the log says so once: `grain: the lens's stills get no colour grain (chroma N)`). There is no menu item for it |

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

Bloom and Halation on the stills of the film look: a glow around bright places (a diffusion filter) and the red glow of
film around lamps. `core` makes them; a look module (FILMLOOK) lets the user choose the strength of each per preset - the
rows Bloom and Halation in the look's column, 0 (off) to 5 ([modules/filmlook/optics.md](modules/filmlook/optics.md)). A
still whose preset has both at 0 is made as without the layer. The section is read at power-on. **The layer is on by
default, and every preset's strengths start at 0**: the stills do not change until a preset's Bloom or Halation row is
raised. Without an `[optics]` section the values below are taken - the field-tested set; the sample (section 10) spells
them out, all but the second Gaussians (`*_sigma2`, `*_mix`), which are off. What each key does to the picture and when
to change it: [modules/filmlook/optics.md section 6](modules/filmlook/optics.md#6-settings-optics).

| Key | Type | Default | Range | Effect |
|---|---|---|---|---|
| `layer` | switch | `on` | | `off` - no Bloom and Halation at all: nothing is installed, and the look's column has no Bloom and Halation rows |
| `bloom_threshold`, `halation_threshold` | number | `180`, `240` | 0..254 | the code of the picture's brightness where the glow starts |
| `bloom_sigma`, `halation_sigma` | number | `90`, `45` | 0..1000 | the glow's size: the Gaussian's sigma in pixels of the picture (a sigma below the layer's smallest, about 35, comes out as that, one above about 510 as about 510, each with a warning) |
| `bloom_sigma2`, `bloom_mix`, `halation_sigma2`, `halation_mix` | number | `0` | 0..1000, 0..100 | a second Gaussian and its weight in percent |
| `bloom_gain`, `halation_gain` | number | `110`, `220` | 0..5000 | the light added at strength 5 at 100 % of the steps, percent of the source |
| `bloom_steps`, `halation_steps` | five numbers | `20, 32, 50, 71, 100` and `10, 19, 34, 80, 140` | 0..200 each | the strengths 1..5 in percent of the gain. Not five numbers: a warning, the default |
| `bloom_dark`, `halation_dark` | number | `80`, `100` | 0..100 | percent less of the glow on places that are bright themselves |
| `bloom_tail`, `bloom_tail_sigma` | number | `50`, `400` | 0..90, 0..1000 | Bloom's long tail: the percent of its light in a wide Gaussian of that sigma |
| `bloom_haze` | number | `0` | 0..25 | percent of all the light (not only above the threshold) in the tail: shadows lift, contrast falls. With a tail only |
| `bloom_toe`, `bloom_max`, `halation_toe`, `halation_max` | number | `0`, `38`, `3`, `60` | 0..50 (toe), 0..200 (max) | the strength's curve after the blur, percent of white: the toe takes a weak glow away, the ceiling holds a strong one (0 - none) |
| `bloom_colour` | number | `300` | 0..400 | Bloom's colour: percent of the colour of its sources (0 - neutral) |
| `halation_cb`, `halation_cr` | number | `-24`, `42` | -200..200 | the halation's colour where it is strong (orange), percent |
| `halation_edge_cb`, `halation_edge_cr`, `halation_edge_code` | number | `-40`, `75`, `70` | -200..200, 0..255 | its colour at the weak edge (red) and the code of the halation from which the strong colour holds (0 - one colour) |
| `halation_core` | switch as 0/1 | `1` | 0..1 | 1 - a lamp's core stays white |
| `emission`, `bloom_emission`, `halation_emission` | number | `16`, `4`, `32` | 0..64 | the source: a blown pixel stands for this many whites (0 - only the excess over the threshold). Bloom with few whites glows from bright surfaces too, the halation keeps to lamps. `emission`, when given, is the default of the two: the sample gives `emission = 16`, so a `bloom_emission` or `halation_emission` line taken out of it means 16, not 4 or 32 |
| `halation_first` | 0/1 | `1` | 0..1 | 1 - the halation takes its colour from the place's own light, Bloom is added after it |
| `day_mean`, `day_share` | two numbers each | `95, 125` and `6, 14` | 0..255, 0..100 | a day scene: the picture's mean code from..to, or the percent of it at code 200 and above from..to |
| `day_bloom`, `day_halation` | number | `100`, `100` | 0..100 | percent of the gains on a day scene (100 - the same by day and by night) |
| `white` | text | `auto` | `auto`, `table`, `layer`, `off`, 160..255 | the look's white, the scale of the codes: `auto` - the code the look's tables give a blown pixel, else found in the picture; `off` - the codes as they are |
| `jobs` | text | `first` | `first`, `both` | of a RAW+JPEG press: `first` - only the JPEG gets the layer; `both` - the preview in the ORF too |
| `lens` | switch | `on` | | the lens of the look's stills (section 6.1); `off` - no lens types for the look module, nothing of the lens is read |

A number out of range is taken at the nearest end, with the warning `optics: KEY = N out of LO..HI, D taken`. Each
still of the look with a strength above 0 gets one line in the log: `optics: job N: Bloom B, Halation H, white W, day
D%; the worker T ms, the step waited T ms`, or a warning when the still went without the layer.

The keys below are **debug build only** (development of the layer; a release build takes the field-tested values and
reports them once: `config: [optics]: N keys are not a release build's and are not read (the first: KEY)`):

| Key | Default | Effect |
|---|---|---|
| `route`, `layer_width`, `layer_bytes`, `gamma`, `read`, `read_cached`, `layer_cached` | `pair`, `324`, `012`, `220`, `1`, `1`, `1` | how the layer is carried through the camera's image pipeline and read |
| `bloom`, `halation` | - | 0..5: a test's strengths in place of the preset's rows |
| `schedule`, sections `[optics.A]`..`[optics.F]` | - | a list of test stages and sets of the keys above, one a press |
| `probe`, `bisect`, `bisect_from`, `run`, `worker_test`, `bench` | - | the probe of the pipeline's step, its bisection over power-ons, a test of the worker task, a CPU bench in every job. With `probe` above 0 and no `layer` key the layer is off |
| `lens_layer` | `1296` | the lens's layer width: `1296` or `648` (the lens tables' records are by it) |
| `lens_kernel`, `lens_grain` | `on` | `off` - the kernel's or the grain's program not used even when on the card |
| `lens_y_signed` | `on` | `off` - a still's lens layer is blended with its Y as it is, without the offset -128 (`on`: the layer's Y is 128 plus the change, as its chroma). For a layer program that writes Y without the offset |
| `lens_jobs` | `0` | N above 0: a still's lens posts only its first N jobs to the image engine (in the order of the groups: the cells, the kernel, the grain, the layer), then stops as at a failure - the layer left out, the picture as those jobs left it, a warning in the job's line. For trying the lens on the camera a group or a band at a time; `0` - all |
| `dsp_probe`, `dsp_rows`, `dsp_y` | `0`, `16`, `middle` | the image engine on a still's picture (development of the image engine service, `[core] dsp_service`): in every still of the look a band of `dsp_rows` rows (1..256; `copy`: 1..64) from row `dsp_y` is added up by the CPU and by the engine's program `OMKIT\DSP\K4F.DSP`, one request a still, before the layer. `copy` - the engine reads a copy of the band in core's memory, `frame` - the picture itself, `raw` - the still's RAW, the developments' input (the first still of a RAW+JPEG press; the log also gets the band's bus address and first words). The still's log gets `optics: dsp probe: ... match` or `MISMATCH` with both sums; also with `layer = off` |

### 6.1. The lens

A lens type (`monocle`, `kolosov`; more to come) and one of its variants (four looks besides Off) on the stills of the
film look, chosen per preset by the look module (FILMLOOK: `lens`, `lens_default`). `core` makes the lens on the camera's
image engine, inside the still's optics step: the picture's cells into the layer, the lens's kernel on the picture band
by band, the look's grain after the kernel, then the layer itself, which the camera's pipeline adds to the picture. It
needs the optics layer (`layer = on`) and the files below; without them the stills are made as without the lens. Bloom
and Halation are not made on a still with a lens: the layer is the lens's.

**Memory.** The lens's containers (about 1.1 MB unpacked) and the work buffer of Bloom and Halation (about 0.8 MB)
share one block of the arena: a still with a lens needs only the first, a still without one only the second, and the
arena has no room for both next to the grain's tile slot, which the optics step needs too (`[grain]`, section 5). The
containers are packed on the card (LZ4, about 0.14 MB, [formats/dsp.md](formats/dsp.md) section 3.1); `core` reads them
once, at start, keeps the packed files in the arena and unpacks them into the block, so the card is not read again. The
block holds what the look's entry needs - an entry with a lens the containers, an entry without a lens but with Bloom or
Halation the work buffer; an entry with neither leaves it as it is - also while another picture mode is in use, so that
it is ready when the look is chosen. When the choice changes, `core` waits 0.3 s (the dial may still be turning) and
then gives the block over: to Bloom and Halation as soon as no still with the lens is under way and no request of the
image engine is pending, to the lens by unpacking its containers again (each checked against its CRC of the start).
Until then the look's stills get neither the lens nor Bloom and Halation. The log says `lens: the optics pool now Bloom
and Halation's (the look's entry has no lens)` or `lens: the optics pool now the lens's: its containers unpacked again
(N bytes from P, T us: ...)`; a packed copy found changed in the arena gives an error and no lens until the next start.
Without the lens's files on the card the work buffer is as in 0.2.0.

| File | What |
|---|---|
| `OMKIT\LENS\MONOCLE.LNS`, `KOLOSOV.LNS` | a type's lens table: its variants' records, one f-number at one layer width each; a type is offered when its table is there and passes the checks |
| `OMKIT\DSP\LENSC.DSP`, `LENSL.DSP` | the image engine's programs of the layer: the cells and the layer itself. Without either no still gets the lens. Each `.DSP` of the lens is a packed container (format 2); one of format 1 is refused with a warning |
| `OMKIT\DSP\LENSK.DSP` | the kernel's programs: without them the layer alone |
| `OMKIT\DSP\LENSG.DSP` | the grain's programs: with them the stills with a lens take their grain from them, after the kernel (the camera's own grain would be softened by the kernel) - the same tile, strength and texture, weighted by the same `[grain] mask` curve, in Y alone (no colour grain); without them the camera's own grain stays |

Each `.DSP` file of the lens is a container of the image engine's programs and of their jobs in order
([formats/dsp.md](formats/dsp.md)), built for one picture size (5184 x 3888) and one layer width (1296). `core` reads
and checks the containers at start (their CRC, their jobs, the programs' heads, the same picture as the cells', the
variants' records against what the programs read of them); a container that fails is not used, with a warning that names
it. The tables the programs read (the tone, the record's tables, the lateral colour of the lens) are made from the
variant's record and the look's tone when a still first gets that variant, and kept while the variant and the look's
tables stay the same.

**The tone.** The programs work in linear light: they turn the picture's codes into light and back with the look's own
curve - the curve of its colour tables in force (the gamma and the tone curve of the `.isp` block, [formats/isp.md](formats/isp.md)
section 5), the same curve `core` reads the look's white from. So a look whose white ends below 255 has its white as full
light, and a look with lifted blacks its black as no light. A small fall of the curve (a code or so, as fitted curves
have here and there) is taken flat. The sRGB curve takes its place when the tables in force set no gamma and tone (the
camera's own picture modes), and, with a warning, when the curve is not a tone: it falls by more than 16 codes below
what it reached (a solarising look), or its white is below 160 or its black not below half the white. At every change
of the look's tables (a preset, an edit of its curve) `core` logs what it took: `lens: the look's tone for its tables:
white W, black B`, `lens: the tables in force set no gamma and tone: the lens's tables take the sRGB tone` or a warning
`lens: the look's curve ... not a tone: the lens's tables take the sRGB tone`.

Every check (the files, the memory, the service, the still's planes against the containers, the tables, the job's
buffers) comes before the first request; a refusal there leaves the picture as without the lens. Once the kernel has
begun, the picture is changed in place: its jobs go on to the end, and a failure then leaves the picture as it is,
without the layer, with a warning in the log. Each still with a lens gets one line: `optics: job N: lens monocle f/7: L1
T us, kernel J jobs T us, grain T us, L2 T us; waited T ms, tables T us (the look's tone)` (`tables 0 us`: the
variant's tables were there; `sRGB tone` in place of `the look's tone` when the sRGB curve was taken), or `optics: job N:
lens ... NOT made at STEP JOB (job K): REASON`. A still whose grain texture does not fit the grain's programs (or is
missing) gets the lens without grain and the warning `optics: job N: grain: no texture for the DSP: REASON`.

## 7. `[debug]` (debug build only)

The debug service of `core` 1.40 for developers: a log in RAM that survives a reset, read over USB in the MTP mode,
optionally no card writes by `core` and file updates over USB. **Off by default**, not in the sample and not in a
release's `OMKIT.INI`. With `enabled = on`, anyone who connects the camera by USB can read its RAM and the files of the
`OMKIT` and `DCIM` folders; with `write = on` also replace the files of `OMKIT`. The keys (`enabled`, `card_writes`,
`write`, `ring_level`, `tasks`, `window_ms`, `window_every`, `stuck_ms`, `stuck_mem`, `restart_mtp`, `session_mtp`, `dsp_cpu1_inv`, `dsp_cycles`, `dsp_cycle_ms`, `dsp_cycle_start_s`, `dsp_cycle_post`, `dsp_cycle_burst`,
`dsp_cycle_hands_free`), the security notes and the computer's tool:
[debug.md](debug.md). An unknown key in `[debug]` gets the warning `config: [debug] KEY unknown`.

The read-only probes of a still's memory for the effects' pipeline (debug build only, off by default): `fx_probe = read`
logs, for every still of the look on the mask route, the image work heap's state and list and the RAW descriptor - at the
job's creation, after the development (the optics step, with `[optics] layer = off`) and, with `fx_before = on`, at a
step of its own before the mask's development; `fx_nodes` (1..16, `16`) - the heap's nodes read at most, `fx_idle_ms`
(`5000`, `0` - never) - the heap's state in the log while no still is made. Lines `fx: ...`; not with `mem_probe` on.
`fx_lease` (`0` - none; up to `8M`, with `fx_before = on`) - the lease probe: at the step before the mask's development
the JPEG's job of a plain still takes a block of that size from the image work heap without a wait and gives it back at
once (`fx: job N lease ...`: the address, the heap's free blocks before, with it and after, both calls' times). It is
taken only when the allocator is in its mode with its reserve, the heap is the one known, neither of its locks is held,
and the heap keeps after it what the still's own buffers and the playback take later.

The RAW phase of the effects' pipeline (debug build only, off by default; not with `fx_probe` or `mem_probe` on): the
JPEG's job of a plain still of the look gets a step before its first development and one after its last. The first
leases a block of the image work heap (under the same conditions as `fx_lease`), runs the phase's stages into a copy of
the still's RAW there and gives the developments the copy for their input; the second gives the input and the lease
back (the job's end does it too, if that step did not run). The RAW file is never written. `fx_raw = lease` - a lease
alone of `fx_hold` bytes (default the copy's size, about 32.8 MB), held through the developments; `copy` - the image
engine copies the RAW into the lease (the program `OMKIT\DSP\FXC.DSP`) and the developments read the copy (`fx_swap =
off`: the copy is made but not given to them); `mark` - the copy and a band of 16 rows across its middle raised, so the
JPEG shows it and the RAW file does not; `cells` - the sums of the RAW's 4 x 4 cells per colour of the mosaic by the
engine (the program `OMKIT\DSP\FXK.DSP`), no copy; `effects` - Bloom and Halation in linear light on the engine: the
cells, each layer (`FXD.DSP`, `FXG.DSP`, `FXU.DSP`: a source above a threshold in the frame's white-balanced light,
blurred on grids of 16 x 16 pixels and coarser, added into the small picture), the mix into the copy (`FXM.DSP`, with
`FXC.DSP` for the rows outside the picture). Bloom's spread is a sum of gaussians on three levels of a pyramid (its long
tail), Halation's a ring (a gaussian less a narrower one) around the frame's red light (red lamps and neon give the
strongest halo); Bloom's strength sets both its amount and its size, Halation's its amount (the ring keeps one size). On
black-and-white colour tables Halation's colour is neutral, of the colour's luminance. The strengths
are the look's optics rows (0..5, those the still was made with); a strength 0 runs no layer, both 0 no phase. It needs
`[optics] layer = off` (otherwise the phase stays off: the effects would come twice) and takes the stills of the look
without grain by the plain route. The layers' settings over their defaults: `fx_bloom` = threshold, ceiling (permille
of the range white - black), knee margin (codes), emission 0..15, sigmas of the pyramid's levels 1 and 2 (pixels),
their weights (permille) - default `120, 350, 256, 4, 500, 1200, 350, 200`; `fx_bloom_sigma` - the sigma of level 0 for
strengths 1..5 (pixels, default `90, 100, 110, 122, 135`); `fx_halation` = threshold, knee margin, emission, the ring's
inner sigma and depth (permille of the outer one and of the outer's weight), colour R, G, B (permille) - default `600,
256, 8, 500, 700, 1000, 350, 150` (its source's ceiling is the white); `fx_halation_sigma` - the ring's outer sigma for
strengths 1..5 (default `48, 48, 48, 48, 48`); `fx_bloom_gain`, `fx_halation_gain` - the gains of strengths 1..5 in
1/10000 (default `1395, 3433, 5230, 7083, 8871` and `82, 183, 286, 411, 562`); `fx_black` (`auto`, the default - the
frame's own black level per colour, which the firmware keeps for the still and writes into the RAW file's maker notes,
`256` when it does not look like one; or a number: that black for all colours), `fx_white` (`4095`); `fx_mark = on` - the debug band too.
`fx_halation_model = v3 | ii` (default `v3`, the Halation above): `ii` - Halation II, its source the red of the cells
as the RAW gives them, before the lens (right after the cells, in its own 0.56 MB of the lease, 8 blocks more), its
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
The lens on the mosaic with `fx_raw = effects` (debug build only, off by default): `fx_lens = off | on | kernel |
layer` - the lens's kernel on the RAW (`OMKIT\DSP\FXH.DSP`, `FXL.DSP`: the lateral colour, the softness and the light
the lens keeps, into the copy, before the layers) and its layer (`FXW.DSP` with Bloom's programs: the halo on the small
picture, before Bloom and Halation, which then take the light after the lens), both or one alone (a probe: one alone is
not the lens's light). The variants are the records of mode raw in the lens tables `OMKIT\LENS\<TYPE>.LNS` (the
small picture's width, 1312); the still takes the variant the look's lens item chooses, or `fx_lens_set =
<type>,<variant 1..4>` (for example `monocle,1`) for every still; black-and-white colour tables take the variant's
black-and-white tables (no lateral colour). Lines `fx: lens ...` and, per still, `fx: raw R job N lens: ...`.
`fx_plain = on` - the stills of the look with no grain and no optics layer take the firmware's plain route (no mask's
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
that run: a probe of the spare region leaves it to the probe, and its users (the lens, the grain's tile) go without it
or to the arena. `spare = off` (debug build only) leaves the platform's spare memory alone for the run altogether, so a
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
| `[FILMLOOK]` | film looks in a picture mode slot | `slot`, `name`, `presets`, `scope`, `art`, `enable_edits`, `save_preset_edits`, `grain`, `grain_tile`, `optics`, `lens`, `lens_default`, `exif`: [modules/filmlook/README.md](modules/filmlook/README.md#5-settings) |
| `[CREATPRF]` | colour and monochrome profiles | `mono_filters`: [modules/creatprf/README.md](modules/creatprf/README.md#4-settings) |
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
; Bloom and Halation on the film look's stills. The strength of each is the preset's Bloom and Halation row
; in the look's column: 0 - off, 1..5. off here - no Bloom and Halation at all
layer = on
; The values below are the defaults. The glow starts at the code *_threshold of the picture (0..254);
; *_sigma - its size in pixels of the picture; *_gain - the light added at strength 5, percent
; Bloom: a diffusion filter. bloom_tail percent of its light in a long tail of bloom_tail_sigma pixels;
; bloom_dark - percent less on bright places; bloom_max - at most this percent of white;
; bloom_colour - percent of the colour of its sources (0 - neutral)
bloom_threshold = 180
bloom_sigma = 90
bloom_gain = 110
bloom_dark = 80
bloom_tail = 50
bloom_tail_sigma = 400
bloom_haze = 0
bloom_toe = 0
bloom_max = 38
bloom_colour = 300
; Halation: the red glow around lamps. halation_cb, halation_cr - its colour where it is strong,
; halation_edge_cb, halation_edge_cr - at its weak edge, the strong colour from the code halation_edge_code;
; halation_core = 1 - a lamp's core stays white; halation_toe, halation_max - percent of white
halation_threshold = 240
halation_sigma = 45
halation_gain = 220
halation_dark = 100
halation_cb = -24
halation_cr = 42
halation_edge_cb = -40
halation_edge_cr = 75
halation_edge_code = 70
halation_core = 1
halation_toe = 3
halation_max = 60
; The source: a blown pixel stands for this many whites (0 - only the excess over the threshold);
; emission - for both when given, else each its own
emission = 16
bloom_emission = 4
halation_emission = 32
; 1 - the halation takes its colour before Bloom is added
halation_first = 1
; The strengths 1..5 in percent of the gains
bloom_steps = 20, 32, 50, 71, 100
halation_steps = 10, 19, 34, 80, 140
; A day scene (the picture's mean code from..to, or the percent of it at code 200 from..to) may take
; day_bloom and day_halation percent of the gains; 100 - the same by day and by night
day_mean = 95, 125
day_share = 6, 14
day_bloom = 100
day_halation = 100
; auto - the codes on the scale of the look's white; off - as they are; 160..255 - a fixed white
white = auto
; first - of a RAW+JPEG press only the JPEG gets the layer; both - the preview in the ORF too
jobs = first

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
| `steps` | text | empty | up to 16 steps separated by commas | the presets in order: `look:N` - entry N (from 1) of the film look, `look:NAME` - the entry of that name (as the picture mode screen shows it), `prof:cN` / `prof:mN` - colour or monochrome profile N, `stock` - the camera's own picture mode (the look and the profiles off), `keep` - no change. Empty: one step without a change. An unknown step stops the scenario before the first picture, with an error in the log |
| `shots` | number | `1` | 1..20 | pictures per step (200 in a scenario at most) |
| `interval` | number | `3000` | 500..3600000 | milliseconds between two pictures, from the end of the one before |
| `settle` | number | `1500` | 0..60000 | milliseconds after a change of preset before the next picture |
| `trigger` | text | `keys` | `keys`, `wifi` | `keys` - the shutter button's own path; `wifi` - the events the camera's Wi-Fi remote control sends (for comparison) |
| `half` | number | `1500` | 100..10000 | the longest wait for the half-press (focus); without it the full press follows anyway |
| `hold` | number | `150` | 50..2000 | milliseconds the full press is held |
| `write` | number | `20000` | 2000..120000 | the longest wait for a picture to be made and the camera idle again; three pictures in a row not seen made stop the scenario |

A number out of range is taken at the nearest end. Every press is released on every way out - the end, a time limit,
power-off or sleep, a stop - and a half-press the camera still shows 3 s after the release is released once more. The log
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
  application hangs. If that power-off does not begin or stops half way, the watchdog resets the camera (nothing more
  is saved).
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
