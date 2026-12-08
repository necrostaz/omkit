#!/bin/sh
# Run the host tests built by `make -C OMKit test` (OMKit/Makefile builds the programs; run from OMKit/).
#
#   sh tests/host/run.sh <dir of the test programs> <host C compiler> <release|debug> [<module dir> <MN10300 prefix> <python>]
#
# The build's kind is the one the programs were compiled as (OMKit/Makefile, BUILD): the tests of the debug kind's own
# parts - the test scenario, the scenario without hands, the debug service - run for a debug build only, and the group
# "kind" of test_core checks what each kind does with the debug build's settings.
# <module dir> holds HELLO.OMM built with the MN10300 toolchain and <MN10300 prefix> is its tool prefix
# (.../bin/mn10300-elf-); without them (empty) the module loader and the firmware symbol checks are skipped.
# Each program runs in a fresh temporary folder (it stands for the card); prints one line per check and exits 1 when
# any check failed.
set -u
BIN=$1
HOST_CC=$2
KIND=$3
MODS=${4:-}
TC=${5:-}
PYTHON=${6:-python3}

failed=0
pass() { echo "  ok    $1"; }
fail() { echo "  FAIL  $1"; failed=1; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM

# core parts (tests/host/test_core.c): the default group, then cfg, mem, power, the lever off without a power-off, the
# hold of card writes in a half-press and the build's kind, each on its own empty "card"
for group in all cfg mem spare power lever uihold kind; do
    mkdir "$tmp/$group"
    arg=$group
    [ "$group" = all ] && arg=
    # shellcheck disable=SC2086  # no argument for the default group
    out=$("$BIN/test_core" "$tmp/$group" $arg 2>&1)
    if [ "$out" = ok ]; then pass "core: $group"; else fail "core: $group"; echo "$out" | sed 's/^/        /'; fi
done

# The optics layer as a user gets it (core/optics.c), both build kinds: 1 - no [optics] section, 2 - no OMKIT.INI (the
# sample written): on, the field set's values, the stills get the layer; 4 - layer = off: nothing installed. 3, a
# release build only: the keys of a debug build in [optics] - none read, one warning
for phase in 1 2 3 4; do
    [ "$phase" = 3 ] && [ "$KIND" = debug ] && continue
    mkdir "$tmp/layer_default$phase"
    out=$("$BIN/test_core" "$tmp/layer_default$phase" layer_default $phase 2>&1)
    if [ "$out" = ok ]; then pass "core: optics layer by default $phase"; else fail "core: optics layer by default $phase"; echo "$out" | sed 's/^/        /'; fi
done

if [ "$KIND" = debug ]; then
# The memory probe ([debug] mem_probe): read and sample over a part of the stand-in W1, the next run's count, refusals
mkdir "$tmp/memprobe"
out=$("$BIN/test_core" "$tmp/memprobe" memprobe 2>&1)
if [ "$out" = ok ]; then pass "core: memory probe"; else fail "core: memory probe"; echo "$out" | sed 's/^/        /'; fi

# The optics probe's cached read (core/optics.c): three power-ons in one folder - armed only with the log and the state on
# the card, a reset while armed stops it, another run number starts again
mkdir "$tmp/optics"
for phase in 1 2 3; do
    out=$("$BIN/test_core" "$tmp/optics" optics $phase 2>&1)
    if [ "$out" = ok ]; then pass "core: optics, power-on $phase"; else fail "core: optics, power-on $phase"; echo "$out" | sed 's/^/        /'; fi
done

# The optics probe's bisection: substages armed one by one with the log and the state on the card, a reset stops it at
# the one before, another run number starts again; a run from a substage on, a test that resets lets it go on
mkdir "$tmp/bisect"
for phase in 1 2 3 4 5 6 7; do
    out=$("$BIN/test_core" "$tmp/bisect" bisect $phase 2>&1)
    if [ "$out" = ok ]; then pass "core: optics bisection, power-on $phase"; else fail "core: optics bisection, power-on $phase"; echo "$out" | sed 's/^/        /'; fi
done

# The optics step's probe of the image engine ([optics] dsp_probe, a debug build's): the keys, the step with the layer
# off, the image and its blocks after the DSP service's start, each failure turning it off
for phase in 1 2 3 4 5; do
    mkdir "$tmp/dsp_probe$phase"
    out=$("$BIN/test_core" "$tmp/dsp_probe$phase" dsp_probe $phase 2>&1)
    if [ "$out" = ok ]; then pass "core: optics dsp probe $phase"; else fail "core: optics dsp probe $phase"; echo "$out" | sed 's/^/        /'; fi
done

# The optics schedule: one entry a press, the loop or the sleep with it, bad entries left out
mkdir "$tmp/schedule"
out=$("$BIN/test_core" "$tmp/schedule" schedule 2>&1)
if [ "$out" = ok ]; then pass "core: optics schedule"; else fail "core: optics schedule"; echo "$out" | sed 's/^/        /'; fi

# The optics layer's settings: strengths alone (the jobs get L4, defaults), a schedule of layer substages (route 403,
# byte positions, warnings)
for phase in 1 2; do
    mkdir "$tmp/layer$phase"
    out=$("$BIN/test_core" "$tmp/layer$phase" layer $phase 2>&1)
    if [ "$out" = ok ]; then pass "core: optics layer settings $phase"; else fail "core: optics layer settings $phase"; echo "$out" | sed 's/^/        /'; fi
done
# ... and its further sets: schedule entries L4:X with [optics.X] over [optics]
mkdir "$tmp/layer_sets"
out=$("$BIN/test_core" "$tmp/layer_sets" layer_sets 2>&1)
if [ "$out" = ok ]; then pass "core: optics layer settings by the press"; else fail "core: optics layer settings by the press"; echo "$out" | sed 's/^/        /'; fi
# ... and the field's: [optics] layer = on, the strengths from the look's rows, the steps and the day's keys
mkdir "$tmp/layer_rows"
out=$("$BIN/test_core" "$tmp/layer_rows" layer_rows 2>&1)
if [ "$out" = ok ]; then pass "core: optics layer by the look's rows"; else fail "core: optics layer by the look's rows"; echo "$out" | sed 's/^/        /'; fi

# The test scenario (tests/host/test_shoot.c): its state machine against a simulated camera, by keys and by wifi events
for path in keys wifi; do
    mkdir "$tmp/shoot_$path"
    out=$("$BIN/test_shoot" "$tmp/shoot_$path" $path 2>&1)
    if [ "$out" = ok ]; then pass "core: test scenario ($path)"; else fail "core: test scenario ($path)"; echo "$out" | sed 's/^/        /'; fi
done

# The scenario without hands (core/handsfree.c), each case a start of its own: the hold, the USB dialog answered, the
# result file and the restart (full); MTP asked for once at the start after it (next); connected to the computer before
# the hold (missed); the application stuck, the power-off job not taken, the watchdog (stuck); a step not understood: the
# end at once (badstep); not from OMKIT.INI (ini)
for case in full next missed stuck badstep ini; do
    mkdir "$tmp/hands_$case"
    out=$("$BIN/test_shoot" "$tmp/hands_$case" hands $case 2>&1)
    if [ "$out" = ok ]; then pass "core: hands-free ($case)"; else fail "core: hands-free ($case)"; echo "$out" | sed 's/^/        /'; fi
done
fi

# A module sees only src/sdk/include: the public header declares no driver, and the driver header is not there
if printf '#include "omk_api.h"\n#ifdef OMK_DRV_H\n#error driver\n#endif\nint f(const omk_api *a) { return a->version; }\n' |
        "$HOST_CC" -x c -fsyntax-only -Werror -Isrc/sdk/include - && [ ! -e src/sdk/include/omk_drv.h ]; then
    pass "sdk: no driver in the module API"
else
    fail "sdk: no driver in the module API"
fi

# The debug service (tests/host/test_debug.c): the RAM ring over power-ons (a torn end, wrap, a damaged header), the
# memory the computer may read, the USB operations and their jobs, no card writes, MTP answered after a restart over USB
# (usbmtp, usbmtp_off, usbmtp_scenario, usbmtp_session), the series of DSP table word changes (dspcycles; with the
# post, by bursts, in a job: dspcycles_post); each on its own empty "card"
if [ "$KIND" = debug ]; then
for group in ring memread proto write nocard stuck usbmtp usbmtp_off usbmtp_scenario usbmtp_session dspcycles dspcycles_post; do
    mkdir "$tmp/debug_$group"
    out=$("$BIN/test_debug" "$tmp/debug_$group" $group 2>&1)
    if [ "$out" = ok ]; then pass "debug: $group"; else fail "debug: $group"; echo "$out" | sed 's/^/        /'; fi
done
fi

# The black-and-white rule of an ISP block (omk_ispb_mono) and FILMLOOK's use of it after its filter (edits_mono):
# a line is the parts present, Cb, Cr, the nine matrix numbers, the filter 0..8 and its level; the answer is
# "omk_ispb_mono edits_mono". Present bits: 0x1f all, 0x1 the matrix, 0x8 the gains.
cat > "$tmp/ispb.in" <<'EOF'
31 0 0 19 62 47 19 62 47 19 62 47 0 0
31 144 182 25 57 46 24 58 46 24 57 47 0 0
31 136 172 80 41 7 5 101 22 7 13 108 0 0
31 136 172 40 60 28 42 58 28 40 60 28 0 0
31 136 172 40 60 28 43 57 28 40 60 28 0 0
23 0 0 80 41 7 5 101 22 7 13 108 0 0
31 0 172 80 41 7 5 101 22 7 13 108 0 0
30 136 172 19 62 47 19 62 47 19 62 47 0 0
0 0 0 0 0 0 0 0 0 0 0 0 0 0
31 0 0 19 62 47 19 62 47 19 62 47 3 2
31 144 182 25 57 46 24 58 46 24 57 47 1 2
30 136 172 0 0 0 0 0 0 0 0 0 8 3
EOF
# Expected, line by line: equal-row matrix with zero gains, near-equal rows (within 2), a colour matrix, rows 2 and 3
# apart (2/3 threshold), gains absent so the matrix decides, Cb 0 with gains given, no matrix (the base mode's colour),
# nothing present, a black-and-white filter keeps zero-gain mono, a filter's unequal rows make a row-equal mono a colour
# one, a filter sets the matrix bit with unequal rows
cat > "$tmp/ispb.want" <<'EOF'
1 1
1 1
0 0
1 1
0 0
0 0
1 1
0 0
0 0
1 1
1 0
0 0
EOF
if "$BIN/test_ispb" < "$tmp/ispb.in" | sed 's/ *$//' > "$tmp/ispb.out" && cmp -s "$tmp/ispb.out" "$tmp/ispb.want"; then
    pass "ispb: black-and-white rule"
else
    fail "ispb: black-and-white rule"
    diff "$tmp/ispb.want" "$tmp/ispb.out" | sed 's/^/        /'
fi

# FILMLOOK's .isp file code (tests/host/test_ispfile.c): the table CRC-32 against the bit-wise one, and the bundled
# presets through the file checks
if out=$("$BIN/test_ispfile" resources/modules/filmlook/presets/*.ISP 2>&1) && [ "$out" = ok ]; then
    pass "filmlook: .isp file checks and CRC-32 ($(ls resources/modules/filmlook/presets/*.ISP | wc -l) bundled presets)"
else
    fail "filmlook: .isp file checks and CRC-32"
    echo "$out" | sed 's/^/        /'
fi

# FILMLOOK's start (tests/host/test_filmlook.c): the module's own code against a stand-in for core, with the bundled
# presets. "first" leaves the look on with an edited preset in the store kept in the folder; the others are later
# power-ons from that store
mkdir "$tmp/filmlook"
for what in first again leftlook notnatural gone notlisted format2; do
    out=$("$BIN/test_filmlook" "$tmp/filmlook" resources/modules/filmlook/presets "$what" 2>&1)
    if [ "$out" = ok ]; then pass "filmlook start: $what"; else fail "filmlook start: $what"; echo "$out" | sed 's/^/        /'; fi
done

# FILMLOOK's lens (API 21): the types from core, the default lens, the dials' events, the record (an empty "card")
for what in lens nolens; do
    mkdir "$tmp/film$what"
    out=$("$BIN/test_filmlook" "$tmp/film$what" resources/modules/filmlook/presets "$what" 2>&1)
    if [ "$out" = ok ]; then pass "filmlook lens: $what"; else fail "filmlook lens: $what"; echo "$out" | sed 's/^/        /'; fi
done

# FILMLOOK's tables under the editors (the same program, an empty "card"): every preset with a row of curve edits -
# each block byte for byte the file's with the edits - and the pacing of quick edits
mkdir "$tmp/filmedits"
out=$("$BIN/test_filmlook" "$tmp/filmedits" resources/modules/filmlook/presets edits 2>&1)
if [ "$out" = ok ]; then pass "filmlook edits: the blocks and the pace"; else fail "filmlook edits"; echo "$out" | sed 's/^/        /'; fi

# The driver's plain C parts (src/platform/om5m2/fw1100): the grain texture's fill by rows against the word-by-word
# one and the definition; the editors' quarter sine table against the full one it replaced; the optics probe's address
# checks, sum and stripes; the handing of its work to its worker task (request, answer, stop, the limits); the layer's
# curves, read, Gaussians (their sigma) and words, and the fast code against the first version (the same values); the column's switches;
# the DSP service's request (post, wait, answer, given up, one caller at a time) and the setter's check of the record;
# the optics step's probe of the engine (the CPU's sums against the program's model, the band, the states); the
# two-dial items' steps (the grain item, the lens item); the optics pool's words (the layer's buffer or the lens's
# containers: take, release, give); the read-only probe's walk of a heap's list; the phase `raw`'s descriptor, requests, mark,
# guards and dump header
for t in test_texfill test_edtrig test_optprobe test_optwork test_optpool test_dspwork test_dspprobe test_fxprobe test_fxraw test_lz4 test_optlayer test_rowsw test_dial2; do
    if out=$("$BIN/$t" 2>&1) && [ "$out" = ok ]; then pass "driver: ${t#test_}"; else fail "driver: ${t#test_}"; echo "$out" | sed 's/^/        /'; fi
done

# The effects' pipeline (src/core/include/omk_fx.h, tests/host/test_fx.c): the table, the plan of every subset, the
# lease's layout and the heap's reserve, the executor's ways out of a failure
if out=$("$BIN/test_fx" 2>&1) && [ "$out" = ok ]; then pass "core: effects pipeline"; else fail "core: effects pipeline"; echo "$out" | sed 's/^/        /'; fi

# Bloom's and Halation's requests (src/core/include/omk_fxbh.h, tests/host/test_fxbh.c): the words of each request against
# the PC model's, the refusals and their codes, the integer helpers
if out=$("$BIN/test_fxbh" 2>&1) && [ "$out" = ok ]; then pass "core: bloom and halation requests"; else fail "core: bloom and halation requests"; echo "$out" | sed 's/^/        /'; fi

# Halation II's requests (src/core/include/omk_fxh2.h, tests/host/test_fxh2.c): the words of the source's and the
# addition's requests against the PC's model, the refusals, the black-and-white tables, the rounded division
if out=$("$BIN/test_fxh2" 2>&1) && [ "$out" = ok ]; then pass "core: halation II requests"; else fail "core: halation II requests"; echo "$out" | sed 's/^/        /'; fi

# The lens on the mosaic (src/core/include/omk_fxlens.h, tests/host/test_fxlens.c): the requests of its two stages for the
# fitted variants and every mix of the halo's grids against the PC's model, the refusals and their codes, the helpers
if out=$("$BIN/test_fxlens" 2>&1) && [ "$out" = ok ]; then pass "core: lens requests"; else fail "core: lens requests"; echo "$out" | sed 's/^/        /'; fi

# The DSP image's check (tests/host/test_dspimg.c): good images, each refusal, the edges; in a debug build also its load
# from the card and the service's start and power steps
mkdir "$tmp/dspimg"
out=$("$BIN/test_dspimg" "$tmp/dspimg" 2>&1)
if [ "$out" = ok ]; then pass "core: DSP images"; else fail "core: DSP images"; echo "$out" | sed 's/^/        /'; fi

# The lens (tests/host/test_lens.c): its table's check, the parameter blocks of the engine's programs, its start with the
# tables and programs on a card and the look owner's choice
mkdir "$tmp/lens"
out=$("$BIN/test_lens" "$tmp/lens" 2>&1)
if [ "$out" = ok ]; then pass "core: lens"; else fail "core: lens"; echo "$out" | sed 's/^/        /'; fi
# ... and its start and switches with the optics pool (the containers in the layer's buffer, read again for the lens)
mkdir "$tmp/lenspool"
out=$("$BIN/test_lens" "$tmp/lenspool" pool 2>&1)
if [ "$out" = ok ]; then pass "core: lens (optics pool)"; else fail "core: lens (optics pool)"; echo "$out" | sed 's/^/        /'; fi
# ... and with spare memory: the containers and blocks there for good, no pool; spare memory given up - no lens
mkdir "$tmp/lensspare"
out=$("$BIN/test_lens" "$tmp/lensspare" spare 2>&1)
if [ "$out" = ok ]; then pass "core: lens (spare memory)"; else fail "core: lens (spare memory)"; echo "$out" | sed 's/^/        /'; fi

if [ -z "$MODS" ] || [ -z "$TC" ]; then
    echo "  skip  module loader and firmware symbol checks: no MN10300 toolchain (docs/build.md)"
    exit $failed
fi

# The module loader with a real HELLO.OMM (tests/host/test_mod.c): relocation, API, refusals, unloading
for what in load fail power; do
    mkdir "$tmp/mod_$what"
    out=$("$BIN/test_mod" "$tmp/mod_$what" "$MODS/HELLO.OMM" "$what" 2>&1)
    if [ "$out" = ok ]; then pass "loader: $what"; else fail "loader: $what"; echo "$out" | sed 's/^/        /'; fi
done

# A module cannot refer to the firmware: the link fails, and when forced, mkmod refuses the undefined symbol
echo 'void fw(void); int module_init(void) { fw(); return 0; }' > "$tmp/bad.c"
flags="-Os -ffreestanding -nostdlib -nostartfiles -Isrc/sdk/include -Wl,-q -Wl,-T,src/modules/module.ld"
# shellcheck disable=SC2086
if "${TC}gcc" $flags "$tmp/bad.c" -o "$tmp/a.elf" 2>/dev/null; then
    fail "module: a firmware symbol is not linked"
else
    pass "module: a firmware symbol is not linked"
fi
rc=0
# shellcheck disable=SC2086
"${TC}gcc" $flags -Wl,--unresolved-symbols=ignore-all "$tmp/bad.c" -o "$tmp/b.elf" > "$tmp/mkmod.err" 2>&1 &&
    { $PYTHON tools/mkmod.py build "$tmp/b.elf" "$tmp/B.OMM" --name BAD > /dev/null 2> "$tmp/mkmod.err" || rc=$?; }
if [ "$rc" = 1 ] && grep -q _fw "$tmp/mkmod.err"; then
    pass "module: mkmod refuses an undefined symbol"
else
    fail "module: mkmod refuses an undefined symbol"
    sed 's/^/        /' "$tmp/mkmod.err" 2>/dev/null
fi
exit $failed
