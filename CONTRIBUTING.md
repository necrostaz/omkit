# Contributing to OMKit

Thank you for wanting to help. This page is about changes sent to this repository. OMKit runs inside other people's
cameras, next to other modules on the same card, so the few rules below are there for two things: to keep the camera
safe and its behaviour predictable, and to let the modules of this repository live together on one card. Send a change the way
that suits you; the maintainers decide what is merged.

## 1. Ways to contribute

- **Fixes and improvements** to `core`, the driver, the SDK, the bundled modules, the tools, the computer apps, the
  documentation and the data sets (presets, grain tiles, pictures).
- **A new module** for this repository. Start from [docs/modules.md](docs/modules.md) and the example module `HELLO`;
  section 5 says how it lives next to the bundled ones.
- **A platform extension**: optional firmware work for one platform, outside `core`. Start from
  [docs/extensions.md](docs/extensions.md) and the example `HELLOX`. One in this repository
  (`src/platform/<platform>/<firmware>/ext/`) is reviewed, tested and supported with OMKit; one kept in its own
  repository is welcome too, and `core` marks it in the log as third-party.
- **A new event, service or API function** in `core`, for example one a module needs (section 5.5).
- **Bug reports**: what to send is in [troubleshooting.md, section 9](docs/troubleshooting.md#9-reporting-a-bug).

## 2. Proposing a change

- **Small pull requests, one topic each.** The maintainers decide whether and when a change is merged.
- **Target `main` or `develop`**, and base the change on the tip of that branch. Before a pull request is merged into
  `main`, the maintainers run the full tests on `main` with the change. Releases are the tags `vX.Y.Z`, which the
  maintainers set when a release is published.
- **Numbers are the maintainers' job.** Version numbers of `core` and the modules are given by the maintainers at the
  merge. If your change needs a new number of the API - the API level (`OMK_API_VERSION`), an event id, an ISP block
  part bit, a picture id - take the next free one in the branch you target. Work in progress elsewhere is not your
  concern: when numbers meet, the maintainers renumber their own unreleased work.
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

These are the parts of OMKit that users and other modules rely on. A change that bends one of them says so, and why, in
the pull request; the maintainers decide.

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
  default is named as such in the pull request.
- **Stores** (`STORE\NAME.STA/.STB`): a record key keeps its meaning and layout; new data gets a new key, an old key is
  not reused for something else. A store written by the previous release must load.
- **Preset and data files** (`.isp`, `.GRN`, `.DSP`, `.LNS`, the presets' saved edits): files made for the current
  release keep loading and look the same.
- **The module API** only grows: a new function goes at the end of the table with a new `OMK_API_VERSION`; an existing
  slot keeps its place, its arguments and its return codes ([sdk.md, section 3](docs/sdk.md#3-versions-and-compatibility)).
  Modules built for an older level keep loading.
- A change of what the user sees or how a bundled module behaves by default is named as such in the pull request.

### 4.4. Memory, CPUs and hooks follow the documented rules

The camera has three CPUs with data caches that are not coherent and a memory guard over the firmware. Mistakes here
reset the camera or make it restart in a loop, and only show on the camera. Design by the documents, not by what
happens to work:

- [architecture.md](docs/architecture.md): sections 5 (tasks and CPUs), 6 (hooks), 7.5 (memory), 8 (failure handling);
- [sdk.md, section 2](docs/sdk.md#2-calling-contexts) (calling contexts) and the rules S2, S3, S5, S6, S10 in
  [modules.md](docs/modules.md#31-safety);
- [platform/om5m2/](docs/platform/om5m2/README.md) for the platform's memory, power and storage.

In short: firmware code and data are written only by the driver, for `core` and for the extensions alike, through
uncached addresses; data that hooks read lives in the arena; card files are used only from tasks on CPU 0; a hook stays
short and allocates nothing on the shooting path.

### 4.5. One layer knows the camera

Firmware addresses, calling conventions and data layouts live only in the platform layer: the driver
(`src/platform/<platform>/<firmware>/`), that platform's extensions ([extensions.md](docs/extensions.md)) and the loader
(`src/stub/`). `core`, the SDK and the modules stay the same for every camera, and a module never knows an address. A
magic number carries a comment saying where it comes from (an address, a firmware function, a measurement on the camera
or in an emulator).

A new hook, or any change the platform layer makes to firmware code or data, is checked against the stock bytes before
it is written, is left out (with a log line) when they differ, follows the hook rules of
[architecture.md, section 6](docs/architecture.md#6-hooks), and is described in the platform's documentation.

An extension changes the firmware only through the hook broker, and only at the sites, words and RAM regions its file
declares. It never writes a cell the camera saves to its flash by itself (4.1). A site has one owner: when two features
need the same place, its owner offers an event or a service. The build's check of closed names catches mistakes and
does not isolate an extension, so an extension is reviewed as the driver is.

### 4.6. Bounded, logged, and safe on failure

Buffers, queues, waits and loops have limits; what is lost at a limit is counted in the log. Return codes are checked;
a failure is a log line and a safe path, and the camera keeps working as stock. Prefer the usual embedded solution
(a ring buffer, two copies with a checksum, an event instead of polling) and explain an unusual one in a comment.

## 5. Modules that live together

A module of this repository runs on one card with FILMLOOK, CREATPRF and the other modules a user has chosen. The rules
every module follows are in [modules.md, section 3](docs/modules.md#3-rules); these are the ones about sharing.

### 5.1. The name is the module's space

The module's name gives it its `[NAME]` section in `OMKIT.INI`, its store `STORE\NAME.STA/.STB`, its folder
`OMKIT\NAME\` and the prefix of its log lines ([modules.md, section 1](docs/modules.md#1-what-a-module-is)).

- A new module gets a name that says what it does and differs from the names of the bundled modules (`FILMLOOK`,
  `CREATPRF`, `HELLO`). The names `core` keeps for its own
  folders, stores and sections are refused by `core` and `tools/mkmod.py`: `CORE`, `MODULES`, `EXT`, `LOG`, `STORE`,
  `GRAIN`, `LENS`, `DSP`, `FX`, `OPTICS`, `DEBUG`, `SHOOT`, `OMKIT`.
- A platform's name (`OM5M2`) is refused the same way, by `core` and `tools/mkmod.py`: `om5m2.*` services are its
  driver's own ([sdk.md, section 4.14a](docs/sdk.md#414a-services-between-modules)).
- A module stays inside its space: it does not read or write other modules' sections, stores or folders, and writes no
  files outside `OMKIT\NAME\`. Its settings go in `[NAME]`, never in `[core]` or another module's section.

### 5.2. One-owner services

Some services of `core` have one owner on a card ([architecture.md, section 7.2](docs/architecture.md#72-services)); the
first module in load order that asks for one in its `module_init` gets it:

| Service | Taken with | Bundled owner |
|---|---|---|
| Picture profiles | `prof_enable` | CREATPRF |
| Film look (one stock picture mode slot) | `look_enable` | FILMLOOK |
| ISP colour tables | the first `isp_*` call | FILMLOOK |
| Grain, lens, Bloom and Halation rows | `grain_list`, `lens_list`, `look_*` | the film look's owner |

- A module takes a one-owner service only if it is about that feature, and lets the user turn that part off in its
  `[NAME]` section.
- A new module does not take a service that a bundled module owns: two modules of this repository must not shut each
  other out on one card, and the load order is not a way to settle it.
- If the service is taken (code -2 or -5), the module logs it and runs without it; it returns non-zero from
  `module_init` only when it has nothing else to do (rules S8 and C10).
- A second owner, a second look slot or a share of the colour tables is a change of `core`, sent on its own.

### 5.3. Shared things

- **The EXIF comment** (`exif_comment`) is one text for every module: the last call wins, and FILMLOOK writes it when its
  `exif` setting is on. A module writes it only when the user asks for it in its settings, off by default.
- **Event handlers** run in a chain with other modules' handlers. A `REPLACE` handler calls `api->next` unless it
  really does the work itself; a `FILTER` handler changes what every later handler and the firmware see. Use priority 0
  unless you have a reason.
- **Screens and keys are shared.** The picture mode screen shows the stock modes, the profiles and the film look with
  its editor column. A handler that takes a key or changes how a screen behaves acts only on the modes and items of its
  own module and passes everything else on unchanged.
- **Budgets are shared**: the arena, 8 stores (`core` uses two, the bundled modules two more), 64 event handlers, the
  32-entry defer queue, 16 modules ([sdk.md, section 8](docs/sdk.md#8-limits-at-a-glance)). A module asks for what it
  needs, frees what it no longer uses, and its documentation suggests a `memory` limit for its section.
- **Pictures and labels** follow the platform's rules (rule C12 in [modules.md](docs/modules.md#32-correctness)), so
  every module's items look alike.

### 5.4. API level

In `module_init`, a module checks `api->version` and `api->size` before using the table, and checks the level before
calling a function of a later level ([sdk.md, section 3](docs/sdk.md#3-versions-and-compatibility)). This is a must:
it is what keeps a module from calling the wrong function on a `core` it was not built for.

### 5.5. A module and `core`

A module works through `omk_api.h` only ([modules.md](docs/modules.md), rule S2):

- it includes nothing from `src/core` or `src/platform`, calls no firmware function, reads or writes no firmware or
  `core` memory, and installs no hooks of its own;
- it does not depend on the text of `core`'s log lines;
- what it needs and `core` does not offer is a change of `core`, sent on its own.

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
  `release`, `repo`, or the module's name in lower case.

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

Submit only what you have the right to license so: your own work, or third-party code and data whose licence allows
it - then name it and its licence in [NOTICE](NOTICE).
