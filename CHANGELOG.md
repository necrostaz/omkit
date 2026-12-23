# Changelog

All notable changes to OMKit are listed here, newest first. Each release has its own section; the section of a release
is also the text of its GitHub release. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and OMKit uses [semantic versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.4.0] - 2026-12-23

### Added

- **Color + Level for black-and-white film looks.** A black-and-white preset gets a row right after the look's item with
  the camera's colour filters of its Monotone mode - yellow, orange, red, magenta, blue, cyan, green and green-yellow, at
  levels 1..3 - placed in front of the film: the film's own mix of the channels, its tone curves and toning stay, and the
  picture stays black and white ([docs/modules/filmlook/README.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/README.md#23-the-editors)).
  - As in the camera: the rear dial steps the filter, the front dial the level; a long OK takes the filter off.
  - The row comes and goes at once when a dial steps between a colour preset and a black-and-white one; the cursor stays
    on the look's item.
  - The filter is kept per preset with the other edits; with `exif = on` the JPEG's UserComment carries ` l=FILTER,LEVEL`.
  - A filter stored by an earlier FILMLOOK had another meaning and is read as no filter.
- **Favourites of film looks.** INFO on the look's item keeps the preset with all its edits (the curve, the filter, the
  lens, Bloom, Halation, the grain) as a favourite; a heart row above the look's item, shown once there is one, steps
  the favourites with both dials as the look's item steps the presets, and INFO on it removes the one shown
  ([docs/modules/filmlook/README.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/README.md#26-favourites)).
  - A favourite is laid over the look only while the cursor is on its row: it changes neither the preset chosen on
    the look's item nor any preset's own edits. Moving the cursor to any other row brings that working set back
    exactly as it was; the other rows show the favourite's values while the cursor is on the row and the working set's
    after.
  - The cursor onto the row shows a favourite at once - the one equal to the working set, else the one chosen last, else
    the first - and puts it in force after 0.3 s on the row, so passing over the row to the strip or back changes
    nothing. A dial's click shows the next favourite at once; the one the dial stops on is put in force 0.3 s after the
    last click, so a fast turn passes the others by.
  - The menu closed or the camera turned off with the cursor on the row: the pictures are taken with the favourite and
    its name is in the EXIF text; after power-on it is in force again while the cursor is still on the row.
  - Under the cassette, two lines: the heart with "n / N", and a summary of the edits in large type
    (`LSo3 B3 H2 G1 FR2 C`), the lens by its type's code - `M` monocle, `K` kolosov, `So` soft, `P` pinhole, `Z` zone
    plate, `Si` sieve. On the look's item the hint compares the working set with the favourites; "- / N" on the row
    when none equals it.
  - Hints in place of "Reset OK Hold", in the frame of the camera's Reset button: Add, Added (the same set is a
    favourite; also with the list full), Full (the list full, the set none of them), Del. Their words are set in the
    camera's own font of the menu language with the camera's INFO key, built on the camera at start-up and after a
    change of the language; where that is not possible the module's own pictures stand in (the log says which). Every
    hint of OMKit is drawn by one rule and one path; no hint shows nothing in its place, without its frame
    ([docs/platform/om5m2/ui.md](https://github.com/necrostaz/omkit/blob/main/docs/platform/om5m2/ui.md#461-rule-one-look-and-one-path-for-every-hint)).
  - Removing a favourite puts the next one in force; the last one removed, the row goes, the cursor is on the look's
    item and the working set is back. The screen shows each of these, and the row of a first
    favourite, at once after INFO, with no other key or dial
    ([docs/platform/om5m2/ui.md](https://github.com/necrostaz/omkit/blob/main/docs/platform/om5m2/ui.md#47-redraw-after-info)).
  - Up to 10 favourites by default, `favorites = 0..20` in `[FILMLOOK]`; kept across power-offs; a favourite whose
    preset file changed or is no longer among the presets is removed, and so are the last ones added beyond a lowered
    `favorites`.
  - The store file `FILMLOOK.STA`/`.STB` grows to 8704 bytes and is written anew once; FILMLOOK 1.14 still reads it while
    its edits fit its own size.
- **Live ND32 and ND64 (the module LIVEND, experimental).** The camera's Live ND goes past ND16: ND32 (5 EV) and ND64
  (6 EV) join ND2 to ND16 in the ND Number menu, the CP Button Settings and the CP button's cycle, with their own signs
  on the shooting screen; OMKit merges all 32 or 64 frames itself, with shutter speeds up to 60 s as at ND16. ND2 to
  ND16 stay the camera's own; without the card the camera is at ND16 in place of ND32 or ND64
  ([docs/modules/livend/README.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/livend/README.md)).
  Contributed by Sebastien (sgirard84) in #4.
- **Platform extensions (`OMKIT\EXT\NAME.OMX`).** An extension is built for one platform and firmware, may know firmware
  addresses and adds hooks, events and services to `core` without changing it. `core` loads the ones `[extensions]` of
  `OMKIT.INI` names (at most 4) before the modules; every site an extension will change is declared in its file and
  checked before any of its code runs, and a site `core`, another extension or another loader (`OMKIT\CLAIMS.TXT`)
  holds is refused. The log says which extensions are third-party. `EXT` is now a name of `core`'s own. The sample is
  HELLOX ([docs/extensions.md](https://github.com/necrostaz/omkit/blob/main/docs/extensions.md)).
  Contributed by caduceus-omkit (xulfr) in #15.
- **Safe mode.** `core` keeps a record of how far its start got. When two starts stop in the same extension or module
  with no completed start in between, that file is left out from then on and `CORE.LOG` says so. A new version of the
  file or of `core`, or one start with INFO held from switching on until the normal screen is there, brings it back
  ([docs/extensions.md](https://github.com/necrostaz/omkit/blob/main/docs/extensions.md#6-safe-mode-the-start-record)).
  Contributed by caduceus-omkit (xulfr) in #19.
- **Drawing on the picture mode screen (the service `core.draw`).** A module or an extension shows a drawing of its own
  (a `CANI`, checked whole first) on the picture mode strip or on the whole screen; `core` draws it, takes it down when
  the strip is left and puts the camera's own display back. The whole screen needs an extension that keeps the screen's
  keys: the sample is DRAWX
  ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md#414c-drawing-on-a-screen-coredraw)).
  Contributed by caduceus-omkit (xulfr) in #20.
- **The picture mode's events, settings and still values for extensions and modules (om5m2).** The events
  `om5m2.ui_write`, `om5m2.ui_after_write` and `om5m2.ui_read` tell what the camera's own screens do with the picture
  mode; the service `om5m2.settings` writes the picture and white balance settings as the camera's editors do, only
  listed ones with values the camera allows; `om5m2.still` gives a profile's shots a sharpness of their own
  ([docs/platform/om5m2/events.md](https://github.com/necrostaz/omkit/blob/main/docs/platform/om5m2/events.md)).
  Contributed by caduceus-omkit (xulfr) in #21.
- **SDK, API 22:** `nd_steps` gives one module the Live ND steps above ND16
  ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md#413b-live-nd-steps-one-owner)); LIVEND uses it.
  Contributed by Sebastien (sgirard84) in #4.
- **SDK, API 23: services between modules.** A module offers a table of functions under a name of its own
  (`svc_offer`, `<module>.<service>`, in its init) and other modules find it by name and version (`svc_find`), so
  independent modules work together without a new API level. Core keeps a copy of each table, withdraws the offers of a
  module whose init fails (its functions in the copies then return -3), refuses a module named after the platform, and
  lists the services in `CORE.LOG`
  ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md#414a-services-between-modules)).
  Contributed by caduceus-omkit (xulfr) in #7.
- **SDK, API 24: named events.** An extension or the platform's driver declares an event under its own name
  (`<extension>.<event>`), and modules take it with `on_named`, with the phases, priorities and `next()` of `on`
  ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md)). Contributed by caduceus-omkit (xulfr) in
  #15.
- **SDK, API 25: more for the owner of the ISP tables.** `isp_camera_gamma`, `isp_camera_tone` and `isp_mode_base` give
  the camera's own gamma, tone and picture mode choice, the base for a module's curves; a block may carry only the
  sector records' hue shifts and luma additions, and a row of its matrix may sum to 32..512
  ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md)). Contributed by caduceus-omkit (xulfr) in
  #21.
- **SDK, API 26:** `look_favs` gives the favourites row its slots (`omk_look_favs`, with `match_of` - the slot equal to
  each entry with its edits, so a dial's step shows the new entry's hint at once), the group `OMK_EDIT_FAV` brings its
  events (chosen, add, remove, leave: a favourite is an overlay that `OMK_FAV_LEAVE` takes away; `on` tells core at
  power-on which one was in force), and the pictures `OMK_LOOK_PIC_FAV` and the hints 17..20 are new
  ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md#412-film-look-one-owner)).
- **SDK, API 26:** `lens_codes` gives the lens types' short codes for showing, in `lens_list`'s order: the shortest
  start of a type's name that no other type of `core` shares (`M`, `K`, `So`, `P`, `Z`, `Si`), the same whatever lens
  tables are on the card ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md#413a-lens-the-looks-owner)).
  A favourite's summary (`OMK_FAV_SUM`) is 21 bytes now, `omk_look_favs` 552.
- **SDK, API 26:** `look_flags` tells the UI which entries of the look are black and white before the module answers a
  dial's step (`OMK_LOOK_FLAG_MONO`); with it the bit `OMK_EDIT_LEVEL` in `look_edits` shows the Color + Level row of such
  an entry right after the look's item ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md#412-film-look-one-owner)).
  Modules built with this SDK need a `core` with API 26.
- **SDK: `prof_picture` may answer -4, "not now".** A picture set again while the camera is not on its plain shooting
  screen (or, on it, the active profile's sign or control panel cell) is refused instead of being rewritten under a
  screen that may draw it; a first set is never refused
  ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md)). `prof_set` now readies the profile at
  once. Contributed by caduceus-omkit (xulfr) in #18.
- **A hook broker in core.** Core changes the firmware's code and data through one place (`core/hook.c`): a claim of
  sites (jumps, words, regions) is checked whole first, then written all at once under one lock; every byte has one
  owner, the settings the camera saves to flash itself and OMKit's own memory are refused, and sites the firmware puts
  back when it unpacks its code again are written again. Core's own hooks and
  those of the platform extensions go through it
  ([docs/architecture.md](https://github.com/necrostaz/omkit/blob/main/docs/architecture.md#6-hooks)).
  Contributed by caduceus-omkit (xulfr) in #14.
- **A checker of hook sites for module authors (`tools/hookcheck.py`).** Given an MN10300 disassembly listing around a
  proposed site, it reports the whole instructions the five-byte jump displaces, the return address, a jump that crosses
  a 16-byte cache line or a branch into the displaced bytes (Conflict), and control flow among them to read by hand
  (Review); with the firmware image it also lists possible references from elsewhere
  ([docs/build.md](https://github.com/necrostaz/omkit/blob/main/docs/build.md#5-tests)). Contributed by nsud-dev in #17.
- **Test scenario (debug build): `ui:NAME` steps.** A step runs the script `OMKIT\UI\NAME.TXT`: the picture mode
  screen's keys (OK, INFO, MENU, the arrows) and both dials pressed by their own paths, checks of the item under the
  cursor, the film look's entry and a setting, and pictures in between, so that a session without hands can walk the
  screen ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#123-ui-scripts-uiname)).
- **Test scenario (debug build): developing a frame without hands.** A `ui:` script presses the playback button
  (`press play`), waits for a screen (`expect gui V`, `await gui V ms`: say, the picture developed in the playback), so
  a session over USB can have the camera develop a RAW with its RAW Data Edit; `omkdebug.py put` writes new RAW files
  in the camera's own names into `DCIM` with `write = on`, and removes the RAW and JPEG files there named as the camera
  names them ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#123-ui-scripts-uiname),
  [docs/debug.md](https://github.com/necrostaz/omkit/blob/main/docs/debug.md#4-writing-files)). A half-press the
  firmware drops from the key image is pressed again.
- **The start's timing in a debug build's log:** `boot:` lines with each step, each module and the moment core is
  ready. Contributed by caduceus-omkit (xulfr) in #18.
- **Choosing the emulator tests.** `tests/emu/emu.py run` takes `--tag`, `--changed[=BASE]`, `--smoke`, `--failed` and
  `--dry` (`make test-emu TAGS=... CHANGED=...`): the cases of a topic, of what a branch changed, the ones that failed
  last; each run leaves `build/emu/summary.json`. Topics and areas are in `tests/emu/tags.py` and `tests/areas.py`.
- **Choosing the host tests.** `make test ONLY=filmlook,fx` runs the host tests' groups of those topics alone, `make test
  CHANGED=develop` those of the topics a branch changed (`tests/areas.py`, docs/build.md).
- **Checking a newer om-emu.** `tests/emu/emu.py setup|run --other-emu <folder>` (`make test-emu OTHER_EMU=<folder>`)
  runs the cases on an om-emu folder as it is, not the pinned one, in a folder of its own; every run and its
  `summary.json` say so (docs/emulator.md 8.1).
- **Cases of your own module.** An extension file (`OMK_EMU_EXT` or `--ext`) adds cases, card sources, modules, checks
  and tools to the emulator tests without a change to `cases.py` (docs/emulator.md 7.1).
- **More emulator cases.** 130 cases now (88 before): the image engine's service bench (`dsp`, `dspoff`, `dsppost`,
  `dspnew`, `dspgone`, on a copy of a release program), the test scenario (`shoot`, `shootwifi`,
  `shootsensors`), a restart request without USB (`mtprestart`), a profile's Sharpness and Contrast (`profsliders`),
  cassette pictures missing or refused (`filmart`), the optics rows across a preset change (`filmopticsswitch`), the
  hints' frame with the touch panel off (`filmframe`), the hints from the module's pictures (`filmhintfb`), a touch
  on the hint (`filmtouch`) and a whole-screen drawing left for a row of the look (`drawrow`).

### Changed

- **Versions: core 1.48 (module API 26), CREATPRF 1.8, FILMLOOK 1.15, LIVEND 1.0 (new).** The modules need the
  `core` of this release: update `CORE.BIN`, the files of `MODULES` and `OMKIT.INI` (it turns LIVEND on) together.
- **The last profile is in force from `core`'s start.** `core` keeps the picture profile in force itself and sets it
  before the extensions and modules load, so a quick first shot after power-on has it (on a camera from 1.4 to 2.1 s
  on; an earlier shot still has the camera's own picture mode). Not in safe mode, nor with CREATPRF off. Contributed by
  caduceus-omkit (xulfr) in #21.
- **The ISP fitter, player and neurofit render with the camera's own stages.** The camera runs stages of its own on
  every look after the profile's tables - a hue step of greens, a lowering of low chroma in the shadows, a limit of Cb
  and Cr - measured on synthetic RAW frames developed in the camera. The model runs them too, so frames, previews,
  boards and accuracy numbers show what the camera will make of a profile; `"stages": false` in a render request shows
  the tables alone ([docs/apps/isp_fitter.md](https://github.com/necrostaz/omkit/blob/main/docs/apps/isp_fitter.md#71-what-the-cameras-colour-path-offers)).
- **The fitter fits through those stages, weighs skin tones and foliage and tries three starts** (fitter version
  1.0-75936a1a). The tables make up 65 % of the camera's lowering of shadow chroma; skin tones, near-neutrals and foliage
  get their own training patches - the foliage ones keep grass and leaves from going dark and olive; the best of three
  starts is kept. On a bench of 50 looks: photographs 0.15 dE better over the corpus, shadows 0.32, greens 0.29, skin
  tones 0.12, no look worse by more than 0.13. A fit takes about three times as long as one start would; the fit's own
  arithmetic is about twice as fast, with the same tables to the bit
  ([docs/apps/isp_fitter.md](https://github.com/necrostaz/omkit/blob/main/docs/apps/isp_fitter.md#75-the-cost-and-the-optimiser)).
- **The ISP model takes each shot's own camera matrix.** A RAW frame runs through the S+80 matrix of its own MakerNote,
  which follows the white-balance preset, instead of the matrix of one preset; after quantisation the fitter polishes the
  curves and k once more as the camera stores them.
- **31 of the 32 bundled FILMLOOK presets are refitted with that fitter** from the same sources, names and cassettes;
  the black-and-white ones keep their black level as before. On nine real frames the median dE to each look falls from
  0.96 to 0.78 (greens 1.13 to 0.89, skin tones 1.08 to 0.89), and developments of a synthetic frame in the camera
  confirm the gain in every group. Kodak Portra 400 is refitted once more against its own development of that frame:
  0.06 dE closer to the look over the frame, no group worse. Psychedelic Solarisation is unchanged.
  - **Copying the new set drops the camera's edits of those 31 presets** (the tone curve, the grain, Bloom, Halation,
    the filter) and the favourites made of them: the camera keeps edits by file name and file CRC, and every refitted
    file is a new file ([docs/modules/filmlook/presets.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/presets.md#5-installing-the-set)).
    Note the edits you want to keep before you copy the set; your own `.ISP` files are not touched.
- **Sharper captions under the film look's cassette.** "n / N" under the cassette, and under the grain and lens items'
  drawings, is set in a digit face of its own (10 px high, its strokes whole pixels, 7 px under the cassette) on whole
  pixels, sharp where the small one was blurred; a preset without a cassette picture has it under its rectangle now,
  not inside. The captions under the cassettes follow one rule
  ([docs/platform/om5m2/ui.md](https://github.com/necrostaz/omkit/blob/main/docs/platform/om5m2/ui.md#431-rule-the-captions-under-the-cassettes)).
- **Faster emulator tests.** A session ends when the emulator does, not three seconds later; `OMK_EMU_WORK` moves the
  tests' folder to a fast disk (under WSL: the Linux disk). A short case takes about half the time it did.
- **One emulator at a time.** The emulator tests hold a lock for each session and stop, or wait with `--wait`, while
  another session runs on the machine.
- **Emulator cases stand alone.** A scenario moves in the menus by item (`drive.mjs` steps `goto` and `pick`), not by a
  count of presses, so a new row breaks only the cases of its topic; a case of several power-ons runs them all on its
  own card (`sessions`, instead of `reuse` of another case's card); a release run no longer reads the debug run's log
  (the debug lines are the static list `DEBUG_LINES`); `cases.py` keeps no globals.
- **A faster start with many grain containers.** Core keeps the headers of the grain containers in one file,
  `OMKIT\STORE\GRAIN.IDX`, so a start reads it instead of every container's header (15-40 ms each). A container is
  known by its name, size and the date and time of its folder record; a changed one is read again, a bad one is skipped
  without a read, and the index is written only when it changes. Deleting it is always safe
  ([docs/formats/grn.md](https://github.com/necrostaz/omkit/blob/main/docs/formats/grn.md)).
  Contributed by caduceus-omkit (xulfr) in #13.
- **A faster start of CREATPRF.** The module's 41 pictures are packed (67408 to 22837 bytes, so core reads and checks a
  third of the bytes at power-on), and the profile in force is set before the pictures. The new key
  `[CREATPRF] pictures = later` (experimental) sets only the active profile's pictures at start and the others after
  core is ready; the default `boot` sets them all at start, as before
  ([docs/modules/creatprf/README.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/creatprf/README.md)).
  Contributed by caduceus-omkit (xulfr) in #18.
- **The log reaches the card sooner.** `CORE.LOG` is written at least every second instead of every 3 s, and a warning
  or an error at the next pass of the core loop (a stream of them at most every 0.25 s), so the last lines before a
  failure are more likely on the card. Contributed by caduceus-omkit (xulfr) in #13.

### Removed

- **`enable_edits` in `[FILMLOOK]`.** The editors of the look's column, the grain and the favourites are always on; the
  key is ignored now. A preset acts exactly as its file while its edits stay at their defaults
  ([docs/modules/filmlook/README.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/README.md#5-settings)).

### Fixed

- **No new colour tables during a half-press.** `isp_override` answers -2 while the camera is in a half-press or a
  transition, where a change of the tables restarted the camera; FILMLOOK tries again right after it and keeps the EXIF
  text of the look that is still on the pictures. Contributed by caduceus-omkit (xulfr) in #21.
- **Contrast of the picture profiles.** A colour or monochrome profile's **Contrast** row had no effect, neither in the
  picture nor in live view: OMKit gave the profile's shot the gradation High Key, whose fixed tone curve the camera takes
  whatever the contrast is (the JPEG's MakerNote also named it High Key). The profile's shot now has the gradation
  Normal, as Natural does, so the contrast chooses the tone curve again. Profile pictures at contrast 0 are a little darker
  than before in the midtones and highlights: that High Key curve no longer lifts them. Also found and fixed by
  Sebastien (sgirard84) in #4.
- **Nothing on the card while USB Storage owns it.** With the camera connected to a computer as USB Storage, core
  and the modules no longer open, list, create or remove anything on the card: `file_open`, `file_list`,
  `file_list_long` give nothing and the stores wait, until the card is the camera's again.
  Contributed by caduceus-omkit (xulfr) in #13.
- **No writes while the camera goes to power-off or sleep.** Core's own writes and `card_busy` now also wait while the
  camera is going down (up to 6 s). Before, a module saving its store or applying settings at that moment could make
  the camera wake up at once instead of switching off. Contributed by caduceus-omkit (xulfr) in #13.

## [0.3.0] - 2026-12-10

### Added

- **Bloom, Halation and lenses made from the RAW.** The film look's effects are now made on the camera's image engine
  from the still's RAW, before the camera develops it, so they pass through the preset's colours and tone curve like
  real light ([docs/modules/filmlook/optics.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/optics.md)):
  - **Bloom** - the glow of a diffusion filter, with a long faint tail; a higher strength is brighter and wider;
  - **Halation** (new) - a red to orange ring with a warm core around lamps, flames and glints; red lamps and neon give
    the strongest. A small lamp gets a visible ring, a large window no more than its own light;
  - in the RAW a lamp is brighter than a white wall, so sunlit white surfaces no longer get a halo as a lamp does.

  The rows **B** and **H** keep their place and their strengths 0..5 per preset.
- **Lenses.** A new item **L** in the look's column, right after the tone curve, gives each preset the light of a lens:
  - six types, as the item names them - MONOCLE and KOLOSOV (two monocles), SOFT, PINHOLE, ZONE PLATE, SIEVE (a lens
    with a sieve stop); what each looks like: [README](https://github.com/necrostaz/omkit/blob/main/README.md#film-look-filmlook);
  - four variants each, for example an aperture or a pinhole's size;
  - Off by default.

  The front dial chooses the type, the rear dial the variant; a long OK turns it Off. `[FILMLOOK] lens_default`
  gives presets not edited a lens. With `exif = on` the JPEG's UserComment carries ` L=TYPE,VARIANT`. A preset whose
  lens table, or a program of the lens, is gone from the card goes without the lens, with a warning and ` RAWFX=32`.
- **The result of the effects in EXIF.** With `[FILMLOOK] exif = on`, a still that asked for Bloom, Halation or a lens
  ends its UserComment with ` RAWFX=ok`, or ` RAWFX=NN` with the reason when it went without them
  ([docs/modules/filmlook/optics.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/optics.md#51-the-result-in-exif)).
- **New files on the card: `OMKIT\DSP` and `OMKIT\LENS`** - the image engine's programs (14 `.DSP`) and the lens
  tables (6 `.LNS`). Copy both folders with the update; without them the stills get no effects, and the log says so
  ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#6-optics)).
- **What to know about the effects** ([limitations](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/optics.md#4-limitations)):
  - only on the still, never in live view;
  - they do not need the grain: they work with `[FILMLOOK] grain = off` and with no tiles in `OMKIT\GRAIN`;
  - a still with them is written about 0.3 to 0.6 s later; bursts are taken as usual;
  - RAW+JPEG: only the JPEG gets them, the ORF stays the camera's RAW;
  - not on multi-frame shots, video, other picture modes or CREATPRF profiles;
  - when the camera has no room for their work (a long burst of RAW+JPEG), a still goes without them, with a warning
    in the log and its reason in the EXIF flag.
- **A troubleshooting guide**: what to check when OMKit, a module, a preset or an effect does not work, how to read the
  log and the EXIF flag, how to go back to the camera's own behaviour and what to send with a bug report
  ([docs/troubleshooting.md](https://github.com/necrostaz/omkit/blob/main/docs/troubleshooting.md)).
- **Contributing rules** ([CONTRIBUTING.md](https://github.com/necrostaz/omkit/blob/main/CONTRIBUTING.md)): the ways to
  contribute, building and testing in both build kinds, the principles a change keeps (the camera stays stock, the
  release build is only what the user needs, what works keeps working), the rules for modules that share a card, code
  style and licences.

#### For developers

- Module API 21: `lens_list` and `look_lens`, the editor group `OMK_EDIT_LENS`
  ([docs/sdk.md](https://github.com/necrostaz/omkit/blob/main/docs/sdk.md)).
- The debug build's keys of the effects in RAW, `[debug] fx_*`: the effects' settings, the lens set for every still,
  dumps of the stills' bands, a trace, and `fx_wait_ms` to probe the image engine's timeout
  ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#7-debug-debug-build-only)).
- `[debug] dsp_bench` (default `on`): the DSP bench's service at power-on; `off` leaves the image engine to the
  effects in RAW, as a release build ([docs/debug.md](https://github.com/necrostaz/omkit/blob/main/docs/debug.md)).
- **Emulator tests for developers.** `make test-emu FIRMWARE=<file>` runs the loader, `core` and the modules of both
  builds on the camera's own firmware in the om-emu emulator, pinned at a commit with our patches, and checks 84 cases:
  the loader's refusals, settings, modules, profiles, the film look, grain, the optics rows and the effects in RAW. The
  firmware file is not included: you get the official one yourself
  ([docs/emulator.md](https://github.com/necrostaz/omkit/blob/main/docs/emulator.md)).

### Changed

- **The effects in RAW come with the film look.** Their programs, lens tables, image engine service, spare memory and
  the hooks of the stills' jobs are set up only when a module takes the film look (FILMLOOK). Without it nothing of
  them is started and the firmware is not changed for them; `[optics] effects = on` then gets one line, `fx: effects in
  RAW not set up: no module owns the look ...` ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#6-optics)).
- **Log lines of who runs what.** After the modules: `core: services: profiles ..., look ..., ISP ..., grain ...` and
  `core: effects in RAW on|off, DSP on|off, the look's job hooks in|out; spare memory ...; arena U of S used`
  ([docs/troubleshooting.md](https://github.com/necrostaz/omkit/blob/main/docs/troubleshooting.md#1-the-log-first)).
- **Names `core` keeps for itself.** A module named `CORE`, `MODULES`, `LOG`, `STORE`, `GRAIN`, `LENS`, `DSP`, `FX`,
  `OPTICS`, `DEBUG`, `SHOOT` or `OMKIT` is not loaded (one log line), and `tools/mkmod.py` refuses to build it: such a
  module would share a folder, an INI section or the store with `core`
  ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#4-modules)).
- **`[optics]` has two switches: `effects` and `lens`** (both `on`). The tuning of Bloom and Halation is fixed in
  `core`; the keys of 0.2.0 (`layer`, `bloom_*`, `halation_*`, `jobs`, `white` and the others, and the sections
  `[optics.A]`..`[optics.F]`) are no longer read. An `OMKIT.INI` that still has them gets one log line, `config: N keys
  of the optics layer are no longer read ...`, and works as by default; copy the release's `OMKIT.INI`, as for every
  update, or delete those keys ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#6-optics)).
- **The edits of four black-and-white presets are reset by the update.** Tri-X 400, Tri-X 400 HC, Tri-X 400 SHC and
  Double-X 5222 HC have new files (below). FILMLOOK keeps a preset's edits by its file's CRC, so at the first start
  after the update their tone curve, grain, Bloom, Halation and lens edits are dropped, with the line `NAME.ISP: the file
  changed, its edits dropped`. Set them again if you had changed them; the other presets keep theirs.
- **Versions: core 1.47 (module API 21), FILMLOOK 1.14.** FILMLOOK needs the `core` of this release: update
  `CORE.BIN` and the files of `MODULES` together.
- **The film look's column in a new order.** After the look's item and the tone curve come the lens item, the Bloom
  and Halation rows and, last, the grain item (G). Items that are not shown drop out; the others keep this order. With
  every item shown the first page ends with Bloom, and Halation and the grain item are on the second
  ([docs/modules/filmlook/README.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/README.md#23-the-editors)).
  The stored edits are not touched.
- **The dials of the grain and lens items swapped.** The front dial now chooses the grain tile or the lens type
  ("Tile", "Lens", the right label) and the rear dial sets the strength Off, Low, Med, High or the variant Off, 1..4
  ("Level", the left label). A long OK still turns the strength or the variant Off.
- **Black-and-white presets with a better tone.** Tri-X 400 SHC: no tone ripple. Tri-X 400, Tri-X 400 HC, Tri-X 400
  SHC, Double-X 5222 HC: deeper black with a smooth toe, shadow detail kept.

### Removed

- **The CPU's Bloom and Halation of 0.2.0** and their settings: the effects are made from the RAW instead (see Added).
  Their log lines `optics: ...` are gone; the new ones start with `fx:`
  ([docs/modules/filmlook/optics.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/optics.md#5-log-lines)).

### Fixed

- **The build's name for developers.** `make` in a checkout where `git` worked could add a stray `unknown`, or the name
  again, after `branch@commit` in the log's header line and the debug service's answer; it now gives `branch@commit`
  alone.

## [0.2.0] - 2026-11-27

### Added

- **Bloom and Halation on the film look's stills.** Two optical effects, set per preset:
  - **Bloom** - the soft glow of a diffusion filter: bright parts of the picture glow into the darker ones around them,
    with a long faint tail, in the colour of their light;
  - **Halation** - the halo of colour film without an anti-halation layer: lamps, flames and street lights get a red
    edge that turns orange where it is strong, the lamp's own core stays white.

  The look's column has two new rows after the grain item (G): **B - Bloom**, the last item of its first page, and
  **H - Halation**, alone on a second page (step down from Bloom). Each is a slider from 0 (off) to 5, kept with the
  preset's other edits; a long OK sets it back to 0. **Every preset starts with both at 0: the pictures do not change
  until you turn a row up.** Black-and-white presets get both without colour. With `exif = on` in `[FILMLOOK]` the
  JPEG's UserComment carries ` o=B,H`. Everything about them:
  [docs/modules/filmlook/optics.md](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/optics.md).
- **What to know about Bloom and Halation** ([limitations](https://github.com/necrostaz/omkit/blob/main/docs/modules/filmlook/optics.md#4-limitations)):
  - only on the still: live view and the shooting screen never show them - look at the picture in playback;
  - a still with them reaches the card later, about 2.3-2.9 s after the shutter release instead of about 1.6-1.9 s;
    bursts are taken as usual, only written more slowly;
  - RAW+JPEG: only the JPEG gets them. The RAW never does, and the preview inside the ORF (what a computer shows for
    the RAW file) is without them; the camera's playback shows the JPEG, with them;
  - only the film look's stills: not CREATPRF profiles, other picture modes, multi-frame shots or video;
  - in a JPEG a lamp and a white surface in the sun look the same, so sunlit white surfaces get a faint Halation edge
    too, and an underexposed lamp gets none.
- **Settings for Bloom and Halation** in the new `[optics]` section of `OMKIT.INI`. The layer is on by default, with
  the tuning OMKit is released with (the release's `OMKIT.INI` spells it out); `layer = off` removes the effects and
  their rows, and the other keys tune both effects for all presets ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#6-optics)). Each still
  with a strength above 0 gets one line in the log: `optics: job N: Bloom B, Halation H, ...`.

#### For developers (debug build)

The published release is a release build (see Changed); the items below are in a debug build of `core` only, built
from the source with `make BUILD=debug` ([docs/build.md](https://github.com/necrostaz/omkit/blob/main/docs/build.md#35-release-and-debug-builds)), and their settings
are read only there:

- **The debug service**, off by default: with `[debug] enabled = on` the log and snapshots of the camera's tasks also go
  to RAM that survives a reset, and `tools/omkdebug.py` reads them, and the card's files, over USB in the MTP mode, also
  after a crash; with `write = on` it updates files of the `OMKIT` folder, each checked by a CRC-32 read back from the
  card ([docs/debug.md](https://github.com/necrostaz/omkit/blob/main/docs/debug.md), with its security notes).
- **The test scenario** `[shoot]`: a series of pictures without the user, `core` pressing the shutter button and
  choosing a preset or a profile before each step
  ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#12-shoot-the-test-scenario-debug-build-only)).
- **Test sessions over USB**: the computer restarts the camera by the firmware's own reboot request, gives it a one-shot
  scenario `OMKIT\SHOOT.RUN` ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#121-one-scenario-at-the-next-power-on-omkitshootrun)) and
  reads the build that runs; `omkdebug.py session` does a whole session, `--hands-free` with the USB cable kept as
  charge only and a restart at the end ([docs/config.md](https://github.com/necrostaz/omkit/blob/main/docs/config.md#122-without-hands-hands_free--on-in-shootrun),
  [docs/debug.md](https://github.com/necrostaz/omkit/blob/main/docs/debug.md#6-a-test-session)).
- The log's `debug` level, the task dumps (`[core] taskdump*`), the probes of the camera's state, the rescue of a camera
  stuck with the lever off (`[core] power_rescue`) and the test keys of `[grain]` and `[optics]`.
- Two build kinds of `core` and the modules: `make BUILD=release` (the default) and `BUILD=debug`;
  `tools/buildcheck.py` checks that a release image has nothing of the debug build. A module writes its debug lines
  with `OMK_LOG_D`, compiled into its debug build only. The image of `core` with its stack may now end at `0x634b0000`
  (was `0x63490000`).
- `card_busy` (API 19) also answers 1 while the camera is in a half-press, as `core` holds its own writes then.

### Changed

- **Updating copies `OMKIT.INI` too.** A new release's `OMKIT.INI` may have new settings (this one: the `[optics]`
  section) and may no longer have old ones, so the card's own file is no longer kept: if you changed settings, save
  your `OMKIT.INI` first, copy the release's one with the other files, then make your changes again in it, with care,
  at the matching places ([install guide](https://github.com/necrostaz/omkit/blob/main/docs/platform/om5m2/fw1100/install.md#6-updating-omkit)).
- **Versions: core 1.46 (module API 20), CREATPRF 1.6, FILMLOOK 1.13.** Both modules need the `core` of this release:
  update `CORE.BIN` and the files of `MODULES` together (on the core of 0.1.0 they are not loaded - `needs a newer core
  API` in the log - and the camera works without them).
- **A release is a release build.** Its `CORE.BIN` and modules have only what the user needs; the development code is
  not in them at all. The log's first line names the build: `======== OMKit core 1.46 release (...)`. The debug build's
  settings in an `OMKIT.INI` of 0.1.0 only give warnings: `log_level = debug` is taken as `info`; `[core]
  core_events`, `fw_cache_inv` and `taskdump*` get `config: [core] KEY unknown`. The file needs no edit.
- **No card writes of OMKit in a half-press.** `core` keeps its log and store writes out of a half-press or a change of
  the camera's state (up to 6 s, and 0.5 s after it), as it keeps them out of a picture being written. It reads the
  camera's state from memory, once every quarter of a second, and no hardware register.
- **A reset during a card write no longer breaks the card's volume.** The stores' copies have a fixed length
  and are rewritten in place, so a save changes neither the FAT nor the allocation bitmap nor more than one directory
  entry, and the log is no longer removed and made again at every start. Before, a reset in the middle of a save could
  leave a half-written directory entry set in `OMKIT\STORE` (Windows hid the folder until `chkdsk /f`). The copies of an
  older core are made again once, in the new length, at their first save; the settings in them are kept.
- **One log for all power-ons.** `OMKIT\LOG\CORE.LOG` is appended to from one start to the next; each power-on begins
  with a header line - the build, the run id, the camera clock's date and time - and a line with the versions of the
  loaded modules. The log is written through an open file, so an append costs the same however long the file is. OMKit
  never cuts it: delete it on the computer when it gets long. `run_logs` is gone (ignored if still in `OMKIT.INI`); old
  `XXXXXXXX.LOG` files are left on the card.
- **FILMLOOK stores each preset's Bloom and Halation strengths with its edits** (a new format of the stored edits).
- **Going back to 0.1.0**
  ([docs/platform/om5m2/fw1100/install.md](https://github.com/necrostaz/omkit/blob/main/docs/platform/om5m2/fw1100/install.md#6-updating-omkit)): copy its `CORE.BIN`
  and modules as for an update. The `core` of 0.1.0 reads the stores of this one as they are and does not read
  `[optics]`; its FILMLOOK (1.12) does not know the new format of the edits and drops them - tone curve and grain too -
  for every preset edited since the update.

### Fixed

- **A camera that did not switch off with the power lever**
  ([issue #2](https://github.com/necrostaz/omkit/issues/2)): in the viewfinder the camera could stay on, live view
  running, until the battery was taken out. On the camera this no longer happens with the release build of this
  version, which reads none of the camera's display registers (0.1.0 read one at every pass for a diagnostic line); the
  exact mechanism is not proven. Also, while the lever is off and the camera still runs, `core` now writes nothing to
  the card (before, it wrote the log again 5 s after the lever, just when the battery may be taken out).
- **A store whose file was removed while the camera was on** (another card put in, files deleted over USB) is made
  again at its next save; before, its saves failed until the next power-on.

## [0.1.0] - 2026-11-20

First public release, for the OM SYSTEM OM-5 Mark II on firmware 1.1.

### Added

- **OMKit core.** The camera is flashed once with a small loader patch; from then on the OMKit core and its modules
  load from the `OMKIT` folder on the SD card. Settings live in `OMKIT/OMKIT.INI` (the release's file has the bundled
  modules on), and every start writes a log to `OMKIT/LOG`. Taking the card out, or holding OK at power-on, starts the
  camera without OMKit.
- **Creative profiles (CREATPRF).** Three colour and three monochrome profiles in the picture mode strip, with their
  own icons. They are edited on the camera in their own editor column: Color/Vivid (the saturation of 12 hue sectors),
  the tone curve (highlights, mid tones, shadows), sharpness and contrast; for monochrome also the colour filter and its
  level, shading, grain and toning. The profiles apply to stills, live view and video recorded from the still modes.
  Ready-made community profiles (JPEG files) load into the camera over USB with OM Workspace.
- **Film look (FILMLOOK).** A film look in the place of one stock picture mode (i-Enhance by default). The dials step
  through presets (`.ISP` files on the card) and every preset shows its own cassette picture. 32 bundled presets, from
  Kodak Portra, Ektar, Kodachrome and Tri-X to Fujifilm and Ilford stocks, cinema films and a few looks of their own;
  add your own by copying `.ISP` files to the card. A tone curve editor per preset, kept across power-offs. Film grain
  on the stills: 11 grain tiles in four strengths (Off, Low, Med, High), weaker in the shadows and highlights.
- **Firmware tool** for Windows, macOS and Linux (Python 3.9+). It downloads the official firmware 1.1 from the
  manufacturer, checks it, applies the loader patch on your computer, checks the result and keeps the official file
  for going back to the stock firmware. No firmware is part of OMKit.
- **Preset programs** for the computer: ISP player (see a picture through a preset as the camera renders it), ISP
  fitter (turn a `.cube` look into a preset) and ISP neurofit (make a preset from the camera's RAW files and scans of
  a film stock, driven by an AI agent).
- **Module SDK** with the example module HELLO, for writing your own modules.
