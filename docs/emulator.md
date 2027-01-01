# Testing in the emulator

OMKit's emulator tests start the loader, `core` and the modules on the camera's own firmware in
[om-emu](https://github.com/flatpanda/om-emu), an emulator of camera firmware, and check
what they do: the log `core` writes to the card, words of memory, the camera's menus, keys and dials. They catch a
broken start, a module that fails to load, a wrong log line, a store into memory the camera guards, and a firmware
that asks for a restart - without a camera and without the risk of one.

The tests are for developers of OMKit and of modules. Camera owners do not need them.

- [1. What the emulator shows and what it does not](#1-what-the-emulator-shows-and-what-it-does-not)
- [2. Requirements](#2-requirements)
- [3. The firmware](#3-the-firmware)
- [4. Running the tests](#4-running-the-tests)
- [5. Results and failures](#5-results-and-failures)
- [6. The cases](#6-the-cases)
- [7. Writing a case](#7-writing-a-case)
- [8. om-emu and our patches](#8-om-emu-and-our-patches)

## 1. What the emulator shows and what it does not

om-emu runs the firmware's own code (the MN103 processor, the RTOS, the camera application) and stands in for the
hardware it needs to start and to be used: the screen, the keys and dials, the memory card, a shot's file. OMKit runs
on it as on a camera: the emulator starts the firmware file patched with the OMKit loader, the loader reads
`OMKIT\CORE.BIN` from the emulated card, `core` loads the modules from `OMKIT\MODULES`.

What a case sees:

| Seen | How |
|---|---|
| the loader's start and its refusals (no file, a bad header, checksum or ABI) | the loader's words in memory, no log |
| `core`'s start, its settings, the modules it loads and refuses, their log lines | `OMKIT\LOG\CORE.LOG` on the emulated card after the session |
| the menus and editors that `core` and the modules add, as the keys and dials drive them | the firmware's UI state, words of memory, pictures drawn, screenshots |
| a store through the cached view into the memory the camera's guard watches, a misaligned access | the emulator's strict mode, on in every run |
| the firmware asking for a restart, or its NMI handler | a tripwire (one of our patches) stops the session |
| a divide by zero, a read of a flag the instruction before left undefined, a store into the flash view | the emulator's CPU strictness faults (`--cpu-faults strict`, which `drive.mjs` gives): the session stops |

What it does not show (the camera does): the memory guard itself, the data caches and the second and third processor
cores, so no fault that comes from caches or from another core; no image processing of a shot (a still's jobs do not
run, so the effects in RAW are set up but never applied); no NAND outside the file system's area, no USB transfer, no
timing of the real hardware. A passing emulator run is therefore necessary but not enough: the camera has the last word.

## 2. Requirements

| What | Version | For |
|---|---|---|
| everything in [build.md](build.md), section 1, and the MN10300 toolchain (section 2) | as there | building `core` and the modules |
| Linux, or Windows through WSL 2 | as in [build.md](build.md) 1.1 | the tests run inside Linux; macOS is not tested |
| `git` | any recent | cloning om-emu and applying the patches |
| `node` | 22 or newer (om-emu's requirement) | om-emu; no npm packages are installed |
| `python3` | 3.10 or newer | `tests/emu/emu.py`; standard library only |
| disk | about 400 MB | om-emu (35 MB), the firmware file (87 MB), its unpacked blocks (37 MB), the builds and the cards |

Node.js: the packages of many distributions are older than 22 (Ubuntu 24.04 has 18). Take a current release from
[nodejs.org](https://nodejs.org/en/download) - for example the Linux x64 archive unpacked into `~/opt` - and put its
`bin` folder on `PATH` (`export PATH="$HOME/opt/node-v22.<n>-linux-x64/bin:$PATH"`), or give the binary with
`NODE=<file>`. `setup` and `run` stop with a message when `node` is missing or too old.

Everything the tests make goes under `build/emu/` of the tree (or under `OMK_EMU_WORK`, section 4.2); `make clean`
removes `build/emu/` with the rest of `build/`.

## 3. The firmware

OMKit does not include the camera's firmware and never distributes it. The tests need the manufacturer's official
firmware 1.1 update file of the platform's camera, **`OLY_E_148_1100_0000_0000.BIN`** (90 832 896 bytes, SHA-256
`9de5d77e1d290fa2ed4ebc7d75cee0ed490befbc89566722467d1d421d66d637`, the same file as in
`release/platforms/om5m2/fw1100/platform.json`). You get it yourself, from the manufacturer, in one of these ways:

1. **om-emu downloads it.** om-emu's own tool asks the manufacturer's update server for the file, the same request the
   manufacturer's updater sends, checks it against om-emu's `BLOBS.sha256` and unpacks it: om-emu's
   [BLOBS.md](https://github.com/flatpanda/om-emu/blob/main/BLOBS.md) describes it. The tests call it for you with
   `--download` (`make test-emu FIRMWARE=download`).
2. **OMKit's firmware tool already has it.** The tool of an OMKit release (`firmware_tool`,
   [install.md](platform/om5m2/fw1100/install.md) section 3) gets the same official file and keeps it unchanged as
   `output/original/DCOLYMP/E1489999.BIN`: give that file (`FIRMWARE=<path>`), the tests check it by size and SHA-256.
3. **A copy you already have** of the official file, under any name.

The manufacturer's server gives only the latest firmware of a camera. While 1.1 is the latest, ways 1 and 2 work; once a
newer version is out, only a copy of 1.1 you kept will do (the tests and OMKit are made for exactly this firmware).
Whatever the way, the file stays on your computer: the tests keep a copy in `build/emu/firmware/` and one in om-emu's
folder (`build/emu/om-emu/fw/`), where om-emu reads it, and never send it anywhere. A run refuses to start before
`setup` has unpacked the file, since om-emu's player would otherwise download it by itself.

## 4. Running the tests

From the tree's folder (the one with the `Makefile`):

```sh
make test-emu FIRMWARE=/path/to/OLY_E_148_1100_0000_0000.BIN     # the first time; or FIRMWARE=download
make test-emu                                                    # later: setup finds its copy in build/emu/firmware
make test-emu CASES="good mod film"                              # these cases alone, of both kinds
make test-emu TAGS=filmlook                                      # the cases of a topic (section 4.1)
make test-emu CHANGED=develop                                    # the cases of what changed since develop
```

`make test-emu` runs `tests/emu/emu.py` three times:

| Step | Command | What it does |
|---|---|---|
| setup | `python3 tests/emu/emu.py setup [--firmware FILE \| --download]` | clones om-emu into `build/emu/om-emu` at the commit in `tests/emu/patches/UPSTREAM` and applies our patches (`git am`); does nothing when the folder already is that commit with those patches, and makes it again when it is not. Checks the firmware file, copies it into om-emu's `fw/` and has om-emu unpack it (`emu/bin/fetch-fw.mjs`). Makes the firmware for the emulator (`build/emu/loader/E1489999.BIN`: the official file with the loader for the emulator, `tests/emu/loader_emu.json`) and takes the image engine's safe program out of the firmware file (`build/emu/safe.bin`, section 5). Has the firmware format a blank card once (`build/emu/blank.omsd`, om-emu's `bin/card.mjs new`) |
| build | `python3 tests/emu/emu.py build` | builds `core` of both kinds for the emulator (`build/emu/debug`, `build/emu/release`) and the modules `HELLO`, `CREATPRF` and `FILMLOOK` and the extensions `HELLOX`, `DRAWX` and `MODPAGE` of each kind; gathers the card's data as a release ships it (`build/emu/bundle`: presets, grain tiles, the image engine's programs, the lens tables, `OMKIT.INI`) with the tree's own tools |
| run | `python3 tests/emu/emu.py run [CASE ...] [choice]` | every case of each kind (or the ones chosen, section 4.1), one emulator session each, one after another; a line per case; the exit code is 1 when one failed, 3 when the emulator was busy |

The same steps by hand take `--kind debug` or `--kind release` (both by default); `python3 tests/emu/emu.py list`
names the cases of each kind. Variables: `TC=<prefix>` takes another MN10300 toolchain (as for `make`), `NODE=<file>`
another `node`, `OMK_EMU_DIR=<folder>` another om-emu folder (made by `setup`: the pinned commit with our patches),
`OMK_EMU_WORK=<folder>` another folder for all that `build/emu/` holds (section 4.2), `OMK_EMU_EXT=<file>` an extension
with cases of your own (section 7.1). `--other-emu <folder>` runs the cases on an om-emu that is not the pinned one, to
check a newer om-emu (section 8.1).

The two kinds are the two builds of [build.md](build.md) 3.5. The debug build is built with `EXTRA=-DOMK_EMU`, which adds
what only the emulator needs (the safe program taken from memory instead of the NAND). The release build is the image
as it ships, with one change made by the tests (`emu.py`, `emu_flash_read`): the call that reads the safe program from
the NAND, which the emulator does not model, returns the bytes the case put into memory instead (`CORE.SHIP` next to it
is the image as built). A case runs for each kind it applies to, the debug kind first; a release run also checks that
the log names a release build and has no line of the debug level and none of the debug service. An expected line that
`cases.debug_line()` names (the list `DEBUG_LINES`: lines of the debug level and lines a release build does not write)
is not expected of the release run. The two kinds do not depend on each other: a release run reads nothing of the
debug run, and either runs alone.

A case takes 12 to 30 seconds (7 to 25 on a Linux disk, section 4.2); `make test-emu` with both kinds (about 220 runs
of 130 cases) takes 40 to 50 minutes, the builds included.

### 4.1. Choosing the cases

| Option of `run` | The cases |
|---|---|
| `CASE ...` | these (a case of several power-ons, `sessions`, runs them all itself) |
| `--tag T[,T...]` | of these topics: a case's main topic (its `feature`: `loader`, `core`, `ini`, `modules`, `power`, `debugsvc`, `creatprf`, `filmlook`, `fx` ...) or another of its tags (`grain`, `lens`, `optics`, `shoot`, `sessions`, `smoke`, `slow`, `private` ...), from `tests/emu/tags.py` |
| `--changed[=BASE]` | of the topics the changes since the branch `BASE` (`develop` by default) touch - its commits, the work tree and new files, by the areas in `tests/areas.py` - and the smoke set; a change to the runner itself (`tests/emu/`) chooses every case |
| `--smoke` | the smoke set: a few cases that touch every part once |
| `--failed` | the cases that failed in the last run |
| `--private`, `--no-private` | only the extensions' cases (with no other choice), or none of them |
| `--dry` | prints the plan - the cases, their topics and the time it will take by the last runs - and runs nothing |

Choices add up (`--tag fx --smoke`). Without a choice `run` takes every case. Each run writes `summary.json` (each
case's kind, result and seconds, and the tree's commit) into `build/emu/` and adds it as a line to `history.jsonl`
there: `--failed`, `--dry` and the tag `slow` (a case that took longer than 25 seconds) read them.

### 4.2. Speed and one emulator at a time

Most of a short case is the emulator's start and the firmware's boot, which read om-emu and the firmware from disk.
Under WSL a tree on a Windows drive (`/mnt/c/...`) is read slowly; put om-emu and the tests' folder on the Linux disk
and keep the tree where it is:

```sh
export OMK_EMU_DIR=~/omkit-cache/om-emu              # one om-emu for all your trees
export OMK_EMU_WORK=~/omkit-cache/emu/<tree>         # builds, cards and results of this tree
make test-emu
```

On one machine one emulator session runs at a time: the runner takes an exclusive lock (`flock` on
`/tmp/omkit-emu.lock`, `OMK_EMU_LOCK=<file>` another) for each session and stops with exit code 3 when another
session holds it. `--wait` waits for it instead, up to an hour (`OMK_EMU_WAIT=SECONDS` sets another time and waits
without `--wait`). A
script of yours that starts the emulator takes the same lock with `flock -w SECONDS "${OMK_EMU_LOCK:-/tmp/omkit-emu.lock}" ...`.

## 5. Results and failures

Each case leaves its folder `build/emu/cases/<kind>/<case>/` (and its line in `build/emu/summary.json`):

| File | What |
|---|---|
| `result.json` | the verdict and why: `missing` (expected log lines not found), `present` (lines that must not be there), `errors` (the emulator's errors), `strict` (the strict mode's findings that fail a case), `out_of_order`, `counts`, and what the case's own checks found |
| `run.log` | the session: every key, dial and debug request with its answer, the emulator's summary |
| `card.omsd` | the card after the session: `python3 tests/emu/card.py <card> cat OMKIT/LOG CORE.LOG` prints `core`'s log, `ls OMKIT` lists a folder |
| `scen.json` | the session's steps |
| `*.png` | screenshots the case took |

A case passes when `core`'s log is there (or is not, for the loader's refusals), every expected line is in it, no
forbidden line is, the emulator reported no error, and the strict mode found no store into the guarded memory
(`0x60000200` to `0x60cbe800` through the cached view: on the camera that is an NMI and a restart) and no misaligned
access.

The image engine's safe program: `core` checks the image engine with a program the firmware keeps in its NAND. The
emulator has no NAND there, so `setup` takes those 1 536 bytes out of the firmware file (component `0x0106`, CRC-32
`0x6276987c`). A release run puts them into memory before `core` starts, where the build's NAND read finds them (on
the camera they are always there); a debug run does so when the case names `"safe": True`. Nothing of the firmware is in
OMKit's tree.

## 6. The cases

`python3 tests/emu/emu.py list` names them by kind. They come in groups (a case named `...again` runs the earlier
case's session first and then its own on the same card, as a second power-on of the camera):

| Group | Cases | What they check |
|---|---|---|
| the loader | `good`, `nofile`, `magic`, `sum`, `abi`, `short`, `unaligned`, `empty`, `header`, `long`, `okheld`, `nosections`, `latebits`, `latefile`, `exhaust` | `core` starts from a good `CORE.BIN`; the loader refuses a missing or damaged one (no log then) and a start with OK held, waits for the firmware's sections and for a late card |
| settings and the store | `again`, `ini`, `relkeys` (release) | the second power-on, `OMKIT.INI` with bad and unknown lines, the debug build's settings in a release build |
| modules | `mod`, `modev`, `modev2`, `modev3`, `modagain`, `modfail`, `modcrc`, `modoff` | `HELLO` loads, gets its settings, resources and events; a failing, damaged or disabled module is refused alone |
| extensions | `ext` | `HELLOX` loads before the modules, its call into the firmware |
| the page for the modules | `modpage`, `modpagenext`, `modpagekept`, `modpagegone`, `modpagenone`, `modpagesets`, `modpagesetsnext`, `modpageline` | `MODPAGE`: its page and list, `HELLO` and Load at startup switched off and saved in `OMKIT.INI`, every other byte the same; the next power-on without modules, the page still there. The page the camera remembers (settings 1909 and 1910): never ours, but the Gear tab's last own page, after MENU, a half-press and the playback; the menu with that page stored opens without `MODPAGE` and without `core`. A setting of `HELLO` switched off in its list, with the pages beside ours opened before and after, and the next power-on without the greeting. A list of three rows, and a setting without its line in `OMKIT.INI`, which OK leaves as it is |
| drawing on a screen (`core.draw`) | `drawstrip`, `drawfull`, `drawkey`, `drawtwice`, `drawbusy`, `drawfocus`, `drawhalf`, `drawendhalf`, `drawprof`, `drawrow` | `DRAWX`: the strip drawing on and off; the whole-screen one on and off with the display tables back, refused while another drawing runs, taken down when the strip loses the cursor, at the screen's timeout and at a half-press; a second one while the tables are still over; a half-press right after it went down; with the profiles. The side of CPU 0 alone: the renderer runs on CPU 1, which the emulator does not have, so no drawing is seen, and the case itself writes the word that says what CPU 1 runs |
| power | `pending`, `leverhold` (debug) | the power lever already off when `core` starts: the modules and the card writes wait until it is on again |
| the debug service | `debugon`, `debugnocard`, `mtprestart` (debug) | the debug build's RAM log and USB operations, its start without a card, a restart request no USB host takes |
| the test scenario | `shoot`, `shootwifi`, `shootsensors` (debug) | `[shoot]`: the steps change the look by the user's path, the keys or the Wi-Fi events go down and up; the half-press state against the emulator's own S1 and S2 (one JPEG) |
| the DSP service | `dsp`, `dspoff`, `dsppost`, `dspnew`, `dspgone` | the debug build's bench of the image engine's service: the start, a program loaded and posted (a copy of a release program: the emulator runs no CPU 1), a power-off meanwhile, the post into the firmware's ring, the old `[debug]` keys unknown; a release build has none of it |
| profiles | `prof`, `profedit`, `profmono`, `profalt`, `profaltcase`, `profaltbad`, `profagain`, `profsliders`, `profsafe`, `profback`, `profgone`, `proforder` (debug), `proflater` (debug) | `CREATPRF`'s colour and monochrome profiles in the picture mode menu, their editors and alternative sets, kept across a power-on; a profile's Sharpness and Contrast in the live view and the shot; a start in safe mode without the profile, and the one after it; the module's store gone from the card; the pictures set after the start (`pictures = later`); the profile's sign with `CREATPRF` loaded after `FILMLOOK` (`[debug] emu_load_wait`, an emulator build's: a pause before each file) |
| the film look | `film`, `filmprof`, `filmagain`, `filmlong`, `filmlongagain`, `presets`, `film65`, `filmscope`, `filmbadslot`, `filmfast`, `filmcurve`, `filmfilter`, `filmfav`, `filmfavagain`, `filmfavpass`, `filmfavcrc`, `filmart` | `FILMLOOK` with the bundled presets: its slot, choosing and restoring a preset, long file names, all 32 presets, too many files, the scope setting, a bad slot, fast dials, the tone curve editor, the Color + Level row of black-and-white presets, the favourites row (add, already, full, steps, remove, the last removed, INFO on the Color + Level row, after a restart, a slot's file changed), presets without a cassette picture or with one `core` refuses |
| grain and optics rows | `filmgrain`, `filmgrainagain`, `filmmask`, `filmmaskagain`, `maskcard`, `filmoptics`, `filmopticsagain`, `filmopticsswitch`, `stocksliders` | the grain item and tiles, the tone mask, the release card's settings, the Bloom and Halation rows (and their strengths across a preset change), the camera's own sliders unchanged by the hooks |
| the effects in RAW (debug) | `fxleasecard`, `fxrawlease`, `fxrawmark`, `fxrawcells`, `fxrawoff`, `fxraweffects`, `fxrawhalation`, `fxrawnohalation`, `fxoldhalationkeys`, `fxrawlens`, `fxrawlensnone`, `lensnofxb`, `lensfxb`, `lenspinhole1`, `lenspinhole2`, `lenspinhole4`, `lenszoneplate3`, `lensabsent` | the RAW phase's setup by the settings of `[debug]`: the memory lease, the image engine's programs from the card, Bloom, Halation and the lenses, a missing program or table |
| the effects in RAW (release) | `fx`, `fxnolens`, `fxnoprog`, `fxoff`, `fxlensoff`, `fxoldkeys`, `fxfullcard`, `fxnograin`, `fxemptygrain`, `fxnofxw` | the phase as a release ships it, with the bundle's programs and lens tables: missing ones, `[optics]` off, old keys, a full card, no grain |

The emulator makes no still with the RAW phase's steps (the image engine's jobs do not run there), so these cases check
the setup alone; the steps' plain C parts are checked by the host tests (`make test`).

## 7. Writing a case

The cases are the dictionary `CASES` in `tests/emu/cases.py`: a name and what to put on the card, what to do in the
session and what to expect. A case for your module, for example:

```python
"mymod": {"file": "good", "log": True,
          "modules": {"MYMOD": "good"}, "dirs": ["OMKIT/MYMOD"],
          "card_files": {"OMKIT/MYMOD/DATA.BIN": "build/mymod/DATA.BIN"},
          "ini": ini("[core]", "log_level = debug", "[modules]", "MYMOD = on"),
          "expect": [b"module MYMOD 1.0:", b"MYMOD: ready", b"modules: 1 running, 0 failed"],
          "absent": [b"MYMOD: refused"]},
```

| Key | Meaning |
|---|---|
| `file` | `CORE.BIN` on the card: `good`, a damaged one (`magic`, `sum`, `abi`, `short`, `unaligned`, `empty`, `header`, `long`), `None` for none |
| `log` | whether `core` must write its log (`False` for the loader's refusals) |
| `ini` | `OMKIT.INI` (the `ini()` helper writes lines with CR LF); none: `core` writes its sample |
| `modules` | modules to put into `OMKIT\MODULES`: name and `good` (or `crc`, a damaged copy); a module of `MODULES` in `emu.py` is built by `build`, another one is taken from `build/emu/<kind>/modules/` - build yours there, or give its file with `card_files` |
| `extensions` | extensions to put into `OMKIT\EXT`, from `build/emu/<kind>/ext/` (`EXTENSIONS` in `emu.py` are built by `build`) |
| `dirs`, `card_files`, `card_bytes`, `isp_edits` | folders to make; files from the tree (`card_files`: card path to a path in the tree, `bundle:` for the bundle's files); bytes (`card_bytes`); a preset with its cassette picture taken out or broken (`isp_edits`) |
| `expect`, `absent`, `sequence`, `counts` | log lines (bytes) that must be there, must not be there, must come in this order, must come this many times |
| `keys` | keys pressed after the start, each with its wait in ms, a picture after each |
| `same`, `differ` | pairs of `keys` (from 1) whose pictures must be the same, or must not be |
| `place` | pairs of keys to press (or settings to set, a dictionary) and the tab and page the camera must remember after them, `None` - any; a picture after each |
| `ini_after` | `OMKIT.INI` on the card after the session, every byte |
| `cache_later` | gives the words of `cache_words`' tables written once more while the case runs |
| `cache_words` | gives the firmware words the case's code changes: `core` must write back and drop the line of each, before and after, and no other |
| `sessions` | the cases whose sessions run first on this case's card, in its own folder (`session1-<case>` ...), as earlier power-ons: a case takes no other case's card, and runs alone |
| `safe` | put the image engine's safe program into memory for a debug run too (the effects in RAW need the engine) |
| `debug`, `release` | what the case expects of that kind instead (a dictionary of the keys above); `kinds` limits a case to some kinds |
| the session | `prof`, `film`, `screen`, `draw` and the other keys of `scenario()` drive the camera's menus; `steps` adds steps of your own (see `drive.mjs`: keys, dials, memory reads and writes, screenshots, and the steps `goto` and `pick` below) |

Lines of the debug level are not expected of a release build: the release run leaves out the expected lines that
`cases.debug_line()` names (`DEBUG_LINES`: the lines of the debug level and those a release build does not write at
all, whatever their level in a debug build); a release run that misses an expected line says so in its `hint`. A case of
a feature that only a debug build has (the debug service, the settings of `[debug]`) names `"kinds": ["debug"]`.

**Moving in the menus.** A scenario says where it goes, not how many presses it takes: `cases.goto(item, key)` is the
step `{"goto": {"item": 5375, "cell": 2148, "key": "down", "wait": 1500, "max": 12}}` of `drive.mjs`, which reads the
item under the cursor (the UI's cell 2148) and presses the key until it is the item asked for; `cases.pick(cell,
value, dial)` turns a dial until a cell reads the value. Each logs the values it passed, and a target not reached in
`max` steps is an error of the session (the case fails and says where it went). So a new row in a column breaks only
the cases of its own topic. The look's optics rows are not the UI's items (2148 reads 111 on them, as on the strip):
`cases.optics_row("bloom")` goes to the curve, the stock item before them, and on from there. Moves that are the
subject of a case (the column's wrap, "nothing after the curve") stay single presses. The picture mode strip has no
cell that follows its cursor (111 stays the stored mode while the strip turns), so the cases turn it by detents.

A new case needs a topic: a rule of `tests/emu/tags.py` by its name gives it (`film*` is `filmlook`), or the case
names it (`"feature": "mymod"`); the runner refuses a case without one.

### 7.1. Cases of your own module

Cases of a module that is not part of OMKit do not need a change to `cases.py`: put them into an extension, a Python
file the runner loads when you name it (`--ext FILE`, or `OMK_EMU_EXT=FILE`; several files with `:` between them, `;`
on Windows):

```python
# mymod_cases.py
from pathlib import Path
import cases                                    # the public cases' helpers (ini, press, read ...)

API = 1                                         # the runner refuses another version
HERE = Path(__file__).resolve().parent


def register(r):
    r.source("mymod", HERE)                     # card_files: "mymod:data/X.BIN" is HERE/data/X.BIN
    r.module("MYMOD", lambda ctx: HERE / "build" / ctx.kind / "MYMOD.OMM")   # your build of the run's kind
    r.case("mymod", {"file": "good", "log": True, "modules": {"MYMOD": "good"}, "dirs": ["OMKIT/MYMOD"],
                     "card_files": {"OMKIT/MYMOD/X.BIN": "mymod:data/X.BIN"},
                     "ini": cases.ini("[modules]", "MYMOD = on"),
                     "expect": [b"MYMOD: ready", b"modules: 1 running, 0 failed"]}, feature="mymod")
```

```sh
python3 tests/emu/emu.py run --ext mymod_cases.py --private      # your cases alone
```

| Call | What it adds |
|---|---|
| `r.case(name, spec, tags=(), feature=None)` | a case (the keys of section 7); a name the public cases have is refused |
| `r.source(prefix, folder)` | `card_files` and `ini_file` paths `"<prefix>:<path>"`, from that folder |
| `r.blob(name, fn)` | bytes for `pre_bytes` (`(address, name)`, written into memory before `core` starts): `fn(ctx)` |
| `r.module(name, fn)` | a module for `modules`: `fn(ctx)` gives the path of its `.OMM` of the run's kind (`ctx.kind`) |
| `r.steps(key, fn)` | steps of a case that has this key: `fn(ctx, case, folder)`, before the session's end |
| `r.check(key, fn)` | a check of a case that has this key: `fn(ctx, case, res, reads, log, card, folder)`, after the common ones; it adds to `res` and may set `res["ok"] = False` |
| `r.areas({topic: [patterns]})` | the tree's paths of your topic, for `--changed` |
| `r.tool(name, fn)` | `emu.py tool NAME [ARG ...]`: `fn(ctx, args)`, not a case and not part of a run; `emu.session(ctx, name, case, steps)` runs a session as a case does, without the verdict |

An extension adds and does not change: the public cases stay as `cases.py` has them, and a key of `steps` or `check`
that a public case uses is refused.

## 8. om-emu and our patches

The tests use om-emu at a pinned commit (`tests/emu/patches/UPSTREAM`: the commit, its date and the URL) with our
patches (`tests/emu/patches/series`, in `git format-patch` form):

| Patch | What | Why |
|---|---|---|
| `0001-extra-tasks.patch` | `OM_EMU_EXTRA_TASKS`: task entries the emulator's kernel guard lets start | the loader and `core` start tasks whose code is loaded from the card into RAM, outside the firmware image; the guard starts only tasks it knows and tasks on patched bytes |
| `0002-trip.patch` | `OM_EMU_TRIP`: tripwires at firmware addresses a healthy session never reaches | the emulator models no reset: without them a firmware that asks for a restart (or takes an NMI) would pass unseen. The tests set the wires at the restart request and the NMI handler (`TRIPS` in `emu.py`) |
| `0003-strict-env.patch` | `OM_STRICT` read from the environment again in the player's sessions | since om-emu's data-cache model the player (`bin/play.mjs`, which the tests drive) no longer passes `OM_STRICT` on, and the strict mode was silently off; the tests need it on |
| `0004-dcache-wbinv.patch` | `OM_EMU_DCACHE_WBINV`: the firmware's data-cache write-back of a range is answered at its entry, and every call kept | `core` calls it around each firmware word it writes outside the guarded range (the menu's tables). It polls a CPU register the emulator does not model, and the session stopped there. The emulator has no caches: what they do is for the camera to show. An answer hides a wrong address, so the tests judge the calls (`cache_words`) |

None of them changes anything without its variable.

### 8.1. Checking a newer om-emu

`setup` makes the om-emu folder again whenever it is not the pinned commit with these patches, and `run` refuses one
that is not. To check a newer om-emu before the pin moves, the runner takes another folder explicitly, as it is:

```sh
git clone https://github.com/flatpanda/om-emu ~/om-emu-next          # the commit you want to check
git -C ~/om-emu-next checkout -b omkit <commit>
git -C ~/om-emu-next am "$PWD"/tests/emu/patches/0*.patch           # fix a patch that no longer applies
python3 tests/emu/emu.py setup --other-emu ~/om-emu-next            # the firmware unpacked there; nothing cloned
python3 tests/emu/emu.py run --other-emu ~/om-emu-next              # every case of both kinds (or a choice, 4.1)
make test-emu OTHER_EMU=~/om-emu-next                               # the same three steps
```

With `--other-emu` the runner does not look at the folder's commit or patches. Its runs go to their own folder,
`build/emu/other-emu/<folder's name>/` (the cases' folders, `summary.json`, `history.jsonl`), so the pinned om-emu's
results stay as they were; the builds, the loader and the blank card are shared. Every run says that it was not the
pinned om-emu - a line before the cases and the last line, `emulator tests: ... on another om-emu, NOT the pinned
one: <folder> (<commit>)` - and `summary.json` names the emulator (`"emulator": {"pinned": false, "dir": ...,
"commit": ...}`; a run on the pinned one has `"pinned": true` and the pinned commit).

Compare with the pinned om-emu: a case that fails on the new one only is a change of om-emu to understand before the
pin moves (run it again on the pinned one to be sure). Then write the new commit into `UPSTREAM` and the patches
(`git format-patch`) into `tests/emu/patches/`; the next `setup` makes the default folder again from them.

om-emu is licensed under the MIT licence (its text is in [NOTICE](../NOTICE)); it is not part of OMKit and is cloned by
the tests.
