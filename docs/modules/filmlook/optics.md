# Bloom, Halation and lenses

Optical effects for the stills of the film look, set per preset in the look's column of the picture mode screen:

- **Bloom** - the soft glow of a diffusion filter in front of the lens: bright parts of the picture glow into the
  darker ones around them, with a long and faint tail, in the colour of their light.
- **Halation** - the halo of a colour film without an anti-halation layer (for example motion picture film used in a
  still camera): light that went through the film is reflected back from its base and exposes the red layer again
  around the brightest points. Lamps, flames and street lights get a red to orange ring; the lamp's own core stays
  warm white.
- **Lens** - the look of an old or a special lens: two monocles (a meniscus lens, and a concave meniscus of Kolosov's
  design), a soft-focus portrait lens, a pinhole, a zone plate or a soft-focus lens with a sieve stop, each in four
  variants.

OMKit's `core` makes them on the camera's image engine from the still's RAW, before the camera develops it; FILMLOOK
gives the user the rows and the item to set them.

| Page | Contents |
|---|---|
| [README.md](README.md) | the film look: presets, editors, settings, store, log |
| this page | Bloom, Halation and the lens: turning them on, the camera's screen, what the pictures get, the limitations, the log and the EXIF flag |
| [../../config.md section 6](../../config.md#6-optics) | the `[optics]` section of `OMKIT.INI` and the files the effects need on the card |

## 1. Turning them on

They need:

- `core` 1.47 or later (core API 21) and FILMLOOK 1.14 or later;
- in `OMKIT.INI`, `[optics] effects = on`; the lens also needs `[optics] lens = on`. Both are the defaults
  ([../../config.md section 6](../../config.md#6-optics));
- the programs of the image engine in `OMKIT\DSP` and the lens tables in `OMKIT\LENS`. A release and the card bundle
  carry them all;
- in `[FILMLOOK]`, `optics = on` for the Bloom and Halation rows and `lens = on` for the lens item, with `enable_edits =
  on`. All three are the defaults ([README.md section 5](README.md#5-settings)).

They do not need the grain: they work with `grain = off`, with no tiles in `OMKIT\GRAIN` and without the grain
item. With `enable_edits = off` there are no rows and no item - Bloom and Halation are edits of a preset -, but
`lens_default` still gives the stills its lens.

Without one of them the rows or the item are not shown, and no still gets those effects. **Every preset starts with
Bloom and Halation at 0 and the lens Off** (unless `lens_default` is set). The pictures do not change until a preset's
row or lens is turned up.

## 2. On the camera

![The Bloom row (left) and the Halation row (right) of the look's column](img/optics_rows.png)

*The Bloom row and the Halation row of the look's column, both at 0 (as drawn by the emulator: live view is black
there).*

The look's column has, after the tone curve:

- the **lens item** (sign L);
- the rows **B - Bloom** and **H - Halation**;
- the grain item (G).

With all of them shown the column takes two pages. The first page ends with Bloom; Halation and the grain item are on
the second ([README.md section 2.3](README.md#23-the-editors)).

- **Bloom and Halation: strength 0..5** on a slider, like the camera's own sliders (sharpness, contrast). The dials or
  the arrow keys move it, and the number next to the sign shows it: `±0` at 0, `+1`..`+5`. **0 is off**; 1 is subtle,
  5 is strong.
- **The lens: a type and a variant.**
  - The front dial chooses the type; the rear dial chooses the variant Off, 1, 2, 3, 4.
  - The item shows the type's name and the variant framed in yellow.
  - A type keeps its variant when the front dial goes on to another type.
- **Long OK** sets a row back to 0, or the lens back to Off. On a row already at 0, a long OK closes the screen, as on
  the camera's own items.
- **Per preset.** Each preset keeps its own Bloom, Halation and lens, like its tone curve and grain. For example, a warm
  tungsten preset may have Halation 3 and a monocle, a black-and-white one Bloom 2, another none.
  - They are stored with the preset's edits and come back at the next power-on
    ([README.md section 6](README.md#6-what-is-kept-and-when-edits-are-dropped)).
  - When the dials step to another preset, the column shows its values at once.
- **Black-and-white presets** get every effect without colour: Bloom is a grey glow, Halation a bright halo with no red,
  and the lens has no colour fringes ([README.md section 2.5](README.md#25-black-and-white-or-colour) says which presets
  are black and white).
- **EXIF.** With `exif = on` in `[FILMLOOK]`, the JPEG's UserComment carries:
  - ` o=B,H` - the strengths, when either is not 0;
  - ` L=TYPE,VARIANT` - the lens, when it is not Off;
  - at its end, the result of the effects (section 5.1).

  See [README.md section 7](README.md#7-exif-text-exif--on).

### 2.1. What each effect does

| | Bloom | Halation |
|---|---|---|
| Glows from | bright parts of the picture: lamps and windows, but also white paper, a shirt, clouds; more from the brighter ones | the brightest points: lamps, flames, street lights, sun glints. A small lamp of a few pixels gets a visible ring; a large bright area, such as a window, adds no more than its own light |
| Shape | a near glow and a long, faint tail around it; a higher strength makes it both brighter and wider | a ring around the source with a warm core inside it; the ring keeps one size, the strength sets its amount |
| Colour | the colour of the light that glows (warm around a tungsten lamp); grey on black-and-white presets | red to orange: red lamps and neon give the strongest halo; neutral on black-and-white presets |

**Both are computed in the RAW's light.** The RAW still holds the difference between a lamp and a white wall that a
JPEG clips to the same white. A lamp therefore gets the effect, and a sunlit white surface much less of it. This holds
whatever the preset's tone curve.

**The lens types** (the types offered are the tables in `OMKIT\LENS`; a release has all six):

| Type | The lens |
|---|---|
| `MONOCLE` | a monocle: a single-element meniscus lens |
| `KOLOSOV` | a monocle too: a single-element concave meniscus lens of Kolosov's design |
| `SOFT` | a soft-focus portrait lens |
| `PINHOLE` | a pinhole; the variants are hole sizes |
| `ZONEPL` | a zone plate |
| `SIEVE` | a soft-focus lens with a sieve stop: a central opening and a ring of holes around it |

Each type is the light of that lens: how much of it stays sharp, how far the rest spreads, and its colour fringes.
Each type has four variants, for example a lens's aperture or a pinhole's size. The log names the chosen one: `fx:
lens TYPE VARIANT on the stills`. The lens comes first, and Bloom and Halation then take the light the lens gives.

## 3. What the pictures get

| | Bloom, Halation, lens |
|---|---|
| live view, the shooting screen | **never** (section 4) |
| stills of the look (JPEG) | yes, when the preset's strength is not 0 or its lens is not Off |
| RAW (ORF) | never: the RAW file stays the camera's RAW |
| RAW+JPEG | the JPEG only; the preview inside the ORF is the camera's own, without them |
| only RAW | nothing |
| playback on the camera | as the JPEG: with them |
| burst | every frame (section 4) |
| multi-frame shots (High Res Shot, Live ND, Pro Capture and the like), video | never |
| other picture modes, CREATPRF profiles | never: only the film look's stills |
| `[grain] mask = off` | never on a still with grain; a preset without grain gets them ([../../config.md section 5](../../config.md#5-grain)) |

## 4. Limitations

- **Only on the still, not in live view.** The effects are made from the RAW after the shot, so live view and the
  shooting screen do not show them. Check them in playback.
- **A still with them is written later.** The image engine needs about 0.3 to 0.6 s more per still for the effects. Bursts are taken as usual and only written more slowly. The log gives each still's time.
- **A still may go without them.** For each such still `core` leases a block of the camera's image memory (tens of MB)
  and gives it back when the still is developed. When the camera has no room for it, the still is written without the
  effects, with a warning in the log and the reason in the EXIF flag (section 5.1). The camera runs out of room in a
  long burst of RAW+JPEG that fills its buffer. The same happens when the camera cancels the still's processing, for
  example when it is switched off while writing.
- **Going back to an older FILMLOOK loses the edits.** A FILMLOOK with these rows and the lens item stores a preset's
  edits in a newer format. An earlier FILMLOOK does not know that format:
  - at its start it drops such edits, all of them, the tone curve and the grain too, with the line `NAME: edits of an
    older FILMLOOK dropped`;
  - it removes them from the store, so they do not come back with the newer version either.

  Edits of presets not changed since the update are kept.

## 5. Log lines

| Line | Meaning |
|---|---|
| `fx: effects in RAW: Bloom, Halation, lens on (N variants); the look's strengths` | at power-on: the effects are ready; `not loaded` after a part whose programs are missing, `lens none` with `[optics] lens = off`, `lens refused (programs)` when a program of the lens is missing (the next line) |
| `fx: the lens's programs (OMKIT\DSP: FXW, FXH, FXL) not all on the card or not loaded: ...` | at power-on: the stills that ask for a lens go without it, with ` RAWFX=32`; Bloom and Halation as usual |
| `fx: effects in RAW off: REASON` | at power-on or right after the modules: no effects this time (their programs not on the card, the image engine service not started, `the look's job hooks not installed`) |
| `grain: no grain; the look's job hooks in for the effects in RAW` | after the modules, when the look has no grain: the effects get the hooks they work through all the same |
| `lens: TYPE: N of 4 variants ...` | at power-on: a lens table read |
| `fx: lens TYPE VARIANT on the stills (the phase raw)`, `fx: lens none` | the lens the next stills take (the chosen preset's) |
| `FILMLOOK: optics rows: on` | the module shows the Bloom and Halation rows; `off (optics or enable_edits)` or `core before API 20` - it does not, and why |
| `look: optics rows off (the effects in RAW off: [optics] effects)` | `effects = off`: the rows are not shown |
| `look: optics rows not shown, code N` | the rows could not be put in the column on this firmware; the stills still get the chosen preset's stored strengths |
| `fx: still: Bloom B, Halation H, lens L; T ms` | a still made with its effects, and the time they took |
| `fx: a still without effects: REASON`, `fx: STAGE left out: REASON`, `fx: lens: REASON`, `fx: a stage failed (STAGES): REASON` | a still that went without its effects, or without a part of them; `the engine's service held too long (a sleep or the power-off)` - a still taken right before the camera went to sleep or off |
| `fx: the cells' right edge not filled (no window): ...` | a still got its effects, but Bloom and Halation are a little weaker at the frame's right edge |
| `fx: at the job's end a request of the engine still pending: ...`, `fx: N kept leases given back: the engine answered` | the engine had not answered when the still ended: its block of image memory is kept until it answers, then given back at the next still |
| `fx: lens not on the card (its table in OMKIT\LENS): ...`, `FILMLOOK: preset N: lens TYPE not on the card ...` | the chosen preset's lens type has no table on the card: its stills go without the lens, Bloom and Halation as usual |
| `config: N keys of the optics layer are no longer read ...` | `OMKIT.INI` still has keys of OMKit 0.2.0's `[optics]` ([../../config.md section 6](../../config.md#6-optics)) |

### 5.1. The result in EXIF

With `exif = on` in `[FILMLOOK]`, a still that asked for Bloom, Halation or a lens ends its UserComment with the
result, in its last 9 characters:

| Text | Meaning |
|---|---|
| ` RAWFX=ok` | the still got every effect it asked for |
| ` RAWFX=30` | a stage of the effects failed |
| ` RAWFX=31` | a stage was left out: its program not loaded, or no room for it |
| ` RAWFX=32` | the lens was refused: its table or a program of the lens is not on the card, or the camera could not make it; the log says why |
| ` RAWFX=NN`, another number | the still went without the effects, or a fault came after they were made; the log line of that still says why in words |

A text that reaches into those 9 characters is cut before them and ends in `~`. Of a RAW+JPEG press the ORF carries the
same text: it describes the JPEG. A still that asked for nothing gets no flag.

## 6. Settings

`[optics]` in `OMKIT.INI` has two switches, `effects` and `lens`
([../../config.md section 6](../../config.md#6-optics)). The tuning of the effects is fixed in `core`. The per-preset
choice is the strength of the rows and the lens item.

**From OMKit 0.2.0.** Its `[optics]` keys (`layer`, `bloom_*`, `halation_*`, `jobs`, `white` and the others) are no
longer read; one log line names how many there are. Delete them, or leave them: they change nothing.

## 7. For module developers

- **The rows belong to the film look service.** The look's owner:
  - shows them with the editor group `OMK_EDIT_OPTICS` in `look_edits`;
  - gives each entry's strengths with `look_optics` (all entries at its start, the chosen one last);
  - gets a change made on the camera as the event `OMK_LOOK_EDIT` of that group.

  The pictures of the signs are `OMK_LOOK_PIC_BLOOM` and `OMK_LOOK_PIC_HALATION`
  ([../../sdk.md](../../sdk.md#412-film-look-one-owner)).
- **The lens** (API 21): `lens_list` gives the types' names and `look_lens` the entry's type and variant. The item is the
  editor group `OMK_EDIT_LENS`. An entry whose lens type is not in `lens_list` (its table gone from the card) is given
  as `OMK_LENS_ABSENT` with its variant: the item shows Off, and its stills are flagged as the lens refused.
- A module does not compute the effects. Any look module that uses the rows and the item gets them.
- **How it works, in short.** Before the camera develops a still of the look, `core` leases image memory and copies
  the RAW there. On the camera's image engine (its DSP), it then:
  1. sums the RAW in cells of 16 x 16 pixels per colour, in the frame's white-balanced linear light;
  2. applies the lens's kernel to the copy and its halo on the cells;
  3. builds Bloom's and Halation's layers on the cells: blurred sources above a threshold, on grids of 16 x 16 pixels
     and coarser;
  4. enlarges the layers and adds them into the copy.

  The camera then develops the copy instead of the RAW, so the effects pass through the preset's colour and tone like
  real light. The RAW in memory and the RAW file are never changed. If anything fails, the still is developed from its
  own RAW without the effects, and the log says why.
- **Source:**
  - `src/core/fxphase.c` - the settings and the start;
  - `src/core/lens.c` - the lens tables;
  - `src/platform/om5m2/fw1100/fxraw.c` - the phase on each still;
  - `src/platform/om5m2/fw1100/pictprof.c` - the rows and the item;
  - `src/modules/filmlook/filmlook.c` - the values per preset;
  - [../../formats/dsp.md](../../formats/dsp.md) - the formats of the programs and tables.
