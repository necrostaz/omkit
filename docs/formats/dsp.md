# The .DSP image engine program and the lens tables

`core` runs programs of its own on the camera's image engine (the DSP service, `[core] dsp_service`). A program comes
from the card as a `.DSP` file, an image of format 1 (`OMKD`): one program and one parameter block - the programs of
the effects in RAW (section 3) and the debug build's probes and bench (`tools/omkdebug.py dsp image`). `core` 1.46 and
earlier also read program containers (`OMKC`) for the CPU optics layer's lens; `core` 1.47 refuses them.

The lens types' tables (`.LNS`, section 4) are read with them. OMKit ships the raw phase's programs and the lens tables
as ready files with a manifest each (section 5).

The plain C readers: `src/core/dsp.c` (`dsp_image_parse`) and `src/core/lens.c` (`lens_table_parse`).

## 1. Rules

- Integers are little-endian. CRC-32 is the common one (zlib `crc32`) of the whole file with its own field taken as 0.
- The engine reads a program in rows of 64 bytes: a word of 40 bytes and 24 zeros. A program is at most 8192 words.
- The engine's local memory gets the parameter block at its place (`param_local`); what the service's setter writes
  ends at 0x1700.
- Addresses given to the engine are bus addresses: the arena's uncached view (`0xa...`), the picture's and the work
  buffer's as the firmware's buffers give them.

## 2. Image of format 1 (`OMKD`)

| Offset | Type | Field |
|---|---|---|
| 0x00 | u32 | magic `0x444b4d4f` (`OMKD`) |
| 0x04 | u16, u16 | format 1, head 64 |
| 0x08 | u32 | words |
| 0x0c | u16, u16 | row 64, word 40 |
| 0x10 | u16, u16 | parameter bytes, their place in the local memory |
| 0x14 | u16, u16 | constant bytes, their place |
| 0x18 | u16, u16 | result bytes, their place |
| 0x1c | u32 | the tools' upper estimate of the run, us (`0xffffffff` - none) |
| 0x20 | u32 | flags: bit 0 - the program passed the tools' checks, bit 1 - it has probe signatures |
| 0x24 | u32 | CRC-32 |
| 0x28 | char[16] | name |
| 0x38 | u16, u16 | the checks' version, the engine's deadline in ms |
| 0x3c | u32 | 0 |

Then the rows of the words, then the constants padded with zeros to 64 bytes. Read at a 64-byte boundary, the rows go
to the engine as they are (the file's address + 64).

## 3. The raw phase's programs

The effects that `core` applies to a still's RAW data before the camera develops it (the raw phase: the light's bloom
and halation, the lens types on the mosaic) run as a chain of image engine jobs, each job one program in an image of
format 1 (section 2). They are on the card in `OMKIT/DSP`, each under a fixed name that `core` knows
(`src/core/fxphase.c`, the `*_FILE` names):

| File | Stage |
|---|---|
| `FXC.DSP` | the copy: rows of a step from a source to a destination |
| `FXK.DSP` | the sums of the 4 x 4 cells per colour |
| `FXM.DSP` | the mix: the RAW plus the enlarged layer, clipped |
| `FXD.DSP` | the layers' source and its grid |
| `FXG.DSP` | the gaussian on a grid |
| `FXU.DSP` | the grid enlarged x4 and added |
| `FXP.DSP` | Halation II's work per cell: the weight and the layer |
| `FXW.DSP` | the lens's layer: the light kept, the halo's sources |
| `FXH.DSP` | the lens's kernel: the planes with the lateral colour |
| `FXL.DSP` | the lens's softness, the light kept, the copy's rows |
| `FXGM.DSP` | the lens's level: the gaussian on a plane of the layer |
| `FXA.DSP` | the lens's level: the layer plus the halo taken down from its scale |
| `FXO.DSP` | the lens's ring: the taps around a circle, in place on a plane of the layer |
| `FXB.DSP` | a lens record without a kernel: the area's rows black, the RAW outside |

What `core` checks when it loads one (`dsp_prog_load`, `dsp_image_parse`): every check of section 2 (the head, the
sizes, the CRC, zero row tails, the local memory areas), and that its parameter block has exactly the size `core` fills
and its result at least the size `core` reads, so that a program of another OMKit version is refused. A program that
is missing or refused is not used: its stage does not run (the effect, or the part of it, is left out of the still),
and the log says so (`fx: <file> not loaded (<code>): its stage does not run`). `FXB.DSP` may be missing without a
warning: a lens record without a kernel then goes through `FXH` and `FXL`.

The programs have no constants block (`const_bytes` 0); the parameters go at 0x1600 (`FXL`, `FXW`: 0x1000), the result at
0x1f00. The words are the engine's own instruction encoding; words 0..9 of each are the frame every program of the
engine has (a jump to word 10, the return link, the stop at word 5), the program's body starts at word 10. The tools
that write the programs are not part of OMKit yet: the files are shipped as they are (section 5).

## 4. Lens tables (`.LNS`)

A lens type's table: `OMKIT/LENS/<TYPE>.LNS`, one per type that `core` knows (`src/core/lens.c`, the `types` table:
`MONOCLE`, `KOLOSOV`, `SOFT`, `PINHOLE`, `ZONEPL`, `SIEVE`). `core` reads them once, at start; a type is listed (and
can be chosen for a look) only when its table is there and passes the checks. The reader: `src/core/lens.c`
(`lens_table_parse`), the layout in `src/core/include/omk_lens.h`.

| Offset | Type | Field |
|---|---|---|
| 0x00 | char[4] | `OLNS` |
| 0x04 | u16 | version 1 |
| 0x06 | u16 | records, 1..32 |
| 0x08 | char[16] | the type's name, ASCII, padded with zeros |
| 0x18 | u16 | N0 x 10 (the type's reference f-number) |
| 0x1a | u16 | flags |
| 0x1c | u32 | CRC-32 of the records (bytes 32 to the end) |

Then the records, back to back to the end of the file (at most 16 KiB in all). A record is one f-number at one layer
width, its length a multiple of 16:

| Offset | Type | Field |
|---|---|---|
| 0 | u16 | the record's bytes |
| 2 | u16 | N x 10 (the variant's f-number) |
| 4 | u16 | the layer's width |
| 6 | u8 | mode: 0 layer, 1 attenuate, 2 replace, 3 raw (the lens on the mosaic) |
| 7 | u8 | levels L (at most 3 for raw, 16 otherwise) |
| 8 | u8 | bases J (0 for replace and raw, else 1..8) |
| 9 | u8 | flags |
| 10 | u16 | 0 |
| 12 | i32 [3] | the lateral colour per channel, Q24 |

After the head, in a record of the layer modes: the halo's weights i16 [3][J][L + 1] and their sums i16 [3][J] (Q15),
the loss u16 [17] and the blurred copy's share u16 [3][17] (Q16), the taps u16 [3][5] (Q16), for replace a kernel
i16 [3][9][9] (Q15). In a record of mode raw (layer width 1312): u16 sigma[4], u8 grid[4] (0, 1, 2 - cells of 16, 64,
256 pixels; 255 none), u8 0[4], the levels' weights u16 [3][L][17], the loss u16 [17], the share u16 [3][17] and the
taps u16 [3][5] (Q16). A variant's record is found by its f-number, not by its place in the table. `core` 1.47 uses the records of mode raw; a record of another
mode (the CPU optics layer's lens of `core` 1.46 and earlier) is skipped.

`core` refuses a table that is shorter than its records say or has bytes past them, has a magic or version other than
these, no records or more than 32, a wrong CRC, or a record whose length or fields do not hold its parts.

## 5. The bundled sets

OMKit ships the raw phase's programs and the lens tables as ready files, each set with a `manifest.json` (file, name in
the head, size, SHA-256; words for a program, records for a table):

| Set | In the source tree | On the card |
|---|---|---|
| programs | `resources/dsp/*.DSP` | `OMKIT/DSP` |
| lens tables | `resources/lens/*.LNS` | `OMKIT/LENS` |

`tools/dspset.py check` verifies both folders against their manifests: sizes and SHA-256, the checks `core` makes
(sections 2 and 4), a program's name in its head equal to its file's, and no file of the set's type that the manifest
does not list. `tools/dspset.py copy dsp|lens DEST` checks, then copies a set to `DEST`; other files there are kept.
`make card` copies both sets to the card, `make test` checks them, and the release builder checks the card's `DSP` and
`LENS` against the manifests ([release.md](../release.md)). After the files change, `tools/dspset.py manifest dsp|lens`
writes the manifest anew from them.
