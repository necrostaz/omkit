# Troubleshooting

What to check when OMKit does not do what you expect, how to go back to the camera's own behaviour, and what to send
with a bug report. Almost every answer starts in the log: `OMKIT\LOG\CORE.LOG` on the card, read on a computer.

| Section | Problem |
|---|---|
| [1](#1-the-log-first) | Reading the log |
| [2](#2-omkit-does-not-start-or-a-module-does-not-load) | OMKit does not start, or a module does not load |
| [3](#3-a-preset-does-not-appear) | A preset does not appear |
| [4](#4-an-effect-did-not-apply) | Bloom, Halation or the lens did not apply to a still |
| [5](#5-a-still-takes-longer-to-save) | A still takes longer to save |
| [6](#6-the-camera-hangs-or-restarts) | The camera hangs or restarts |
| [7](#7-preset-edits-were-reset-after-an-update) | Preset edits were reset after an update |
| [8](#8-going-back-to-the-cameras-own-behaviour) | Going back to the camera's own behaviour |
| [9](#9-reporting-a-bug) | What to send with a bug report |

The install guide has a short table of its own for the install and the firmware tool
([install.md section 10](platform/om5m2/fw1100/install.md#10-troubleshooting)).

## 1. The log first

- `core` writes `OMKIT\LOG\CORE.LOG` at every power-on. Each power-on starts with a header line
  `======== OMKit core <version> release (<branch>@<commit>), ...`: the version and the build of `core` that ran.
- The lines after it: `config OMKIT.INI` (or how the settings were found, [config.md section 1](config.md#1-where-the-file-comes-from)),
  one line `module NAME <version>: ...` per module, `modules: N running, M failed`, then the modules' own lines
  (`FILMLOOK: ...`) and those of the effects (`fx: ...`, `lens: ...`).
- After the modules, two lines tell who runs what: `core: services: profiles CREATPRF, look FILMLOOK, ISP FILMLOOK,
  grain FILMLOOK` and `core: effects in RAW on, DSP on, the look's job hooks in; spare memory U of S used; arena U of S
  used`. A service no module took shows `-`; `effects in RAW off` and `DSP off` with `spare memory untouched` mean nothing of
  the effects was set up (no module owns the look, or `[optics] effects = off`).
- The file holds the power-ons one after another and is never cut by OMKit: the newest power-on is at its end. Delete
  it on the computer now and then; the next start makes a new one.
- A release logs the start, the modules, the presets, what the user chooses, warnings and errors - a few lines a
  session. `log_level = debug` exists in a debug build only ([config.md section 3](config.md#3-core)).
- `core` writes the log in portions, at least every 1 s (a warning or an error at once) and at the power-off, but not while the camera writes the card
  ([architecture.md section 7.3](architecture.md#73-log)). Read it with the camera switched off. After a crash or a
  battery taken out, what was written stays and the next start continues the same file; the last seconds before it may
  be missing.

## 2. OMKit does not start, or a module does not load

| What you see | Cause and what to do |
|---|---|
| No `OMKIT\LOG` folder, the camera works as stock | `core` did not run. Check: the folder is named `OMKIT` and is at the root of the card; it holds `CORE.BIN`; the loader patch is installed and the camera runs the firmware version the release is for (an official firmware update removes the patch). `core` built for another firmware stops at once and writes nothing ([install.md section 5](platform/om5m2/fw1100/install.md#5-put-omkit-on-the-card), [architecture.md section 8](architecture.md#8-failure-handling)) |
| No new power-on in the log, although the card is right | The start was not a full one: switching the camera on again within about 2 s of switching it off cancels the power-off, and with the USB cable in, the lever only stops the camera and lets it charge. Unplug the cable, switch off, wait a few seconds, switch on. OK held at power-on also starts the camera without OMKit |
| `config: no OMKIT.INI, template written, defaults used` | There was no `OMKIT.INI`. The file `core` writes then turns **no** module on: copy the release's `OMKIT.INI` back, or add `NAME = on` under `[modules]` ([config.md section 4](config.md#4-modules)) |
| No line `module NAME ...` for a module | It is not turned on: `NAME = on` under `[modules]`, and no `enabled = off` there |
| `module NAME: no file MODULES\NAME.OMM` | The module's file is missing from `OMKIT\MODULES\` |
| `module NAME: needs a newer core API, not loaded` | The module is newer than `CORE.BIN`. Update `CORE.BIN` and the files of `MODULES` together, from one release |
| `module NAME: <other reason>, not loaded` | The file is damaged or not a module (checksum, sizes, format): copy it again from the release |
| `module NAME: the name is core's (its folder, INI section or store), not loaded` | The name is one `core` keeps for itself ([config.md section 4](config.md#4-modules)): rename the module and rebuild it |
| `module NAME: module_init returned N, unloaded` | The module refused to start; its own lines just before say why (for FILMLOOK, for example, a `slot` that is not allowed or another module holding the colour tables) |
| `config: [modules] NAME = value, expected on or off` | A value other than a switch: the module is not loaded |
| `start record: the last start stopped in NAME: tried again` | The last start went down while NAME loaded or started (or while the camera ran up to the next one), without a power-off. It is tried once more |
| `module NAME: off (the start record), not loaded` (or `extension NAME: ...`), with `start record: a second start stopped in NAME: off from now on`, later `start record: NAME is off: two starts stopped in it` | Two starts went down there with no completed start in between, so `core` leaves that file out. To try it again: copy a new version of the file, update `CORE.BIN`, or switch the camera on once with the safe key held (om5m2: **INFO**, held from switching on until the normal screen is there). That start loads no extension or module and forgets every "off"; the next start loads them all again ([extensions.md section 6](extensions.md#6-safe-mode-the-start-record)) |
| `start record: core's event hooks is off: ...` and `event NAME: hook not installed (off by the start record)` | Two starts went down while `core` put its own event hooks in. The modules run without their events. A new `CORE.BIN` or a start with the safe key held tries them again; report it (section 9) |
| `start record: ... *PROF ...` and `profiles: the last run's ... profile N not set at the start (the start record)` | Two starts went down while `core` set the last run's picture profile. The profile now comes a little later, with CREATPRF, so only a shot right after power-on is without it. A new `CORE.BIN` or a start with the safe key held tries it again; report it (section 9) |
| `config: N lines not understood, first at line L` | A line of `OMKIT.INI` is not `key = value`, a section or a comment. There are no comments at the end of a line ([config.md section 2](config.md#2-file-rules)) |

## 3. A preset does not appear

FILMLOOK lists the `.ISP` files of `OMKIT\FILMLOOK\` at power-on. The line `FILMLOOK: N presets in OMKIT\FILMLOOK\`
counts what it found; a file it skipped has a line of its own with the reason
([modules/filmlook/README.md section 8](modules/filmlook/README.md#8-log-lines)).

| Check | Rule |
|---|---|
| Folder | `OMKIT\FILMLOOK\`, not a folder inside it |
| Name | an 8.3 name, or a long name of up to 39 printable ASCII characters (with `.ISP`), not starting or ending with a dot or a space. Longer names and other characters are skipped: `FILMLOOK: file_list(*.ISP): N names skipped (...)` |
| Size | under 16 KiB; an empty file is skipped |
| Content | the `.ISP` format for this platform, with intact CRCs: `FILMLOOK: NAME: <reason>, skipped` ([formats/isp.md](formats/isp.md)) |
| Count | at most 64 presets. With more files only 64 are listed, which ones depends on the folder's order on the card, and the log warns |
| `presets =` | when `[FILMLOOK] presets` is not empty, only the files it names are shown, in its order; a missing file gets `FILMLOOK: NAME: cannot open (in OMKIT\FILMLOOK\)` |
| Shown as | the profile name inside the file, not the file name: a preset may appear under another name than you expect |
| Where | only in the film look's column of the picture mode screen, in the place of its slot (i-Enhance by default); the look and a CREATPRF profile exclude each other |

The rules in full: [modules/filmlook/README.md section 4](modules/filmlook/README.md#4-preset-files) and
[section 9](modules/filmlook/README.md#9-limits).

## 4. An effect did not apply

Bloom, Halation and the lens are made on the camera's image engine from the RAW, after the shot. **Live view never
shows them**: check the still in playback or on the computer.

### 4.1. Which stills get them

A still gets them only when all of these hold ([modules/filmlook/optics.md section 3](modules/filmlook/optics.md#3-what-the-pictures-get)):

- it was taken with the film look, and its preset has Bloom or Halation above 0, or a lens other than Off. **Every
  preset starts at 0 and Off**;
- it is a JPEG: a RAW file never gets them, of RAW+JPEG only the JPEG, of RAW alone nothing;
- it is a still of one frame: never on multi-frame shots (High Res Shot, Live ND, Pro Capture and the like) or video;
- a preset with grain was not taken with `[grain] mask = off` ([config.md section 5](config.md#5-grain)).

### 4.2. The power-on lines

| Line | Meaning |
|---|---|
| `fx: effects in RAW: Bloom, Halation, lens on (N variants); the look's strengths` | ready |
| `fx: effects in RAW off: REASON` | none this power-on; REASON says why, for example `their programs (OMKIT\DSP) not on the card or not loaded` |
| `fx: effects in RAW not set up: no module owns the look ([optics] effects alone does nothing)` | FILMLOOK is not loaded or did not start (section 2): the effects come with it |
| `... Bloom not loaded`, `... Halation not loaded` in that line | the programs of that effect are missing or failed their checks |
| `fx: the lens's programs (OMKIT\DSP: FXW, FXH, FXL) not all on the card or not loaded: ...` | no lens on any still; Bloom and Halation as usual |
| `lens: TYPE: N of 4 variants ...` | a lens table read; a type without a line is not offered |
| `dsp: FILE: ...`, `fx: FILE not loaded` | a file on the card that failed its checks: copy it again from the release |
| `look: optics rows off (the effects in RAW off: [optics] effects)`, `FILMLOOK: optics rows: off (optics or enable_edits)` | no Bloom and Halation rows: `[optics] effects = off`, or in `[FILMLOOK]` `optics = off` or `enable_edits = off`; no lens item also with `[optics] lens = off` or `[FILMLOOK] lens = off` ([modules/filmlook/optics.md section 1](modules/filmlook/optics.md#1-turning-them-on)) |

**Missing files.** The effects need the programs in `OMKIT\DSP` (`.DSP`) and the lens tables in `OMKIT\LENS` (`.LNS`).
A release carries them all; an update from an earlier release must copy both folders. Which file serves which effect,
and what goes without it: [config.md section 6](config.md#6-optics). A preset whose lens table is gone from the card
shows the lens item Off, and its stills go without the lens.

### 4.3. The lines of each still

| Line | Meaning |
|---|---|
| `fx: still: Bloom B, Halation H, lens L; T ms` | made, and how long it took |
| `fx: a still without effects: REASON` | the still went without them; `no lease: ...` - the camera had no room in its image memory, for example in a long burst of RAW+JPEG |
| `fx: STAGE left out: REASON`, `fx: lens: REASON`, `fx: a stage failed (STAGES): REASON` | a part of the effects was left out or failed |
| `fx: lens not on the card (its table in OMKIT\LENS): ...` | the preset's lens type has no table on the card |

The full list: [modules/filmlook/optics.md section 5](modules/filmlook/optics.md#5-log-lines).

### 4.4. The flag in EXIF

With `exif = on` in `[FILMLOOK]`, every JPEG of the look carries a text in its EXIF UserComment (the preset, its CRC,
its edits, [modules/filmlook/README.md section 7](modules/filmlook/README.md#7-exif-text-exif--on)). A still that asked
for Bloom, Halation or a lens ends that text with the result of the effects, in its last 9 characters
([modules/filmlook/optics.md section 5.1](modules/filmlook/optics.md#51-the-result-in-exif)):

| Text | Meaning |
|---|---|
| ` RAWFX=ok` | every effect the still asked for was made |
| ` RAWFX=30` | a stage of the effects failed |
| ` RAWFX=31` | a stage was left out: its program not loaded, or no room for it |
| ` RAWFX=32` | the lens was refused: its table or a program of the lens is not on the card, or the camera could not make it |
| ` RAWFX=08` | the still went without the effects: no room in the camera's image memory (`no lease` in the log) |
| ` RAWFX=NN`, another number | the still went without the effects, or a fault came after they were made; the log line of that still says why in words |
| no ` RAWFX=` | the still asked for nothing (strengths 0, lens Off), or it is not a still of the look |

Any EXIF reader shows the UserComment. Of a RAW+JPEG press the ORF carries the same text: it describes the JPEG. Leave
`exif = off` when you are done checking.

## 5. A still takes longer to save

- **A still with effects is written later.** The image engine needs about 0.3 to 0.6 s more per still for Bloom,
  Halation and the lens. The log gives each still's time: `fx: still: ...; T ms`. Bursts are taken at the usual rate and
  only written more slowly ([modules/filmlook/optics.md section 4](modules/filmlook/optics.md#4-limitations)).
- A still that asks for none of them (strengths 0, lens Off) is not held for them. To shoot without the wait, choose a preset without
  effects, set its rows to 0 and its lens to Off, or turn the effects off for good with `[optics] effects = off`.
- Multi-frame shots and video never get the effects, so they are not slowed by them.
- In a long burst of RAW+JPEG that fills the camera's buffer, stills may go without the effects (section 4.3) rather
  than wait.

## 6. The camera hangs or restarts

1. **Get the camera back.** If it does not respond, take the battery out. If it restarts again and again, take the
   battery out, take the card out, put the battery back: without the card nothing of OMKit runs
   ([install.md section 10](platform/om5m2/fw1100/install.md#10-troubleshooting)).
2. **Keep the evidence before you change anything.** Copy from the card to the computer:
   - `OMKIT\LOG\CORE.LOG`. The run that went down is kept, and the next start continues the same file with the warning
     `the previous run ... did not end with a power-off: a reboot, a crash or the battery taken out`. The lines of the
     run that went down are just before that start's header line (section 1: its last seconds may be missing);
   - `OMKIT\OMKIT.INI`;
   - the last pictures taken before it, if the problem came while shooting.
3. **Run without OMKit until it is solved** (section 8), or without the module that seems to cause it: `NAME = off`
   under `[modules]`. A module or extension that brings the camera down while it starts is left out on its own after
   two such starts (section 2, the start record); one that crashes it later, while the camera runs, is not. To
   start once with nothing of the modules, hold the safe key (om5m2: INFO) from switching on until the normal screen
   is there.
4. Report it (section 9), with what you did right before: the picture mode and preset, the drive mode, the file format,
   a sleep, a power-off, a cable.

## 7. Preset edits were reset after an update

FILMLOOK keeps each preset's edits (tone curve, grain, Bloom, Halation, lens) under the preset's file name **and the
CRC-32 of the whole file**. When an update brings a changed file of a bundled preset, its CRC changes, and at the next
power-on its edits are dropped with the line `FILMLOOK: FILE: the file changed, its edits dropped`. Set them again.
Presets whose files did not change keep their edits; the release's `CHANGELOG.md` names the presets it changes.

Edits are also dropped or put aside when ([modules/filmlook/README.md section 6](modules/filmlook/README.md#6-what-is-kept-and-when-edits-are-dropped)):

- the file is renamed: the edits stay in the store under the old name and come back with it;
- you go back to an older FILMLOOK that does not know the newer format of the edits: it drops them, all of them, with
  `edits of an older FILMLOOK dropped` ([modules/filmlook/optics.md section 4](modules/filmlook/optics.md#4-limitations));
- `save_preset_edits = off`: edits last only while their preset stays chosen.

Your own settings in `OMKIT.INI` are not kept by an update either: the release's file replaces it, and your changes
go back in by hand ([install.md section 6](platform/om5m2/fw1100/install.md#6-updating-omkit)).

## 8. Going back to the camera's own behaviour

For one power-on, without a computer: hold OK while switching on and keep holding it for a few seconds; the loader
skips OMKit. **First make sure the card has no firmware update file in `DCOLYMP`**, or OK starts the firmware update.

For good, or until the problem is solved, with the card in a computer:

- take the card out, or use a card without an `OMKIT` folder; or
- rename the card's `OMKIT` folder to a name that does **not** start with `OMKIT` (for example `NOOMKIT`), or
  `OMKIT\CORE.BIN` to a name that does not start with `CORE.BIN` (for example `NOCORE.BIN`). The camera's file system
  may match a long name by its start, so `CORE.BIN.OFF` is not safe. Renaming the folder back brings everything back,
  settings, stores and log included.

Then make a **full start**: switch the camera off and let it power off completely before switching it on again (on
again within about 2 s cancels the power-off). **With the USB cable in, the power lever does not restart the camera**:
with a charging source the camera only stops and charges, and the lever brings it back without a new start, so OMKit
keeps running. Unplug the cable before you switch off, or take the battery out.

Removing the loader patch itself means installing the official firmware:
[install.md section 8](platform/om5m2/fw1100/install.md#8-going-back-to-the-stock-firmware).

## 9. Reporting a bug

Open an issue at https://github.com/necrostaz/omkit/issues with:

| What | Where |
|---|---|
| the OMKit version | the release ZIP's name, or the header line `======== OMKit core ...` of the log |
| the log | `OMKIT\LOG\CORE.LOG`, at least the power-on with the problem and the one after it |
| the settings | `OMKIT\OMKIT.INI` |
| the card's files | the list of `OMKIT\` and its folders (names and sizes), especially your own presets and anything not from the release |
| a still that shows it | the JPEG taken with `exif = on` in `[FILMLOOK]` (section 4.4); the ORF too, if RAW+JPEG |
| the steps | what you did, in order: picture mode and preset, drive mode (single, burst, a multi-frame mode), file format, sleep, power-off, a USB cable; whether it happens again |
| the preset | your own `.ISP` file, if the problem is about a preset that is not in the release |

An issue is public: look through the files before you attach them.
