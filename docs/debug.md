# DEBUG: the RAM log and the USB debug channel

`core` 1.40 has a debug service for developers. It exists **only in a debug build** of `core` (`make BUILD=debug`,
[build.md](build.md#35-release-and-debug-builds)): a release build - every published release - has none of its code, and
`[debug]` in its `OMKIT.INI` only gets a warning. To use the service, put a debug build's `CORE.BIN` on the card. In a
debug build it is **off** unless `OMKIT.INI` turns it on (`omkdebug.py info` shows `kind=debug`). With it on:

- the log of `core` and of the modules, and short snapshots of the camera's file and recording tasks, also go to a
  ring buffer in RAM that survives a reset of the camera (not a power-off and not the battery taken out). After a
  crash and restart, the RAM still holds the log of the run that went down, up to its last moment;
- a computer connected by USB in the **MTP** mode reads that RAM log, the live state of the camera's tasks and memory,
  and the card's files, with `tools/omkdebug.py` (Windows);
- optionally, `core` writes nothing to the card at all (the log and the stores stay in RAM), so that the card is out of
  the picture while a problem is looked for;
- optionally, the computer writes files of the `OMKIT` folder (a new `CORE.BIN`, modules, presets, `OMKIT.INI`), each
  one checked by a CRC-32 read back from the card before it replaces the old file, restarts the camera so that they
  run, and starts or stops the test scenario ([config.md](config.md#12-shoot-the-test-scenario-debug-build-only)): a whole test session
  from the computer (section 6).

## 1. Turning it on

```ini
[debug]
enabled = on
```

| Key | Type | Default | Effect |
|---|---|---|---|
| `enabled` | switch | `off` | the service; everything below needs it |
| `card_writes` | switch | `on` | `off` - `core` writes nothing to the card: no log file, no store saved, no module file written; all of it stays in RAM. The stores are still read at power-on. The next power-on then does not know how the last one ended, and changes made in the camera's OMKit menus are not kept across a power-off. One write is still made: a save of `OMKIT.INI` that an earlier power-on left unfinished is finished at the start, before this setting is read |
| `write` | switch | `off` | `on` - the computer may write files of the `OMKIT` folder and new RAW files into `DCIM` (section 4), restart the camera and start or stop the test scenario (section 6) |
| `ring_level` | text | `debug` | how much of the log the RAM ring keeps: `error`, `warn`, `info`, `debug`. The card's log keeps `[core] log_level` as before |
| `tasks` | text | the card and recording tasks | firmware task names whose state each snapshot records, separated by commas, at most 11 (the `core` task is always added) |
| `window_ms` | number, ms | `1000` | 0..10000: after each write of `core` to the card, snapshots for this long ... |
| `window_every` | number, ms | `50` | 10..1000: ... this often (only changes are kept) |
| `stuck_ms` | number, ms | `1000` | the camera's application in a state that normally lasts a moment (half-press, a transition) for longer than this: snapshots every 500 ms, at most 20 |
| `stuck_mem` | text | empty | `ADDR:LEN, ...`: up to 10 ranges of RAM (4-aligned, at most 256 bytes each, as `mem` may read them) whose words go into the log once when the application gets stuck as above - the firmware's state at that moment, kept on the card even if the RAM is lost afterwards (the battery taken out) |
| `restart_mtp` | switch | `on` | with `write = on`: after a restart over USB the next start answers the camera's USB dialog with MTP by itself (section 6, "The USB mode after the restart"); `off` - the dialog waits for a hand, as without OMKit |
| `session_mtp` | switch | `on` | with `write = on`: after a reset in the middle of a session over USB (the run did not end with a power-off, its last job of the computer at most 120 s before) the next start answers the USB dialog with MTP as after a restart (section 6); `off` - the dialog waits for a hand |

The first lines of `CORE.LOG` (or of the RAM log) say what the service found:

| Log line | Meaning |
|---|---|
| `debug: on, RAM log bank B (power-on N) of 65536 bytes, level L` | the ring is ready |
| `debug: the run before (RUN, power-on N) did NOT end with a power-off; heartbeat ... ms, ...` | the RAM still holds the run that went down; its last log line follows |
| `debug: no RAM log of a run before` | the last run ended with a power-off or the battery was out: RAM was cleared |
| `dsp: the run before: step S (request or change N, ...) ...` | the DSP service's trail of the run before, kept in its mailbox outside the arena when the RAM outlived a reset: its last step (1 - the table word's change asked on CPU 1, 2 - the change seen, 3 - a request about to be posted, 4 - posted, 5 - answered), the last change of the table word and the last request with their times; two lines, before the service clears the mailbox |
| `debug: USB operations 9e00..9e02 ready (MTP mode)` | the computer can connect |

## 2. Security

Read this before you turn the service on.

- **With `enabled = on`, anyone who connects the camera by USB in the MTP mode can read** its RAM log, the state of
  its tasks, the camera's RAM (any address of its 256 MB of RAM, not the device registers) and the files in the
  `OMKIT` and `DCIM` folders of the card. No password or pairing is asked: USB is the trust boundary, as for the
  camera's own MTP access to your pictures.
- **With `write = on` as well, anyone connected can replace and remove the files of the `OMKIT` folder**, including
  `CORE.BIN`, which runs at the next start (a removal spares only `CORE.BIN`, `OMKIT.INI` and the log), add RAW files
  to `DCIM` and remove the RAW and JPEG files of `DCIM` named as the camera names them (section 4), restart the
  camera, and start the test scenario, which presses the shutter button.
  Keep `write` off unless you update the camera this way yourself, and turn it off again afterwards.
- Nothing else is written: no other folder of the card, no file of `DCIM` replaced, no camera memory, no firmware, no
  camera setting. The service
  runs no commands of the firmware's debug shell and changes no setting; it shoots only by the test scenario.
- Off (the default), the service registers nothing on USB and does not touch the RAM ring.

## 3. The computer: `tools/omkdebug.py`

Windows 10 or 11, Python 3.11 or later, and `pip install comtypes`. The camera's own driver is used (Windows Portable
Devices), so OM Workspace keeps working. Connect the cable, choose **MTP** in the camera's USB dialog (Storage,
MTP, Webcam, charging only, Exit), then:

```text
python tools/omkdebug.py hello                 the service, its flags and the power-on number
python tools/omkdebug.py tail --follow         this power-on's RAM log, as it grows
python tools/omkdebug.py postmortem            the RAM log of the power-on before (after a crash and restart)
python tools/omkdebug.py snap -o tasks.bin     every task of the three CPUs, now
python tools/omkdebug.py mem 0xa3470000 256    memory (RAM only)
python tools/omkdebug.py crumbs                the CPU optics layer's crumbs of core 1.46 and earlier (a later core: none)
python tools/omkdebug.py hist                  the camera's last 20 PTP operations
python tools/omkdebug.py level 4               the RAM log's level (until the next power-on)
python tools/omkdebug.py mark 1                a mark and a snapshot in the RAM log
python tools/omkdebug.py ls OMKIT\LOG          a folder of the card
python tools/omkdebug.py get OMKIT\LOG\CORE.LOG
python tools/omkdebug.py pictures -n 2 -o out  the last two pictures (JPEG and ORF)
python tools/omkdebug.py put build/CORE.BIN OMKIT\CORE.BIN      needs write = on
python tools/omkdebug.py rm OMKIT\FILMLOOK\OLD.ISP              needs write = on (section 4)
python tools/omkdebug.py info                  the build that runs (branch@commit), this run's name, the scenario
python tools/omkdebug.py restart               the camera restarts (write = on) and the tool waits for its new run
python tools/omkdebug.py shoot start "look:1, stock"   the test scenario: it waits until the cable is out
python tools/omkdebug.py shoot status
python tools/omkdebug.py dsp safe              the image engine: one request with the safe program (write = on)
python tools/omkdebug.py dsp image HALT.DSP    ... with a program image of this computer (put to OMKIT\DSP first)
python tools/omkdebug.py dsp image LOAD.DSP --par 0,0x800 --reloc 3 --buf 4096 --seed 41 --expect-pattern
                                               ... with parameters, a data buffer of 4 KB filled with the pattern
                                               (both parameter words get its address added) and the buffer read back
python tools/omkdebug.py dsp image K6.DSP ... --reset
                                               ... the engine's slot reset first, as the firmware recovers a slot after
                                               a job's deadline (with a bound on its wait); the answer says whether the
                                               reset ended, after how many status reads and in how many us
python tools/omkdebug.py session --help        a whole test session (section 6)
```

Windows lists the camera's pictures over MTP as soon as it connects; that reads the card, as always with MTP.

## 4. Writing files

`put` sends the file in pieces of 64 KB. The camera writes it to a temporary file `OMKDBG.TMP` in the target folder
(missing folders under `OMKIT` are made), then closes it, reads it back from the card and compares its size and CRC-32
with what the computer sent; only then the old file is removed and the new one renamed into its place. A difference,
a full card or a lost connection leaves the old file as it was (a temporary file without data for 30 s is removed).
While the camera writes a picture, the writes wait, like every other write of `core`. The new `CORE.BIN` and modules
run from the next power-on.

`rm` removes one file of the `OMKIT` folder (`write = on`), looks for it again afterwards and logs the removal
(`debug: C:\OMKIT\... removed`). It never removes `CORE.BIN` (nor a file whose name begins with `CORE.BIN`: the loader
takes such a name too), `OMKIT.INI`, `LOG\CORE.LOG` or a folder, and nothing while a `put` is under way.

**RAW files for the camera to develop.** Into `DCIM`, `put` writes one kind of file: a new RAW in the camera's own name
form, `DCIM\NNNOMSYS\PMDDnnnn.ORF` - the folder `100` to `999`, the month `1`-`9`, `A`, `B`, `C`, the day `01` to
`31`, the number `0001` to `9999` - so that a test can give the camera's playback a RAW of its choice (a ui script then
develops it, [config.md](config.md#123-ui-scripts-uiname)). Missing folders are made. A file that is already there is
never replaced (result 13), not even when a picture comes under that name while the data is on its way; take a number
the folder does not have. `rm` removes a file of the same form, `.ORF` or the camera's `.JPG`. The camera's own list of
its pictures is made at its start: restart it (`restart`) before the playback shows the new file. Any other path of
`DCIM` is refused by the tool and by the camera.

**Names.** Paths are given from the card's root, with `\` or `/`; folders are 8.3 names (A-Z, 0-9, `_`, `-`, `~`, any
case). `get` and `ls` also take a long file name as the last part: up to 39 printable characters, without
`\ / : * ? " < > |`, not beginning with a dot or a space and not ending with one - the names the film look lists.
`put` and `rm` take 8.3 file names only: the camera's file system reads long names but has no way to make, rename or
remove a file by its long name, and it bends a longer name into an 8.3 one without an error (`KDK5222HC.ISP` would
become `KDK5222H.CIS`). The tool and the camera refuse such a name (result 14) and nothing is written; a file of a
long name is put or removed from a computer: with a card reader, or with the camera in its USB mode **Storage**
(the card is then the computer's; `core` and this service are not at work). An 8.3 name that is only the short alias of a long one (FAT32 keeps
`KDK522~1.ISP` beside `KDK5222HC.ISP`) is refused as well: changing the alias alone would leave the long name's
entries behind.

## 5. The protocol

Three vendor operations of PTP, registered at every USB connection in the MTP mode, without a PTP session; the first
parameter is the sub-command. All are answered at once: card work is a job of the `core` task, and the computer asks
for its state (`STATUS`) and then for its result.

| Operation | Sub-commands (`p1`) |
|---|---|
| `0x9E00` (no data) | 1 `HELLO` (p1 `OMKD`, p2 protocol 1, p3 core version, p4 flags: 64 `RESTART` works, 128 `SHOOT`, 256 `INFO`, 2048 `usb-mtp` - the start after `RESTART` answers the USB dialog with MTP, 4096 `files` - `REMOVE` and long names in `PATH`; p5 power-on), 2 `STATUS` (p1 job, state, number; p2 result; p3 bytes; p4 CRC-32; p5 extra), 3 `LEVEL`, 4 `MARK`, 5 `SNAP`, 0x10 `READ` (offset, length), 0x11 `LIST` (from), 0x20 `WBEGIN` (size, CRC-32), 0x22 `WCOMMIT`, 0x23 `WABORT`, 0x24 `REMOVE` (the file at `PATH`; writes on), 0x30 `RESTART` (p2 `RBT!`; the job ends, the request follows 500 ms later: p5 of `STATUS`), 0x31 `SHOOT` (p2 0 state - at once: p1 state and waiting << 8, p2 pictures planned, p3 made, p4 not seen made, p5 step and steps << 16; 1 start, 2 stop - jobs), 0x32 `DSP` (a debug build with the image engine service, `hello` flag 1024 `dsp`; writes on: p1 mode - 0 our setter of the engine's job put in place and taken back, 1 the safe program, 2 the image at `PATH` - and the probe's number << 8, p2 slot and our wait in ms << 16, p3 the data buffer - its bytes (0 none, else a multiple of 64 up to 256 KB), its fill << 20 (0 a byte, 1 the pattern), the byte or the pattern's seed << 24 - and p4 the parameter words (bit i - word i) the buffer's address is added to; a job, its data by `XFER`: the service's code, the outcome, the firmware's result, the setter's verdict, the request's number, us to the setter, to the callback and to the wait's end, the number of result words, the buffer's address and bytes, the parameters' bytes, then the result words - see "The DSP bench" below); 0x40-0x4F kept free for camera control |
| `0x9E01` (to the computer) | 1 `BANKS` (both RAM bank headers), 2 `BANK` (bank, position, length: raw records), 3 `MEM` (address, length up to 16 KB), 4 `HIST`, 5 `XFER` (offset, length: a job's result), 6 `INFO` (text, `key=value` lines: `core`, `build`, `run`, `power-on`, `restart`, `shoot`..., `usb_auto` - how this start's USB came up after a restart over USB: `none`, `waiting`, `mtp-by-core`, `camera-own`, `timeout`, `scenario`, `too-old`, `no-hook`) |
| `0x9E02` (from the computer) | 1 `PATH` (the card path of the next job), 2 `TEXT` (the steps of the next `SHOOT` start, up to 255 printable characters), 3 `DSP_PAR` (the next `DSP` probe's parameters: whole words, up to 0x1700 bytes; empty clears them), 0x21 `WDATA` (offset: a piece of the file being written) |

Responses: `0x2001` OK, `0x2002` failed, `0x2005` no such sub-command, `0x200F` the write key is off, `0x2019` a job is
running, `0x201D` a parameter out of range. Job results (`STATUS` p2): 0 ok, 1 bad path, 2 cannot open, 3 card i/o, 4 size
differs, 5 CRC differs, 6 rename failed, 7 wrong state (a file open, a power-off or a restart under way), 8 timeout, 9
card, 10 restart not available (core 1.40-1.42), 11 a step not understood, 12 busy (a scenario runs or shoots), 13 a
file core needs or a folder (`REMOVE`), or a picture of `DCIM` that is there already (`WBEGIN`, `WCOMMIT`), 14 not possible with a long name.

**The DSP bench** (a debug build). A `DSP` probe of an image takes the parameters of the last `DSP_PAR`, which must
be exactly the image's parameter bytes; every `DSP` probe uses them up. With `p3` it also gets a data buffer in the
arena, 64-byte aligned at both ends and uncached, filled before the post with a byte or with the pattern, byte i =
`(i & 0xff) ^ ((i >> 8) * 0x9d & 0xff) ^ (seed * 0x5b & 0xff)`. The buffer's address is added to the parameter words
`p4` names, so the computer gives offsets in the buffer (a relocation), and the program finds it wherever the arena put
it. After the answer, the `XFER` record gives the buffer's address and size; `GET MEM` reads it (16 KB at a time) until
the next probe, which frees the image, the parameters and the buffer. While a request has no answer (a probe given up
by our wait) they all stay, and every new probe is refused with -7: the engine may still read or write them. Codes of a
refused probe: -8 the parameters (not the image's size, or a relocated word past them), -9 the buffer (its size, fill
or seed; a relocation without a buffer; parameters or a buffer for the safe program), -10 no memory. With
`[debug] dsp_spare = on` the image, the parameters and the buffer are made in the platform's spare memory alone (the
engine's first programs and data there); no room there - -10. The bench's service starts at power-on with a debug
build whatever the look: `[debug] dsp_bench = off` (default `on`) leaves it to the effects in RAW, as in a release
build, so with no module owning the look the image engine is not touched.

The formats of the RAM banks, records and snapshots are described in `src/core/include/omk_dring.h` and `omk_debug.h`;
`tools/omkdebug.py` reads them all. Since ring version 2 every record carries a CRC-32: a reader skips a damaged place
(RAM that lost bits, words overwritten) and goes on with the next whole record, and says how many bytes it skipped;
version 1 rings (core 1.40-1.44) are read as before, up to the first damaged record.

## 6. A test session

With `write = on`, a computer runs a whole test of a new build without touching the camera's buttons:

```text
python tools/omkdebug.py session --put build/CORE.BIN --put OMKIT.INI --scenario "look:Kodak Portra 400, stock" ^
    --restart --wait --pull-log --pull-pictures 2 -o run1
```

| Step | What happens | Checked |
|---|---|---|
| connect | waits for the camera in the MTP mode | the debug service answers; `write = on` when files are to be written |
| `--put` | each file into the `OMKIT` folder (a `.OMM` into `OMKIT\MODULES`; `FILE=OMKIT\PATH` for another place) | its CRC-32 read back from the card |
| `--scenario` | with `--restart`: the file `OMKIT\SHOOT.RUN` ([config.md](config.md#121-one-scenario-at-the-next-power-on-omkitshootrun)), which runs once at the next start (`--shots`, `--start-delay` go into it); without: the scenario starts now over USB | the steps are checked by the camera |
| `--restart` | the camera restarts and comes back | it left USB, then answers with a new run; the build that runs is the one of the `CORE.BIN` put |
| `--wait` | the scenario runs once the camera shoots: the tool asks you to take the cable out and to put it back when the pictures are made (or `--usb-off CMD --usb-on CMD` switch a hub's port off and on, for `--offline` seconds) | the camera comes back in the same run; the scenario's result |
| `--hands-free` | instead of `--restart` and `--wait`: the scenario runs with the cable in (below) | the result of this session in `OMKIT\SHOOT.END` |
| `--pull-log`, `--pull-pictures N` | the RAM logs of this power-on (`ramlog.txt`) and of the one before (`ramlog_prev.txt`; each also as read, `ramlog.bin`, `ramlog_prev.bin`), `CORE.LOG` and the last N pictures into the output folder; `--crumbs` adds the CPU optics layer's crumbs of core 1.46 and earlier (`crumbs.txt`), `--pull-mem ADDR:LEN` memory (`mem_ADDR.bin`, repeatable) | each piece's CRC-32 |

Every step has a time limit (`--connect-timeout`, `--restart-timeout`, `--scenario-timeout`); the first step that fails
ends the session with its reason and the exit status 1. With `--pull-log` the logs are pulled after a failed step too,
while the camera answers: when it restarted during the scenario, `ramlog_prev.txt` holds the log of the power-on that went
down, up to its last moment.

**The restart.** `core` asks the camera's firmware to restart the way its own USB and Wi-Fi reboot requests do: the
firmware does an ordinary power-off - it saves the settings, finishes and unmounts the card, `core` does its last save as
for the power lever - and sets a wake-up alarm of one second, after which the camera starts from scratch: the new
`CORE.BIN`, modules and `OMKIT.INI` run. The firmware takes this request only while the camera is connected in the MTP
mode; elsewhere it ignores it and `core` logs `the reboot request was not taken`. `omkdebug.py restart --ptp` sends the
firmware's own request without `core`. Switching the camera off with its lever while the cable is in does **not** restart
it: with a charging source the camera only stops and charges, and the lever brings it back without a new start; take the
battery out for a cold start.

**The USB mode after the restart.** The camera comes back with the cable in, so with its USB mode set to asking it
shows its USB dialog again. A debug build answers it by itself (`hello` lists the flag `usb-mtp`; `[debug] restart_mtp
= off` turns it off): when `core` posts the restart request it sets a one-shot flag, with the time of the request, in
the header of this power-on's RAM log bank - memory that outlives the restart; nothing goes to the card or to the
camera's settings. The next start takes the flag (and clears it), holds the USB choice at MTP the way a scenario
without hands holds it at charge only, and presses OK in the dialog, up to five times, 3 s apart; whichever item is
under the cursor becomes MTP. The hold is let go at the first choice, when the camera chose its mode itself (its USB
mode set to MTP or Storage: no dialog) or after 60 s. The log says which:

| Log line | Meaning |
|---|---|
| `debug: the start after a restart over USB N s ago: MTP held for the USB dialog, at most 60 s` | the flag was found |
| `debug: the USB dialog: OK pressed (1 of 5), the hook makes it MTP` | `core` answered the dialog |
| `debug: the USB dialog: MTP chosen after the debug restart (OK pressed 1 of 5, hook 1 times, ...)` | the camera is in MTP; the hold let go |
| `debug: after the debug restart MTP came without core's OK (the camera's USB mode, or a hand; ...)` | no dialog to answer |
| `debug: after the debug restart no USB choice in 60 s (...)` | the dialog was not answered: choose by hand |
| `debug: the run before asked for a restart over USB N s ago (more than 300 s): ...` | the request is older than 5 minutes - its restart did not come and the camera was switched on by hand: an ordinary start |
| `debug: the start after a restart over USB runs a scenario without hands: ...` | `SHOOT.RUN` with `hands_free = on` comes first: charge only |

An ordinary power-on finds no flag and shows the dialog as without OMKit; so does the start after a request the firmware
did not take (the flag is withdrawn with the warning `the reboot request was not taken`) and the start after
`restart --ptp`, which does not go through `core`. The camera does not take pictures in the MTP mode, which is why the
cable has to go out for the scenario - or the session goes without hands.

**After a crash in a session.** A reset the session did not ask for (a crash it hunts) restarts the camera with the
cable in as well. With `[debug] session_mtp = on` (the default) every job of the computer marks this power-on's bank,
with the second of the job; a start after a run that did not reach the end of a power-off takes the mark once and, if
the job was at most 120 s before by the subprocessor's clock, answers the dialog with MTP the same way:
`debug: the start after a reset in a session over USB, its last job N s ago: MTP held for the USB dialog, at most 60 s`.
A power-off, a later start (`... N s after its last job over USB (more than 120 s): an ordinary start`) or a clock
without a second gives an ordinary start. A scenario without hands counts as a session too: while it holds USB the mark
is renewed every 10 s, so a reset in the middle of the scenario brings the camera back on MTP without a hand, and the
computer finds the run with the reset as the run before (`postmortem`).

**Waiting for the camera.** After the restart the tool reads Windows' device list anew at every attempt (every 2 s): a
list kept from the program's start does not show a camera that came back. A camera that stays in the list but does not
open for 20 s, or no camera in the list for 40 s, gets one rescan of the devices per wait (`--rescan CMD`, by default
`pnputil /scan-devices`, which needs an administrator's console; `--rescan ""` for none). A request the firmware did not
take is sent once more. When the camera does not come back, the failure says what the tool saw: no camera in the list
at all, one in the list that did not open, one whose `core` did not answer, or one still in the run before.

**Without hands.** `--hands-free` needs `--scenario` and a `core` that has it (`hello` lists the flag `hands-free`, or
put such a `CORE.BIN` in the same session):

```text
python tools/omkdebug.py session --put build/CORE.BIN --scenario keep --shots 3 --hands-free --pull-log ^
    --pull-pictures 3 -o run2
```

The tool writes `OMKIT\SHOOT.RUN` with `hands_free = on` and a session name ([config.md](config.md#122-without-hands-hands_free--on-in-shootrun)),
restarts the camera and waits. The camera starts again with the cable in but keeps it as charge only - it shoots and is
not on the computer -, runs the scenario, writes its result, restarts once more and comes back in the MTP mode; the
tool then reads the result, and `--pull-log` takes the RAM log of the scenario's run (`ramlog_prev.txt`, the power-on
before) with `CORE.LOG`. Leave the camera's USB mode at asking: `core` answers the dialog itself, with "charge only" for
the scenario and with MTP after it; with the mode set to MTP the camera connects before `core` could hold USB, and the
scenario ends at once (the tool says so). The tool's verdicts:

| What the tool says | What happened |
|---|---|
| `scenario: done: N of N pictures made` | all well; exit status 0 |
| `scenario: failed: ... (why)` | the scenario ended badly (`why` from the camera); the logs are pulled all the same |
| `the camera stayed on USB - the restart request was not taken` | the first restart did not happen (`--restart`: not even at the second request) |
| `the camera did not restart at the end` | `core` kept the camera on: it was connected to the computer before USB could be held |
| `the camera came up connected to the computer with the scenario waiting` | a `core` that did not hold USB; the scenario is stopped |
| `the camera is on USB but OMKit does not answer` | `core` does not run: the camera came on from charging by the cable without a full start (any step of any session says this after 15 s); switch it off with the lever and on again |
| `no camera in N s` | the camera hangs, stays off or stays in charge only: take the battery out and put it back, switch the camera on, then pull the log (the scenario's run is the one before) |
