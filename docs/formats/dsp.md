# The .DSP image engine program and the lens's program container

`core` runs programs of its own on the camera's image engine (the DSP service, `[core] dsp_service`). A program comes
from the card as a `.DSP` file in one of two forms, told apart by the first four bytes:

- `OMKD` - **an image of format 1**: one program and one parameter block (the debug build's probes and bench,
  `tools/omkdebug.py dsp image`);
- `OMKC` - **a container**: several programs and a list of jobs in their order, each job a program and its parameter
  block's template with fixups, packed on the card (format 2, section 3.1) (the lens, `OMKIT\DSP\LENSC.DSP`,
  `LENSK.DSP`, `LENSG.DSP`, `LENSL.DSP`; see [config.md](../config.md) section 6.1).

The plain C readers: `src/core/dsp.c` (`dsp_image_parse`), `src/core/include/omk_lensc.h` (`lc_check`, `lc_job_at`,
`lc_z_check`), `src/core/include/omk_lz4.h` (the LZ4 block decoder),
`src/platform/om5m2/fw1100/lensjob.h` (a job's block), `lenstab.h` (the tables' block).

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

## 3. Container (`OMKC`)

The parts in their order: the head (64 bytes), the geometry (64 bytes at 0x40), the directory at 0x80 (the programs, 16
bytes each, then the jobs, 48 bytes each), the fixups (4 bytes each), the templates, the tables' recipe (12 bytes a
section, at a 64-byte boundary), the static sections' data (at a 64-byte boundary), the programs (each a whole image of
format 1 at a 64-byte boundary). A program used by several jobs is in the file once.

**Head**

| Offset | Type | Field |
|---|---|---|
| 0x00 | u32 | magic `0x434b4d4f` (`OMKC`) |
| 0x04 | u16, u16 | format 1, head 64 |
| 0x08 | u16, u16 | programs, jobs |
| 0x0c | u32 | the directory's offset (0x80) |
| 0x10 | u32 | the fixups' offset |
| 0x14 | u32 | the templates' offset |
| 0x18 | u32 | the recipe's offset |
| 0x1c | u32 | the file's bytes |
| 0x20 | u32 | flags: bit 0 - every program passed the tools' checks (`core` takes no container without it), bit 1 - probes |
| 0x24 | u32 | CRC-32 |
| 0x28 | char[16] | name |
| 0x38 | u16 | the checks' version |
| 0x3a | u16 | the parameter blocks' version, 2 |
| 0x3c | u16, u16 | the recipe's sections, the tables' block's vectors (64 bytes each) |

**Geometry** - what the programs were built for; the still's planes are checked against it before the first request
(0 - not checked): u16 picture width, height, layer width, height, cell, levels; u32 the picture's row bytes, the
layer's row bytes, the work area's bytes (of the job's buffer `0x10A0`); 40 zero bytes.

**Program** (16 bytes): u32 the image's offset (a multiple of 64), u32 its bytes, u32 its words, u32 0.

**Job** (48 bytes): char[16] name; u16 program; u16 flags (the program's); u32 the tools' estimate, us (`0xffffffff` -
none: the wait is then 1 s); u16 the block's place (0x0800); u16 the block's bytes (with its head of 128); u32 the
template's offset from the templates; u16 the first fixup, u16 fixups; u16 the engine's deadline, ms; 10 zero bytes.

**Fixup** (4 bytes): u16 the block's word (from the block's start, 4 bytes a word; never in the head); u8 kind; u8
argument. The template's word is the value's base, offset or index:

| Kind | The word becomes |
|---|---|
| 1 | the picture's bus address (row 0) + the template's word |
| 2 | the layer's bus address + the template's word |
| 3 | the work area's bus address + the template's word |
| 4 | the tables' block's bus address + the template's word |
| 5 | the u16 of the variant's lens record at the template's byte |
| 6 | a value of the tone: argument 0 - the inverse table's slope shift |
| 7 | the preset word number (the template's word) of the container's recipe (section 4) |
| 8 | the look's grain (the grain's jobs): argument 0 - the bus address of the grain texture's row that falls on the picture's row 0, + the template's word; 1 - the tile's gain (1..2047); 2 - 4 x the tile's mean (0..63) |

The template's word of kinds 1..4 is an offset inside its buffer as the container's geometry gives it: below the
picture's row bytes x its height (kind 1), the layer's row bytes (or 4 x its width) x its height (kind 2), the work
area's bytes (kind 3), 64 x the tables' vectors (kind 4). `core` refuses a container with an offset at or past that, or
with a fixup of kind 2 or 3 when the geometry has no layer or no work area. A builder of containers must also give each
address word the kind of the buffer it belongs to: the engine sees the buffers apart (the work area and the tables'
block in different memories), so a word of the work area marked as the tables' points into other memory, and no check
of the offset can tell. Build the jobs twice with every buffer moved by its own amount and compare the blocks.

Words without a fixup are taken as they are. A job of fixup 8 without a texture (or of another group) gets the
picture's row 0 in place of the texture's, the gain 0 and the mean 0: such a program writes the picture back as it was.

### 3.1. Packed container (format 2)

On the card a container is packed: `core` takes no container of format 1 from the card (it says so in the log and the
lens goes without that file). The container of format 1 above is cut into chunks of `chunk` bytes (the last one: the
rest), and each chunk is an LZ4 block of its own (the block format of the lz4 project, no frame) or is stored as it is.
`core` keeps the packed file in the arena and unpacks it where the engine reads the container: at start, and whenever
the block it shares with Bloom and Halation comes back to the lens ([config.md](../config.md) section 6.1). The packed
lens takes about 0.14 MB for 1.1 MB of containers.

**Head** (64 bytes)

| Offset | Type | Field |
|---|---|---|
| 0x00 | u32 | magic `0x434b4d4f` (`OMKC`) |
| 0x04 | u16, u16 | format 2, head 64 |
| 0x08 | u32 | the container's bytes (format 1) |
| 0x0c | u32 | the container's CRC-32 (the value of its own field) |
| 0x10 | u32 | a chunk's bytes: a multiple of 64, 4096..32768 |
| 0x14 | u32 | chunks |
| 0x18 | u32 | the margin, at most 256 (below) |
| 0x1c | u32 | the file's bytes |
| 0x20 | u32 | flags, 0 |
| 0x24 | u32 | CRC-32 of the file |
| 0x28 | char[16] | the container's name |
| 0x38 | 8 bytes | 0 |

Then each chunk in order: u32 its packed bytes `p` (bit 31 set: the chunk is stored, `p` is then its own bytes), the
`p` bytes, zeros up to a multiple of 4.

**In place.** `core` unpacks a chunk in one buffer of `chunk + margin` bytes (its own is 32768 + 256): the packed bytes,
rounded up to 4, at the buffer's end, the output from its start. LZ4 writes a little ahead of what it has read, so a
packer must check for every chunk that no byte written lands on an input byte not read yet (the decoder reads a
literal before it writes it, and a match's offset and length bytes before its first write), and put the margin that
needs in the head - or store the chunk. A larger buffer only widens the gap. The decoder (`src/core/include/omk_lz4.h`)
checks every read against the input's end and every write against the output's: a damaged chunk ends with an error, and
the container's CRC after unpacking catches any other change.

## 4. The tables' block and the recipe

The tables' block is one block of vectors (64 bytes: 32 values of 16 bits) that `core` makes for the chosen variant;
the programs read it by its address (fixup 4). The containers of one lens share it: each recipe section fills its
vectors (sections of different containers may not overlap, the same section in two containers is made once). Some
sections also make **preset words** - numbers the jobs' blocks need that depend on the variant (fixup 7): a container's
preset words are its sections' in their order.

**Section** (12 bytes): u8 kind; u8 argument (the colour channel 0..2 of kinds 5..7); u16 the first vector; u16
vectors; u16 extra (kind 7: the band's first row); u32 the data's offset (kind 1).

| Kind | Vectors | Made from |
|---|---|---|
| 1 | any | the container's data, copied |
| 2 | 4 | the tone: linear light of the codes 0, 8, .. 256 (Q12), nodes and differences - the look's curve (the gamma and the tone curve of its colour tables in force), the sRGB curve when they give none ([config.md](../config.md) section 6.1) |
| 3 | 2 | the record's loss of light by h², nodes and differences |
| 4 | 11 | the tone's inverse (linear light to code) for a binary search: thresholds, nodes, codes (the rising hull of the curve), slopes (never negative; their shift at most 15) |
| 5 | 12 a ribbon | the lateral colour along the rows of a channel: 6 vectors of source places, 6 of shares (Q16), a ribbon of 192 points; a preset word a ribbon: its window's start |
| 6 | 6 | the kernel's blurred share and the share of the picture it keeps, by h²: nodes, differences, their signs |
| 7 | rows / 16 | the lateral colour along the columns of a band: the shares of its rows; preset words: the first row's source, then the rows' steps (0..2), a byte each |
| 8 | 4 | the grain's weight by the picture's Y: `core`'s mask curve (`[grain] mask`: `film` or `flat`) at Y 0, 8, .. 248 and 255, 0..1023, nodes and differences as kind 2. The tile's gain is not in it: the program multiplies the nodes by it |

A section of kind 5 makes `vectors / 12` preset words, one of kind 7 `1 + 4 x vectors`, the others none. The record's
fields (the lateral colour `k` in Q24, the halo's sums, the loss, the blurred share) are those of the lens table
(`src/core/include/omk_lens.h`); `lenstab.h` gives the formulas, in integers.

## 5. A job's parameter block, version 2

The block is the job's template (its bytes from the template's offset) with these head words (0..31, the programs do not
read them) and the fixups applied:

| Word | What |
|---|---|
| 0 | `0x4c534e00` + the group's byte: `1` the cells, `K` the kernel, `G` the grain, `L` the layer |
| 1 | 2 |
| 2..4 | the picture: bus address, width \| height << 16, row bytes |
| 5..7 | the layer: bus address, width \| height << 16, row bytes |
| 8..9 | the work area: bus address, bytes |
| 10, 11 | the picture's rows << 16; 1 << 16 |
| 12 | flags: bit 0 - the colour tables in force are black and white; bits 8..15 - the look's white; bits 16..21 - the bytes of Y, Cb, Cr in a layer word |
| 13, 14 | the grain: gain \| strength << 16, the bus address of the texture's row on the picture's row 0 (the grain's group only) |
| 15 | the record's bytes |
| 16 | the tables' block's bus address |
| 17 | 0x80 \| the template's words past the head << 16 |
| 18 | the job's number \| the container's jobs << 16 |
| 19 | the grain: the tile's mean (the grain's group only) |
| 20..31 | 0 |

The jobs run one request at a time in the container's order, the containers in the order of the groups: the cells, the
kernel, the grain, the layer.

**The layer's word.** The layer's group writes a word per point of the layer: Y, Cb and Cr each as 128 plus what the lens
adds there (the bytes' order by word 12), the fourth byte 0; `80 80 80 00` adds nothing. The camera's pipeline enlarges
the layer and adds it to the picture; for a still with the lens `core` sets the blend's offset of the layer's Y to -128, as
the camera's own blend has it for the chroma, so the layer can take light away as well as add it.

**The grain's texture.** The grain's jobs read the texture the camera builds for the still's grain (2 bytes a pixel:
the tile's value 0..63 in the first byte, the second byte not read; the tile repeated over the whole texture). Before the
first request `core` takes its description from the camera and checks it against the picture: the format, its row
bytes the picture's, its centre at or right of and below the picture's and the picture inside it, the texture's row
that falls on the picture's row 0 at a multiple of 64 bytes, the gain 1..2047 and the mean 0..63. A texture that fails
leaves the grain's group out: the still gets the lens without grain, with a warning in the log.
