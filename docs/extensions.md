# Platform extensions

A platform extension is a card file, `OMKIT\EXT\NAME.OMX`, that adds firmware work to `core` without changing `core`:
new hook sites, firmware tables, events and services. It is built for one platform and firmware, and it is part of the
platform layer: unlike a module it may know firmware addresses. Unlike the driver it is optional: a card loads only the
extensions its `OMKIT.INI` names, so a feature only some cards want costs the others nothing at boot.

Nothing is flashed. `core` loads an extension into RAM at every start, as it loads modules; its hooks exist in memory
only. Taking the card out, or turning the extension off, gives the camera without it.

## 1. Loading

```ini
[extensions]
HELLOX = on          ; OMKIT\EXT\HELLOX.OMX
```

- Line order is load order. `NAME = off` leaves one out. At most 4.
- `core` loads the extensions once, before any module (the first pass of `[modules]`), so an extension's services and
  events exist before the modules look for them, and a feature on the still's path can be ready before any module.
  First the broker notes `core`'s whole site list from the driver (`drv_core_site`): every code site `core` jumps from
  and every firmware table or word it replaces, also those its services set later, when their owners start. An
  extension's declaration over any of them is refused at load, not found later.
- A power-off or a sleep that begins during the pass stops it before the next file (`extensions: a power-off or a sleep
  began, ...`): the camera does not wait for the card. If the camera runs on, the pass goes on from there; no extension
  is started twice.
- `[modules] enabled = off` turns the extensions off too (`extensions: none loaded ([modules] enabled = off)`), but for one
  set to `NAME = always`: for an extension that must not go with the modules, as a menu page that turns them on again. Safe
  mode and the start record (section 6) leave it out as any other.
- The file is checked as a module's is (header, sizes, CRC) and, first, its **platform tag** - the driver's name, for
  example `om5m2 fw1100` - and the **extension API level** it was built for: the platform's own number
  (`<PLATFORM>_EXT_LEVEL` in `src/ext/include/omk_<platform>.h`, om5m2: 1), not newer than the driver's. The log says
  whether it is OMKit's own (built in this tree, `src/platform/<platform>/ext/`) or **third-party** (built outside it:
  `tools/mkmod.py --ext` sets the header's flag unless `--in-tree`), with its level. Then
  its **declared claims** (section 2.1) are checked against the camera before any of its code runs. Any refusal leaves
  it out with a log line.
- **Other loaders.** `OMKIT\CLAIMS.TXT` lists firmware ranges another loader on the same camera patches, a line
  `OWNER ADDRESS LENGTH` each (hex address, `#` comments). The broker refuses any claim or declaration over them and
  names the owner in the log.
- An extension shares the modules' name space: its name gives it a config section `[NAME]`, a store, a folder
  `OMKIT\NAME`, a memory owner (`[NAME] memory`), like a module's. A module of the same name is refused.
- Before the first extension the platform's driver may declare **named events of its own** (`ev_declare_drv`, names
  `<platform>.<event>`) and `core` may offer **services for the platform** (`svc_offer_core`, `core.*` or
  `<platform>.*`); extensions and modules find them by name. om5m2's are in
  [platform/om5m2/events.md](platform/om5m2/events.md) (`omk_om5m2.h`).
- The log: `extension NAME 1.0: image ...`, then `extensions: N running, M failed` and the broker's census (one line
  per owner of hook sites, one per other loader's claim).

## 2. Entry and tables

```c
#include "omk_ext.h"             /* src/ext/include: the module API plus the extension's driver table */

int ext_init(const omk_api *api, omk_mod *self, const omk_ext_api *x);
```

`api` is the whole module API: log, config, memory, store, files, events (`on`), deferred and periodic calls,
`on_power`, services (`svc_offer`, `svc_find`). `x` (`omk_ext_api`, grows only; `x->version` is the platform's extension API level) adds:

| Entry | What |
|---|---|
| `hook_begin`, `hook_jump`, `hook_word`, `hook_region`, `hook_commit`, `hook_release`, `word_set` | the broker (architecture.md, section 6, and section 2.2 below) |
| `lock`, `unlock`, `cpu`, `ticks`, `task_current` | the platform's primitives |
| `code_read` | firmware memory past the cache (no cache primitive: cache rules are the broker's and the driver's) |
| `ui_state`, `ui_held` | the application's state; whether `core` holds card writes (a half-press, a passing state) |
| `ev_declare`, `ev_raise` | named events (below) |

What `core` shares of a site it holds is a named event the driver declares, and what it does for an extension on any
CPU is a service `core` offers. No extension code runs in `core`'s hooks.

### 2.1. Declared claims

Every site an extension will claim and every firmware RAM region it will write is declared in its file, with the
memory it needs: `res/claims.txt`, compiled by `tools/mkmod.py` into the resource `0x8001` (`omk_mod.h`, `omx_claim`):

```
jump   0x60ed5c18  cf f0 f8 fe c8      # the stock bytes of every instruction the jump displaces (5..8)
word   0x61234464  0x60ed6476          # an aligned word and its stock value
region 0x620c8984  4                   # RAM the extension writes word by word
memory 65536                           # the most arena memory it takes, its image included
```

Before `ext_init` `core` checks each one: the stock bytes are the camera's, no other owner (`core`, another extension,
another loader's `CLAIMS.TXT`) holds or declared any of its bytes, the memory is free. For a jump that is every byte
declared, not the jump's own 5, and `core`'s sites are as long as what their trampolines stand in for. A jump declares
at most 8 stock bytes (`HOOK_STOCK_MAX`): a place whose displaced instructions take more cannot be claimed; choose another
instruction to jump from. A kind `core` does not know, or
a resource longer than its count, is refused. A failure leaves the extension out without running any of its code.
Afterwards the broker refuses any claim outside the declarations; an extension that declared no site may claim none.
`memory` is a limit, as `[NAME] memory` is (the smaller of the two holds); an image larger than it is refused. The same file lets
other tools see what the extension touches, for example a checker of the declared sites against a dump of the
firmware's memory.

### 2.2. The broker's rules

- **One owner per byte.** A site another owner holds is refused, never chained: to join what `core` or another
  extension does at a site, use its events.
- **Claims are made in `ext_init` only, and committed as its last step.** Claims left uncommitted when `ext_init`
  returns are dropped; `hook_begin` refuses after it.
- **A committed claim stays in until power-off.** `hook_release` refuses it (-3): a task of another CPU may be inside a
  displaced instruction or the extension's code at any time, and nothing tells when none is. If `ext_init` fails after
  a commit, its claims stay in with the extension's image and memory (its hooks may still run); its services, events
  and handlers are withdrawn, and the log says so.
- **Never a cell the camera saves itself.** A word or region declared over the settings the camera saves to flash
  (om5m2: the settings store and its byte copies, `drv_saved_cells`) is refused at load (-5, logged): a change there
  would reach the camera's flash at its next save. Settings go through a service of the platform's, never a claim.
- **Words switch through the broker.** `hook_word` with the stock value reserves a word; `hook_region` reserves RAM;
  `word_set(claim, addr, expect, value)` changes one of them later, on CPU 0, only if it holds `expect`. The driver
  writes past the cache under the lock, with the writing CPU's line written back and dropped before and after - never
  a bare invalidate (`docs/platform/om5m2/memory.md`, section 6). A section the firmware unpacks again (om5m2: 6 and 7,
  at a sleep or a language change) puts its stock bytes back: the core loop writes the claim's sites again within a
  second (`hook_service`, logged); until then `word_set` answers -2. Only memory no task of another CPU writes through
  its cache may be claimed as a word or region (the driver drops the writing CPU's line only).
- **`core`'s data stays `core`'s.** A region may span a table `core` writes (`drv_core_site`), but `word_set` refuses
  a word of it (-3, logged); a jump or word declared on it is refused at load.
- On om5m2 the loader waits for all ten sections, so every declared address is in place when the extensions load.

Rules - the driver's own:

- firmware is changed only through the broker; a jump site is the platform's jump (`DRV_JUMP_LEN`), on one
  instruction cache line, displacing only instructions without relative addresses (architecture.md, section 6);
- hook code runs in the firmware's task, on the CPU that runs the site: short, no card, no sleep, shared state past the
  cache (`api->alloc` gives arena memory, which is past the cache on the camera);
- card and module work in the core task (`ext_init`, `every`, `defer`, power handlers).

If `ext_init` returns other than 0, `core` withdraws its services and events and drops its handlers; its uncommitted
claims are dropped, committed ones stay (section 2.2). Committing last keeps that case to a bug.

### Named events

An extension can declare an event of its own, so a new event needs no new `core` code and no event number:

```c
u32 id;
x->ev_declare(self, "hellox.tick", OMK_PH_NOTIFY_BEFORE | OMK_PH_REPLACE | OMK_PH_NOTIFY_AFTER, sizeof(my_data),
              install_my_hook /* or 0 */, &id);
...
x->ev_raise(self, id, &data, call_the_firmware, regs);   /* from its trampoline, CPU 0 */
```

Modules, other extensions and the extension itself (after its `ev_declare`) take it by name (`api->on_named`, API 24) with the same phases, priorities, `next()` and the
`[NAME] event_<name>` overrides as the platform's events; `core` keeps dispatching (one invocation at a time, the
notifications on a copy). `install`, when given, is called once after the modules have loaded if any handler exists, as
`core` installs the driver's event hooks; an extension that failed declares nothing modules can register for. By then
`ext_init` has returned, so `install` sets no new hook: it switches a word the extension claimed and committed in
`ext_init` (`word_set`), for example a jump's target or a table entry that routes to its trampoline. `core` keeps a copy
of the event's name. `ev_raise` runs the handlers on CPU 0 only; from CPU 1 or 2 it calls `orig` alone, and with no
`orig` it answers -1.

## 3. Calling the firmware

An extension links against its platform's firmware symbols (`src/platform/<platform>/fw.ld`) and calls them as the
driver's thunks do (`call f_sleep,[d2],8`). Its image is linked at 0 and relocated at load: `tools/mkmod.py --ext`
lists the 32-bit fields of PC-relative jumps and calls to absolute symbols in a second relocation list, and the loader
takes the image's address from each, so the call reaches the firmware wherever the image lies. An 8- or 16-bit
PC-relative reference to the firmware is refused at build time.

Some of the firmware stays `core`'s. `src/platform/<platform>/ext/internal.txt` lists the names of `fw.ld` that are closed
to extensions (names or `fnmatch` patterns): the settings setter, the reset and power-off requests, flash reads, cache
operations, the card's files, the firmware's allocators, the image engine's jobs, calls on another CPU, and the places
`core`'s trampolines go back to. `tools/mkmod.py --ext` refuses an extension that links one: it goes through the extension
API or a service instead. What the check is and is not:

- it is a list of what is closed: every other name of `fw.ld` is open, and that says nothing about whether calling it is
  safe where the extension calls it;
- it runs when the extension is built, on the names it links. It catches a mistake; it does not isolate an extension. An
  address written as a number, or a symbol of the extension's own linker script, passes, and `core` checks at load only
  the declared claims (section 2.1). An extension is firmware code like the driver's, and is trusted as such.

## 4. Building

```sh
make -C OMKit/src/ext EXT=hellox                                   # -> OMKit/build/ext/HELLOX.OMX
make -C OMKit/src/ext EXT=mine EXTDIR=/path/to/mine OUT=/path/to/out
```

The sources are the folder's `*.c` and `*.s`, linked with its `*.ld` when it has one: firmware addresses that `fw.ld` does
not name belong there. An address set in a `.s` file (`.set`) is taken for a place in the extension, and a jump to it goes
astray. `EXTDIR` defaults to `src/platform/<platform>/ext/<name>`. `BUILD=debug`
compiles `OMK_DEBUG` in, as for modules. `res/claims.txt` is required (section 2.1). The file format: `omk_mod.h` (magic
`OMKX`, the platform tag after the header, `reserved[0]` the firmware-call relocations, `reserved[1]` the extension API
level).

## 5. The samples

`src/platform/om5m2/fw1100/ext/hellox/` (HELLOX) offers a service `hellox.greet` to the modules and, with
`[HELLOX] nap = 1..100`, calls the firmware's sleep at start to show a firmware call; it changes nothing in the camera,
so its `res/claims.txt` declares only its memory. Its `ext_init` checks the tables' `version` and `size` before it
keeps them, as every extension should.
The host tests load it (`tests/host/test_mod.c`, `ext`).

`src/platform/om5m2/fw1100/ext/drawx/` (DRAWX) is the sample user of `core.draw` ([sdk.md](sdk.md) 4.14c): INFO on the
picture mode strip puts a drawing on the strip, or with `[DRAWX] screen = full` on the whole screen, and takes it off
again. It holds the one hook such an owner needs, the screen's keys, keeps the strip's keys while a whole-screen drawing is
up and lets a half-press through. The emulator's `draw...` cases run it ([emulator.md](emulator.md)).

`src/platform/om5m2/fw1100/ext/modpage/` (MODPAGE) adds a page "OMKit" at the end of the menu's Gear tab: a line that
says what runs or what is wrong, "Load at startup" (`[modules] enabled`), "Choose modules", a list with a row per module of
`[modules]`, and "Module settings", a list of the running modules that have settings ([modules.md](modules.md) 1.3) and
from there a list of one module's. OK switches a row for the next start and `core` saves it by itself (the service
`core.modules`, [sdk.md](sdk.md) 4.14d). The firmware draws the page with its own code: MODPAGE copies nine menu tables,
adds its entries and points the readers at the copies, 44 words in one claim. The lengths of the two lists of the settings
are known only when they open: the row's function sets them and then lets the firmware open the list, as the function of
some stock rows decides whether theirs opens (from reading the firmware's code).

The camera remembers the page its menu was closed on, also over a power-off, and opens it again without a valid page
being there: stock 1.1 with such a page stored stopped in the emulator when MENU was pressed. So two jumps in the closing
code store the Gear tab's last own page instead of ours, and a third in the opening code opens the menu on ours again
until the power-off. The cursor's row on our page is kept in the setting of that last page (1941), which has more rows than
ours: every value is one the firmware can have itself.

Name it

```ini
[extensions]
MODPAGE = always
```

With `on` it would go with the modules when "Load at startup" is off, and there would be no page to turn them on again.
What it knows of the firmware - where the tables are, their lengths and CRCs, the free ids - is in one header,
`modpage_fw.h`, with `res/claims.txt`: a build of the firmware with other tables takes a folder of its own with these two
(`EXTDIR`). On any other firmware it refuses to start and changes nothing. `tests/host/test_modpage.c` follows the page
and the list through the changed tables.

## 6. Safe mode: the start record

`core` keeps one start record for the extensions and the modules, in its own store (`OMKIT\STORE\CORE.STA` and `.STB`:
two copies with a CRC, rewritten in place). Before each one's file is read past its header, `core` writes its name and
the file's CRC there; the step covers the rest of the file, its declarations, its init and the time until the next one's
step. `*` is `core`'s own event hooks, and an extension's `install` is a step of that extension. `*PROF` is the last
run's profile set at the start (om5m2: [events.md](platform/om5m2/events.md)): its hooks and the time until the first
file's step. There is no such step in a start that sets none.

The writes: one per extension and module file, one for the event hooks and one for the last run's profile, each before
what it covers, or it would not be on the card when that stops. The profile's step is the only card write before its
hooks are in (the count of starts goes with it, and the log waits in memory): a write there waits while the camera uses
the card, and a fast first shot would be taken without the profile. The last one, "the start completed", comes after the
`ready` line and holds up nothing.

Found unfinished at the next start, after a run that did not end with a power-off, and written by the same `core`:

- the first stop in a file's step: the file is tried again
  (`start record: the last start stopped in NAME: tried again`);
- a second stop in it, with no completed start in between: that file is left out from then on (`start record: a second
  start stopped in NAME: off from now on`, then `module NAME: off (the start record), not loaded`; for `*`, `core`'s
  event hooks stay out and the modules run without their events; for `*PROF`, the profile comes with its owner, as
  without this step). A stop in another file between the two does not
  clear the first. Every start says what is off.

A file is on again when a new version of it is copied (another CRC), when another `core` is copied (its version, its
kind and its build are in the record; a record another `core` wrote starts again), or after one start with the
platform's **safe key** held (om5m2: INFO, `drv_safe_held`). Hold it from switching on until the normal screen is there:
`core` asks before it sets the last run's profile, and once more when it is about to load the first file. That start
sets no profile, loads no extension or module and forgets every "off". A key seen only the second time has the profile
taken back; the profiles' places in the picture mode list then stay for that run, without an owner. The profile stays in
the store for the next start. Deleting `CORE.STA` and `CORE.STB` on a computer forgets them too, with all else `core`
keeps there. With `[debug] card_writes = off` the record is neither read nor kept.

What it does not tell apart, or does not catch:

- **A crash once the start is complete.** Nothing is turned off for it.
- **What runs beside the step.** The record names the file whose step was open. If a hook that module A put in
  brings the camera down while module B loads, B is named.
- **The battery taken out, or empty, during the start.** That looks like a crash and counts as one stop. Two of them in
  the same file with no completed start in between turn it off, and a start with the safe key held brings it back.
- **The card gone during the start.** With the cable in and the camera's USB mode fixed to Storage, the card may go to
  the computer while a file loads. `core` can then write neither the step's end nor the run's, and the next start may
  count a stop. This has not been seen on a camera.
- A power-off with the lever during the start is not a stop, also when a long `module_init` does not return
  before the camera's power goes: `core` marks the end of the run in its power-off hook. A step that has run for more
  than 15 s is taken for a hang: switching the camera off then counts as a stop.

