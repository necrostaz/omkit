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
- `core` loads the extensions once, after its own hooks and before any module (the first pass of `[modules]`), so an
  extension's services and events exist before the modules look for them, and a feature on the still's path can be
  ready before any module.
- The file is checked as a module's is (header, sizes, CRC) and, first, its **platform tag** - the driver's name, for
  example `om5m2 fw1100` - and the **extension API level** it was built for: the platform's own number
  (`<PLATFORM>_EXT_LEVEL` in `src/ext/include/omk_<platform>.h`, om5m2: 1), not newer than the driver's. The log says
  whether it is OMKit's own (built in this tree, `src/platform/<platform>/ext/`) or **third-party** (built outside it:
  `tools/mkmod.py --ext` sets the header's flag unless `--in-tree`), with its level. Then
  its **declared claims** (section 2.1) are checked against the camera before any of its code runs. Any refusal leaves
  it out with a log line.
- **Safe mode: the start record.** `core` keeps one record, `OMKIT\START.REC`, for the extensions and the modules:
  before each `ext_init` or `module_init` it writes whose init runs (`*` while the event hooks go in), and `running`
  once the camera runs with them all. Found unfinished at the next start, after a run that did not end with a
  power-off: the first time, the one named is tried again (logged); a second start in a row that stops in the same one
  turns it **off for good** - logged at every start with the reason, until a new version of its file (another CRC) is
  copied or the record deleted. A stop while the event hooks went in names no culprit: nothing loads that start only.
  A power-off during the loading is not a stop. Holding the platform's **safe key** while `core` starts loads no
  extension and no module and leaves the record alone (om5m2: INFO - not the half-press, which a shot taken at once
  after power-on holds).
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
jump   0x60ed5c18  cf f0 f8 fe c8      # the stock bytes the jump displaces (5..8)
word   0x61234464  0x60ed6476          # an aligned word and its stock value
region 0x6407f540  0x80000             # RAM the extension writes word by word
memory 65536                           # the most arena memory it takes, its image included
```

Before `ext_init` `core` checks each one: the stock bytes are the camera's, no other owner (`core`, another extension,
another loader's `CLAIMS.TXT`) holds or declared any of its bytes, the memory is free. A failure leaves the extension out
without running any of its code. Afterwards the broker refuses any claim outside the declarations. The same file lets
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
  at a sleep or a language change) puts its stock bytes back: `word_set` then answers -2.
- **No site in a section that is not in place** (`drv_code_ready`): on om5m2 the loader waits for all ten sections, so
  every declared address is in place when the extensions load.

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

Modules take it by name (`api->on_named`, API 24) with the same phases, priorities, `next()` and the
`[NAME] event_<name>` overrides as the platform's events; `core` keeps dispatching (one invocation at a time, the
notifications on a copy). `install`, when given, is called once after the modules have loaded if any handler exists, as
`core` installs the driver's event hooks; an extension that failed declares nothing modules can register for.

## 3. Calling the firmware

An extension links against its platform's firmware symbols (`src/platform/<platform>/fw.ld`) and calls them as the
driver's thunks do (`call f_sleep,[d2],8`). Its image is linked at 0 and relocated at load: `tools/mkmod.py --ext`
lists the 32-bit fields of PC-relative jumps and calls to absolute symbols in a second relocation list, and the loader
takes the image's address from each, so the call reaches the firmware wherever the image lies. An 8- or 16-bit
PC-relative reference to the firmware is refused at build time.

## 4. Building

```sh
make -C OMKit/src/ext EXT=hellox                                   # -> OMKit/build/ext/HELLOX.OMX
make -C OMKit/src/ext EXT=mine EXTDIR=/path/to/mine OUT=/path/to/out
```

The sources are the folder's `*.c` and `*.s`; `EXTDIR` defaults to `src/platform/<platform>/ext/<name>`. `BUILD=debug`
compiles `OMK_DEBUG` in, as for modules. `res/claims.txt` is required (section 2.1). The file format: `omk_mod.h` (magic
`OMKX`, the platform tag after the header, `reserved[0]` the firmware-call relocations, `reserved[1]` the extension API
level).

## 5. The sample

`src/platform/om5m2/fw1100/ext/hellox/` (HELLOX) offers a service `hellox.greet` to the modules and, with
`[HELLOX] nap = 1..100`, calls the firmware's sleep at start to show a firmware call; it changes nothing in the camera,
so its `res/claims.txt` declares only its memory.
The host tests load it (`tests/host/test_mod.c`, `ext`).
