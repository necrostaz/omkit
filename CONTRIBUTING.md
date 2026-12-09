# Contributing to OMKit

Thank you for wanting to help. OMKit runs inside other people's cameras, and one card often carries modules from more
than one author, so the few rules below are there for two things: to keep the camera safe and its behaviour
predictable, and to let modules from different authors live on one card without getting in each other's way. Anything
not covered here is your call; when in doubt, ask in an issue.

## 1. Ways to contribute

- **Your own module.** A module does not have to live in this repository: it builds outside the tree with the SDK
  ([build.md](docs/build.md#31-commands), `MODDIR`), can use any licence, and is released on its own. This is the
  preferred way to add a feature. Start from [docs/modules.md](docs/modules.md) and the example module `HELLO`.
- **Something your module needs from `core`** - a new event, service or API function. Ask for it in an issue first
  (section 2): it is cheaper to agree on the shape of an API than to change it after modules use it.
- **Fixes and improvements** to `core`, the driver, the SDK, the bundled modules, the tools, the computer apps, the
  documentation and the data sets (presets, grain tiles, pictures).
- **Bug reports**: what to send is in [troubleshooting.md, section 9](docs/troubleshooting.md#9-reporting-a-bug).

## 2. Proposing a change

- **Open an issue before a large pull request**: a new service, event or API function, a change of what `core` or a
  bundled module does by default, a new `OMKIT.INI` key, a new card folder or file format, a new platform or firmware.
  Say what you want to do and why; a few lines are enough.
- **Small pull requests, one topic each.** A typo, a doc fix or a clear bug with a small diff can come straight as a
  pull request.
- **Target `develop`**, not `main`: `main` holds the releases. A change made against an older release is brought up to
  the tip of `develop` before it is sent.
- **Do not change version numbers** of `core` or the modules: the maintainers give the next number when they merge.
  The same goes for the numbers of the API: the API level (`OMK_API_VERSION`), event ids, ISP block part bits and
  picture ids are given by the maintainers at the merge, in the order changes land (section 5.5).
- **The changelog** is written by the maintainers at the merge; describe the user-visible change in the pull request.
- In the pull request, say what you tested and where: `make test`, an emulator, a camera (its firmware, the build kind,
  the lines of the log that matter).

## 3. Building and testing

Everything is in [docs/build.md](docs/build.md): the host packages, the MN10300 toolchain, the commands and the tests.

- There are two build kinds, **release** (the default) and **debug** (`BUILD=debug`); see
  [build.md, section 3.5](docs/build.md#35-release-and-debug-builds). A change has to build and work in **both**.
- `make test` runs the host tests and the image checks for both kinds and must pass. Without the toolchain the image
  parts are skipped; say so in the pull request.
- New logic in `core` that can run on the host (parsing, stores, lists, arithmetic) gets a host test in `tests/host/`.
  A new tool or data format gets a test in `tests/`.
- Running OMKit in an emulator: [docs/emulator.md](docs/emulator.md). An emulator does not model the camera's memory
  guard, its data caches or its three CPUs, so a pass there says nothing about those; the rules in section 4.4 come
  from the camera.

## 4. Principles not to break

These are the parts of OMKit that users and other modules rely on. A change that needs to bend one of them needs an
issue first.

### 4.1. The camera stays stock

Apart from the loader patch, OMKit writes nothing to the camera's flash or ROM itself
([architecture.md, section 1](docs/architecture.md#1-design-principles); rules S1 and S4 in
[modules.md](docs/modules.md#31-safety)). The camera's settings, which the firmware saves to its flash on its own, may
hold only what the stock firmware understands:

- **allowed**: a value in a stock setting cell that the stock firmware itself reads and applies - for example, CREATPRF
  keeps a profile's values in the camera's own profile cells;
- **not accepted**: settings of your own in the camera's storage, or a stock cell given a value or a meaning the stock
  firmware does not take. A contribution that does this is not merged.

Anything else a feature needs is applied from memory over a stock setting. Taking the card out must leave a camera that
the stock firmware runs as usual. Changes to the loader patch itself are made by the maintainers only.

### 4.2. The release build is only what the user needs

- Every new function belongs to one build kind. A probe of the hardware, a register or the camera's state, a hook or a
  task the user's functions do not need, a test mode, a test scenario or a counter for development belongs to the
  **debug** kind.
- Debug code is **not compiled** into a release build: it goes under `#ifdef OMK_DEBUG` (or into a file built only for
  `BUILD=debug`). It is never only switched off by an `OMKIT.INI` key.
- A release build does not read the settings of the debug kind, the sample `OMKIT.INI` names none of them, and
  [docs/config.md](docs/config.md) marks them "debug build only".
- Log lines of the debug level are written with `OMK_LOG_D` ([sdk.md, section 4.1](docs/sdk.md#41-log)), so they exist
  only in the debug build. `tools/buildcheck.py` (run by `make test`) checks the release images.

### 4.3. What works today keeps working

A card that works with the current release must keep working after your change.

- **`OMKIT.INI`**: a key keeps its name, meaning and default. A new key defaults to today's behaviour. A change of a
  default needs an issue.
- **Stores** (`STORE\NAME.STA/.STB`): a record key keeps its meaning and layout; new data gets a new key, an old key is
  not reused for something else. A store written by the previous release must load.
- **Preset and data files** (`.isp`, `.GRN`, `.DSP`, `.LNS`, the presets' saved edits): files made for the current
  release keep loading and look the same.
- **The module API** only grows: a new function goes at the end of the table with a new `OMK_API_VERSION`; an existing
  slot keeps its place, its arguments and its return codes ([sdk.md, section 3](docs/sdk.md#3-versions-and-compatibility)).
  Modules built for an older level keep loading.
- A change of what the user sees or how a bundled module behaves by default needs an issue first.

### 4.4. Memory, CPUs and hooks follow the documented rules

The camera has three CPUs with data caches that are not coherent and a memory guard over the firmware. Mistakes here
reset the camera or make it restart in a loop, and only show on the camera. Design by the documents, not by what
happens to work:

- [architecture.md](docs/architecture.md): sections 5 (tasks and CPUs), 6 (hooks), 7.5 (memory), 8 (failure handling);
- [sdk.md, section 2](docs/sdk.md#2-calling-contexts) (calling contexts) and the rules S2, S3, S5, S6, S10 in
  [modules.md](docs/modules.md#31-safety);
- [platform/om5m2/](docs/platform/om5m2/README.md) for the platform's memory, power and storage.

In short: firmware code and data are written only by the driver, through uncached addresses; data that hooks read lives
in the arena; card files are used only from tasks on CPU 0; a hook stays short and allocates nothing on the shooting
path.

### 4.5. One layer knows the camera

Firmware addresses, calling conventions and data layouts live only in the driver (`src/platform/<platform>/<firmware>/`)
and the loader (`src/stub/`). `core`, the SDK and the modules stay the same for every camera. A magic number carries a
comment saying where it comes from (an address, a firmware function, a measurement on the camera or in an emulator).

A new hook, or any change the driver makes to firmware code or data, is checked against the stock bytes before it is
written, is left out (with a log line) when they differ, follows the hook rules of
[architecture.md, section 6](docs/architecture.md#6-hooks), and is described in the platform's documentation.

### 4.6. Bounded, logged, and safe on failure

Buffers, queues, waits and loops have limits; what is lost at a limit is counted in the log. Return codes are checked;
a failure is a log line and a safe path, and the camera keeps working as stock. Prefer the usual embedded solution
(a ring buffer, two copies with a checksum, an event instead of polling) and explain an unusual one in a comment.

## 5. Modules that live together

Users combine modules: yours will often run next to FILMLOOK and CREATPRF, and next to modules of other authors. The
rules every module follows are in [modules.md, section 3](docs/modules.md#3-rules); these are the ones about sharing.

### 5.1. Your name is your space

The module's name gives it its `[NAME]` section in `OMKIT.INI`, its store `STORE\NAME.STA/.STB`, its folder
`OMKIT\NAME\` and the prefix of its log lines ([modules.md, section 1](docs/modules.md#1-what-a-module-is)).

- Pick a distinctive name; a short prefix of your own (for example the first letters of your project) keeps it apart from
  other authors' modules.
- Do not use the names of the bundled modules (`FILMLOOK`, `CREATPRF`, `HELLO`). The names `core` keeps for its own
  folders, stores and sections are refused by `core` and `tools/mkmod.py`: `CORE`, `MODULES`, `LOG`, `STORE`, `GRAIN`,
  `LENS`, `DSP`, `FX`, `OPTICS`, `DEBUG`, `SHOOT`, `OMKIT`.
- Stay inside your space: do not read or write other modules' sections, stores or folders, and do not write files
  outside `OMKIT\NAME\`. Settings for your module go in `[NAME]`, never in `[core]` or another module's section.

### 5.2. One-owner services

Some services of `core` have one owner on a card ([architecture.md, section 7.2](docs/architecture.md#72-services)); the
first module in load order that asks for one in its `module_init` gets it:

| Service | Taken with | Bundled owner |
|---|---|---|
| Picture profiles | `prof_enable` | CREATPRF |
| Film look (one stock picture mode slot) | `look_enable` | FILMLOOK |
| ISP colour tables | the first `isp_*` call | FILMLOOK |
| Grain, lens, Bloom and Halation rows | `grain_list`, `lens_list`, `look_*` | the film look's owner |

- Take a one-owner service only if your module is about that feature, and let the user turn it off in your `[NAME]`
  section.
- If your module takes a service a bundled module also takes, say so in your module's documentation and tell the user to
  turn the bundled module off. Do not rely on the load order to take it from them.
- If the service is taken (code -2 or -5), log it and run without it; return non-zero from `module_init` only when
  the module has nothing else to do (rules S8 and C10).
- Need a second owner, a second look slot, or a share of the colour tables? Open an issue rather than working around the
  service.

### 5.3. Shared things

- **The EXIF comment** (`exif_comment`) is one text for every module: the last call wins, and FILMLOOK writes it when its
  `exif` setting is on. Write it only when the user asks for it in your settings, off by default.
- **Event handlers** run in a chain with other modules' handlers. A `REPLACE` handler calls `api->next` unless it
  really does the work itself; a `FILTER` handler changes what every later handler and the firmware see. Use priority 0
  unless you have a reason.
- **Screens and keys are shared.** The picture mode screen shows the stock modes, the profiles and the film look with
  its editor column. A handler that takes a key or changes how a screen behaves acts only on the modes and items of its
  own module and passes everything else on unchanged.
- **Budgets are shared**: the arena, 8 stores (`core` uses two, the bundled modules two more), 64 event handlers, the
  32-entry defer queue, 16 modules ([sdk.md, section 8](docs/sdk.md#8-limits-at-a-glance)). Ask for what you need, free
  what you no longer use, and suggest a `memory` limit for your section.
- **Pictures and labels** follow the platform's rules (rule C12 in [modules.md](docs/modules.md#32-correctness)), so
  every module's items look alike.

### 5.4. API level

- Build against the SDK of the release you target. A module records its API level; `core` refuses a module that needs
  a newer level. The levels are given by the maintainers when a change is merged.
- In `module_init`, check `api->version` and `api->size` before using the table, and check the level before calling a
  function of a later level ([sdk.md, section 3](docs/sdk.md#3-versions-and-compatibility)). This is a must, not a
  courtesy: it is what keeps a module from calling the wrong function on a `core` it was not built for.

### 5.5. A module and `core`

A module works through `omk_api.h` only ([modules.md](docs/modules.md), rule S2):

- it includes nothing from `src/core` or `src/platform`, calls no firmware function, reads or writes no firmware or
  `core` memory, and installs no hooks of its own;
- it does not depend on the text of `core`'s log lines;
- it is not shipped with a changed `CORE.BIN` or changed bundled modules. If your module needs something `core` does
  not offer, propose it (section 2): a change made upstream reaches every module and every user, a private copy of
  `core` does not.

While such a proposal is open you may of course run a changed `core` of your own. Then:

- **It adds no slots to `omk_api` for modules you publish.** API levels, table slots, event ids and ISP block bits
  are given upstream at the merge, and the ones you add in your copy may go to something else: a published module
  built against them would call other functions on a later OMKit `core` with the same level. A way for such additions
  to live beside OMKit's is planned (section 5.6).
- **It says it is changed.** Keep the build id in the first line of its log (`BUILD_ID`, by default the git branch and
  commit, or your project's name), and send bug reports from it together with your changes.
- **Send the changes as pull requests**, in the style of this repository (section 6), each with its test; we would
  rather take them than see them kept apart.

### 5.6. Module resources (planned)

Planned for 0.4.0: a module declares the resources it needs (memory, hooks, services and the like), and `core` sets up
only what the loaded modules declared. Already in 0.3.0, the effects in RAW are set up only when a module of the film
look is loaded, and the log has a summary line of what was set up. This section will describe the declaration when it
is ready.

## 6. Code style

- **C**: as in the surrounding code - 4 spaces, no tabs, the opening brace of a function on its own line, lines up to
  about 120 characters, `/* */` comments. The build uses `-Wall -Wextra` (modules and host tests with `-Werror`): no new
  warnings. Modules use integer arithmetic only (no `libgcc`, [sdk.md, section 7](docs/sdk.md#7-the-c-library)).
- **Comments** say why, and where a fact comes from.
- **Python** tools: the standard library where possible and the minimum version of
  [build.md, section 1.3](docs/build.md#13-python); a new dependency is named in the tool's documentation.
- **English and ASCII** everywhere in this repository: code, comments, strings shown on the camera, log lines and
  documentation.
- **Documentation changes with the code**: a new setting in [docs/config.md](docs/config.md) (or the module's page), a
  new API function in [docs/sdk.md](docs/sdk.md), a new rule or limit where the old one is described. A statement about
  the camera says how it is known: **measured on the camera**, **observed in the emulator**, **from the firmware code**
  or **assumption** ([architecture.md](docs/architecture.md)).

### 6.1. Commits

One line: `type(scope): Subject.` - one or two sentences, at most 140 characters, in English.

- `type`: `feat`, `fix`, `docs`, `style`, `refactor`, `perf`, `test`, `build`, `ci`, `chore`, `revert`;
- `scope`: lower case, the part changed, for example `core`, `sdk`, `filmlook`, `creatprf`, `tools`, `apps`, `docs`,
  `release`, `repo`, or your module's name.

Example: `fix(core): Keep the store's second copy when the card is busy at power-off.` Small commits; no sign-off
line is needed.

## 7. Firmware and camera safety

- **No firmware** in this repository or in a pull request: no firmware images or parts of them, no dumps of camera
  memory, no keys. Addresses, structures and descriptions of what the firmware does are fine.
- Nothing in OMKit flashes the camera, writes its settings storage or changes its settings over USB, and a contribution
  must not add a way to do it.
- Try a risky change in an emulator first, then on a camera you know how to bring back (holding OK at power-on skips
  `core`; [install.md](docs/platform/om5m2/fw1100/install.md) explains going back to stock).
- The debug service over USB has its own security notes ([debug.md, section 2](docs/debug.md#2-security)); its
  defaults stay off.
- To report a security problem, use GitHub's private vulnerability reporting.

## 8. Licences

OMKit is licensed in two parts ([NOTICE](NOTICE), [README](README.md#license)): software under the
[Apache License 2.0](LICENSE), documentation and data under [CC BY 4.0](LICENSE-CC-BY-4.0). Contributions are accepted
under the same licences (Apache-2.0 section 5; CC BY 4.0 for documentation and data). There is no separate contributor
agreement.

- Submit only what you have the right to license so: your own work, or third-party code and data whose licence allows
  it - then name it and its licence in [NOTICE](NOTICE).
- Your own modules, presets and data that stay outside this repository are yours, under any licence you choose.
