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
# any check failed. ONLY=<topics> in the environment runs the groups of those topics alone (below).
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

# ONLY=<topic>[,<topic>...] in the environment (make test ONLY=... or CHANGED=<branch>, tests/areas.py): only the groups
# of those topics run, each other group says it is skipped; empty or "all" - every group, "none" - no group
ONLY=${ONLY:-}
[ -z "$ONLY" ] || [ "$ONLY" = all ] || echo "  only the groups of the topics: $ONLY"
want() {
    label=$1
    shift
    if [ -z "$ONLY" ] || [ "$ONLY" = all ]; then return 0; fi
    for t in "$@"; do
        case ",$ONLY," in *",$t,"*) return 0 ;; esac
    done
    echo "  skip  $label ($*): not among the topics chosen"
    return 1
}

if want "core parts" core ini power; then
# core parts (tests/host/test_core.c): the default group, then cfg, an OMKIT.INI that does not open, mem, power, the lever
# off without a power-off, the hold of card writes in a half-press and the build's kind, each on its own empty "card"
for group in all cfg noread mem spare power lever uihold ispx kind; do
    mkdir "$tmp/$group"
    arg=$group
    [ "$group" = all ] && arg=
    # shellcheck disable=SC2086  # no argument for the default group
    out=$("$BIN/test_core" "$tmp/$group" $arg 2>&1)
    if [ "$out" = ok ]; then pass "core: $group"; else fail "core: $group"; echo "$out" | sed 's/^/        /'; fi
done
fi

if want "the hook broker" core modules ext; then
# The hook broker (tests/host/test_hook.c): claims all or nothing, sites held by core or another owner, release, declared sites, saved cells
mkdir "$tmp/hook"
out=$("$BIN/test_hook" "$tmp/hook" 2>&1)
if [ "$out" = ok ]; then pass "core: hook broker"; else fail "core: hook broker"; echo "$out" | sed 's/^/        /'; fi
fi

if want "effects in RAW" fx core; then
# The effects in RAW as a user sets them (core/fxphase.c), both build kinds: no [optics] section and no programs (a
# release build: one warning, no phase), effects = off, the old keys of the optics layer (one warning), the programs
# with lens = off and lens = on without a lens table, the DSP service not started
for phase in 1 2 3 4 5 6 7 8 9; do
    mkdir "$tmp/effects$phase"
    out=$("$BIN/test_core" "$tmp/effects$phase" effects $phase 2>&1)
    if [ "$out" = ok ]; then pass "core: effects in RAW, settings $phase"; else fail "core: effects in RAW, settings $phase"; echo "$out" | sed 's/^/        /'; fi
done
fi

if want "debug parts of core" debugsvc core; then
if [ "$KIND" = debug ]; then
# The memory probe ([debug] mem_probe): read and sample over a part of the stand-in W1, the next run's count, refusals
mkdir "$tmp/memprobe"
out=$("$BIN/test_core" "$tmp/memprobe" memprobe 2>&1)
if [ "$out" = ok ]; then pass "core: memory probe"; else fail "core: memory probe"; echo "$out" | sed 's/^/        /'; fi

# The test scenario (tests/host/test_shoot.c): its state machine against a simulated camera, by keys and by wifi events
for path in keys wifi; do
    mkdir "$tmp/shoot_$path"
    out=$("$BIN/test_shoot" "$tmp/shoot_$path" $path 2>&1)
    if [ "$out" = ok ]; then pass "core: test scenario ($path)"; else fail "core: test scenario ($path)"; echo "$out" | sed 's/^/        /'; fi
done

# The scenario without hands (core/handsfree.c), each case a start of its own: the hold, the USB dialog answered, the
# result file and the restart (full); MTP asked for once at the start after it (next); connected to the computer before
# the hold (missed); the application stuck, the power-off job not taken, the watchdog (stuck); a step not understood: the
# end at once (badstep); the restart after a passing state of the application, or after 5 s of it (calm, calmlong); not
# from OMKIT.INI (ini)
for case in full next missed stuck badstep calm calmlong ini; do
    mkdir "$tmp/hands_$case"
    out=$("$BIN/test_shoot" "$tmp/hands_$case" hands $case 2>&1)
    if [ "$out" = ok ]; then pass "core: hands-free ($case)"; else fail "core: hands-free ($case)"; echo "$out" | sed 's/^/        /'; fi
done
fi
fi

if want "the SDK" modules; then
# A module sees only src/sdk/include: the public header declares no driver, and the driver header is not there
if printf '#include "omk_api.h"\n#ifdef OMK_DRV_H\n#error driver\n#endif\nint f(const omk_api *a) { return a->version; }\n' |
        "$HOST_CC" -x c -fsyntax-only -Werror -Isrc/sdk/include - && [ ! -e src/sdk/include/omk_drv.h ]; then
    pass "sdk: no driver in the module API"
else
    fail "sdk: no driver in the module API"
fi
fi

if want "the debug service" debugsvc; then
# The debug service (tests/host/test_debug.c): the RAM ring over power-ons (a torn end, wrap, a damaged header), the
# memory the computer may read, the USB operations and their jobs, long names and the removal of files (files), no card
# writes, MTP answered after a restart over USB (usbmtp, usbmtp_off, usbmtp_scenario), and after a reset in a session
# (usbmtp_session); each on its own empty "card"
if [ "$KIND" = debug ]; then
for group in ring memread proto write files nocard stuck usbmtp usbmtp_off usbmtp_scenario usbmtp_session; do
    mkdir "$tmp/debug_$group"
    out=$("$BIN/test_debug" "$tmp/debug_$group" $group 2>&1)
    if [ "$out" = ok ]; then pass "debug: $group"; else fail "debug: $group"; echo "$out" | sed 's/^/        /'; fi
done
fi
fi

if want "the ISP block's black and white" filmlook creatprf; then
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
# nothing present, a black-and-white filter keeps zero-gain mono, the filter's equal rows keep a row-equal mono one
# black and white, a colour preset takes no filter (no matrix part: the base mode's colour)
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
1 1
0 0
EOF
if "$BIN/test_ispb" < "$tmp/ispb.in" | sed 's/ *$//' > "$tmp/ispb.out" && cmp -s "$tmp/ispb.out" "$tmp/ispb.want"; then
    pass "ispb: black-and-white rule"
else
    fail "ispb: black-and-white rule"
    diff "$tmp/ispb.want" "$tmp/ispb.out" | sed 's/^/        /'
fi
fi

if want "FILMLOOK" filmlook; then
# FILMLOOK's colour filter of black-and-white presets (tests/host/test_filter.c): equal rows summing to 128 within a step
# of the real numbers, for every filter and level on the bundled black-and-white presets and the identity; the bounds
if out=$("$BIN/test_filter" resources/modules/filmlook/presets 2>&1) && [ "$out" = ok ]; then
    pass "filmlook: colour filter"
else
    fail "filmlook: colour filter"
    echo "$out" | sed 's/^/        /'
fi

# FILMLOOK's .isp file code (tests/host/test_ispfile.c): the table CRC-32 against the bit-wise one, and the bundled
# presets through the file checks
if out=$("$BIN/test_ispfile" resources/modules/filmlook/presets/*.ISP 2>&1) && [ "$out" = ok ]; then
    pass "filmlook: .isp file checks and CRC-32 ($(ls resources/modules/filmlook/presets/*.ISP | wc -l) bundled presets)"
else
    fail "filmlook: .isp file checks and CRC-32"
    echo "$out" | sed 's/^/        /'
fi

# core's film look service (tests/host/test_look.c): what the look's owner hears in a core loop, a favourite's event also
# with the look off
if out=$("$BIN/test_look" 2>&1) && [ "$out" = ok ]; then pass "core: film look service"; else fail "core: film look service"; echo "$out" | sed 's/^/        /'; fi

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

# FILMLOOK's favourites (API 26): the list itself (tests/host/test_favs.c), then the module with it - an empty "card",
# the power-on after it, favorites lowered below its slots (a copy of that card), a power-on with a slot in force (a copy
# too), the files of its slots changed or not listed, favorites = 0, core without the row
if out=$("$BIN/test_favs" 2>&1) && [ "$out" = ok ]; then pass "filmlook: favourites list"; else fail "filmlook: favourites list"; echo "$out" | sed 's/^/        /'; fi
mkdir "$tmp/filmfavs" "$tmp/filmfavsoff" "$tmp/filmfavsnorow"
for what in favs favsagain favscut favsover favsgone favsoff favsnorow; do
    case $what in favsoff|favsnorow) dir="$tmp/film$what" ;; favscut|favsover) cp -r "$tmp/filmfavs" "$tmp/film$what"; dir="$tmp/film$what" ;;
        *) dir="$tmp/filmfavs" ;; esac
    out=$("$BIN/test_filmlook" "$dir" resources/modules/filmlook/presets "$what" 2>&1)
    if [ "$out" = ok ]; then pass "filmlook favourites: $what"; else fail "filmlook favourites: $what"; echo "$out" | sed 's/^/        /'; fi
done

# FILMLOOK's tables under the editors (the same program, an empty "card"): every preset with a row of curve edits -
# each block byte for byte the file's with the edits - and the pacing of quick edits
mkdir "$tmp/filmedits"
out=$("$BIN/test_filmlook" "$tmp/filmedits" resources/modules/filmlook/presets edits 2>&1)
if [ "$out" = ok ]; then pass "filmlook edits: the blocks and the pace"; else fail "filmlook edits"; echo "$out" | sed 's/^/        /'; fi
fi

if want "the driver's parts" core; then
# The driver's plain C parts (src/platform/om5m2/fw1100): the grain texture's fill by rows against the word-by-word
# one and the definition; the editors' quarter sine table against the full one it replaced; the bus and window checks,
# sum and stripes; the DSP service's request (post, wait, answer, given up, one caller at a time) and the setter's check
# of the record; the read-only probe's walk of a heap's list; the phase `raw`'s descriptor, requests, mark, guards and
# dump header; the column's switches; the two-dial items' steps (the grain item, the lens item); the favourites row's
# steps, hints and INFO; the counters' font and the favourites row's lines; the hints' frame and the hints built from a
# font (one the test makes); the look's column; a picture profile's shot fields (gradation Normal, so that the contrast
# chooses the tone); Live ND32's and ND64's virtual values; the shifts of the sectors' data (ISP extras)
for t in test_texfill test_edtrig test_optprobe test_dspwork test_fxprobe test_fxraw test_rowsw test_dial2 test_favstep test_capfont test_hintfont test_filtrow test_lookcol test_profshot test_ndvirt test_ispshift; do
    if out=$("$BIN/$t" 2>&1) && [ "$out" = ok ]; then pass "driver: ${t#test_}"; else fail "driver: ${t#test_}"; echo "$out" | sed 's/^/        /'; fi
done
fi

if want "the effects' requests" fx; then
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
fi

if want "DSP images" dsp fx; then
# The DSP image's check (tests/host/test_dspimg.c): good images, each refusal, the edges; in a debug build also its load
# from the card and the service's start and power steps
mkdir "$tmp/dspimg"
out=$("$BIN/test_dspimg" "$tmp/dspimg" 2>&1)
if [ "$out" = ok ]; then pass "core: DSP images"; else fail "core: DSP images"; echo "$out" | sed 's/^/        /'; fi
fi

if want "the lens" fx; then
# The lens (tests/host/test_lens.c): its table's check, its records of mode raw read from a card, the types listed to
# the look's owner and its choice
mkdir "$tmp/lens"
out=$("$BIN/test_lens" "$tmp/lens" 2>&1)
if [ "$out" = ok ]; then pass "core: lens"; else fail "core: lens"; echo "$out" | sed 's/^/        /'; fi
fi

if want "the job hooks" grain fx; then
# The look's job hooks (tests/host/test_grain.c): the effects in RAW get them whatever the grain - no grain asked, an
# empty grain folder, a container left out, with a tile (the grain's own), the install failing, the phase off
for c in none empty bad tile fail off; do
    mkdir "$tmp/grain_$c"
    out=$("$BIN/test_grain" "$tmp/grain_$c" $c 2>&1)
    if [ "$out" = ok ]; then pass "core: job hooks, $c"; else fail "core: job hooks, $c"; echo "$out" | sed 's/^/        /'; fi
done
fi

if want "a module's drawing" core modules ext; then
# core.draw's check of a drawing (look.c cani_check_lim): 256 x 256, 720 x 480 only when asked, the limits given
if out=$("$BIN/test_cani" 2>&1) && [ "$out" = ok ]; then pass "core: drawings checked (core.draw)"; else fail "core: drawings checked (core.draw)"; echo "$out" | sed 's/^/        /'; fi
fi

if want "the settings list" core modules ext; then
# om5m2.settings' list (setlist.h): listed ids only, stock values only
if out=$("$BIN/test_setlist" 2>&1) && [ "$out" = ok ]; then pass "om5m2: settings list"; else fail "om5m2: settings list"; echo "$out" | sed 's/^/        /'; fi
fi

if want "the grain index" grain; then
# The grain headers' index (tests/host/test_grain.c index<n>, a debug build's test hook): seven power-ons in one folder
if [ "$KIND" = debug ]; then
mkdir "$tmp/grainidx"
for phase in 1 2 3 4 5 6 7; do
    out=$("$BIN/test_grain" "$tmp/grainidx" index$phase 2>&1)
    if [ "$out" = ok ]; then pass "core: grain headers' index, power-on $phase"; else fail "core: grain headers' index, power-on $phase"; echo "$out" | sed 's/^/        /'; fi
done
fi
fi

if want "packed pictures" creatprf; then
# CREATPRF's packed pictures (packbits.h): the runs give the bytes back, damaged runs refused; and the module's own
# pictures packed by tools/packpics.py, as the build does, unpacked by the C as CREATPRF does
pics=resources/modules/creatprf/icons
if out=$("$PYTHON" tools/packpics.py "$pics" "$tmp/pics" >/dev/null 2>&1 && "$BIN/test_packbits" "$pics" "$tmp/pics" 2>&1) &&
    [ "$out" = ok ]; then
    pass "creatprf: packed pictures (the module's own through tools/packpics.py)"
else
    fail "creatprf: packed pictures (the module's own through tools/packpics.py)"; echo "$out" | sed 's/^/        /'
fi
fi

want "the module loader" modules || exit $failed
if [ -z "$MODS" ] || [ -z "$TC" ]; then
    echo "  skip  module loader and firmware symbol checks: no MN10300 toolchain (docs/build.md)"
    exit $failed
fi

# The module loader with a real HELLO.OMM (tests/host/test_mod.c): relocation, API, refusals, unloading
for what in load fail power names; do
    mkdir "$tmp/mod_$what"
    out=$("$BIN/test_mod" "$tmp/mod_$what" "$MODS/HELLO.OMM" "$what" 2>&1)
    if [ "$out" = ok ]; then pass "loader: $what"; else fail "loader: $what"; echo "$out" | sed 's/^/        /'; fi
done

# OMKIT.INI's switches saved by core, the service core.modules over that, and the menu page over it (MODPAGE)
if want "core: the module switches" core ini modules ext; then
modpage=src/platform/om5m2/fw1100/ext/modpage
for t in test_ini test_modsw "test_modpage $modpage/res/claims.txt"; do
    name=${t%% *}
    # shellcheck disable=SC2086  # the program and its argument
    if out=$("$BIN"/$t 2>&1); then pass "core: the module switches ($name)"; else fail "core: the module switches ($name)"; echo "$out" | head -20 | sed 's/^/        /'; fi
done
fi

# The last run's profile from core's start (tests/host/test_mod.c prof1..prof5): five power-ons, one folder
mkdir "$tmp/mod_prof"
for what in prof1 prof2 prof3 prof4 prof5; do
    out=$("$BIN/test_mod" "$tmp/mod_prof" "$MODS/HELLO.OMM" "$what" 2>&1)
    if [ "$out" = ok ]; then pass "loader: profile from the start, $what"; else fail "loader: profile from the start, $what"; echo "$out" | sed 's/^/        /'; fi
done

# The safe key, the start record and the last run's profile (tests/host/test_mod.c psafe1..psafe8): power-ons in one folder
mkdir "$tmp/mod_psafe"
for what in psafe1 psafe2 psafe3 psafe4 psafe5 psafe6 psafe7 psafe8; do
    out=$("$BIN/test_mod" "$tmp/mod_psafe" "$MODS/HELLO.OMM" "$what" 2>&1)
    if [ "$out" = ok ]; then pass "loader: safe key and the profile, $what"; else fail "loader: safe key and the profile, $what"; echo "$out" | sed 's/^/        /'; fi
done

# The start record, safe mode (tests/host/test_mod.c rec1..rec9): nine power-ons, one folder; an extension's, each its own
mkdir "$tmp/mod_rec"
for what in rec1 rec2 rec3 rec4 rec5 rec6 rec7 rec8 rec9 rec9h; do
    out=$("$BIN/test_mod" "$tmp/mod_rec" "$MODS/HELLO.OMM" "$what" 2>&1)
    if [ "$out" = ok ]; then pass "loader: start record, $what"; else fail "loader: start record, $what"; echo "$out" | sed 's/^/        /'; fi
done
for what in recx1 recx2; do
    mkdir "$tmp/mod_$what"
    out=$("$BIN/test_mod" "$tmp/mod_$what" "$MODS/HELLO.OMM" "$what" "$MODS/HELLOX.OMX" 2>&1)
    if [ "$out" = ok ]; then pass "loader: start record, $what"; else fail "loader: start record, $what"; echo "$out" | sed 's/^/        /'; fi
done

# Platform extensions (tests/host/test_mod.c ext): HELLOX.OMX loaded before the modules, its firmware calls relocated,
# claims and services, refusals; then the same with ext_init failing, with [modules] enabled = off (then one set
# to always), and with a power-off while the first extension starts (the rest at the next run)
for what in ext extfail extoff extalways extpower; do
    mkdir "$tmp/mod_$what"
    f=; o=; p=; a=; name="loader: extension"
    if [ "$what" = extfail ]; then f=1; name="loader: extension failing"; fi
    if [ "$what" = extoff ]; then o=1; name="loader: extensions off with [modules] enabled = off"; fi
    if [ "$what" = extalways ]; then a=1; name="loader: an extension set to always, with [modules] enabled = off"; fi
    if [ "$what" = extpower ]; then p=1; name="loader: extensions, a power-off between two files"; fi
    out=$(EXT_FAIL=$f EXT_OFF=$o EXT_ALWAYS=$a EXT_POWER=$p "$BIN/test_mod" "$tmp/mod_$what" "$MODS/HELLO.OMM" ext "$MODS/HELLOX.OMX" 2>&1)
    if [ "$out" = ok ]; then pass "$name"; else fail "$name"; echo "$out" | sed 's/^/        /'; fi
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
