# LIVEND: Live ND32 and Live ND64

LIVEND (version 1.0, needs core API 22) adds two steps to the camera's **Live ND** (Shooting Menu 2,
Computational Modes, Live ND Shooting): **ND32 (5 EV)** and **ND64 (6 EV)**, above the camera's own ND2 to ND16. The
camera's firmware already has their names and settings; LIVEND makes them selectable and gives the exposure their
steps.

> **Status: experimental.** ND32 and ND64 were used on a camera with test builds before this release: the menus, the CP button
> and the exposure work, and OMKit's merge kept every frame: ND32 at 4 s, 15 s and 60 s (32 of 32), ND64 at 60 s
> (64 of 64), in S and M, JPEG and RAW, with a change of white balance between shots. The ND32 and ND64 signs of the CP
> button's strip and of the shooting screen came after the first test and were checked in the emulator only.

## 1. Getting started

With an OMKit release (or the card bundle, `make -C OMKit card`) there is nothing to do: the card's `OMKIT` folder has
`MODULES\LIVEND.OMM`, and its `OMKIT.INI` already has `LIVEND = on`. To turn it off, set `LIVEND = off`.

On a card put together by hand:

1. Build it (`make -C OMKit/src/modules MOD=livend VERSION=1.0`) and copy `LIVEND.OMM` to `OMKIT\MODULES\` on the card.
2. In `OMKIT.INI` ([../../config.md](../../config.md)) add it to `[modules]`:

   ```ini
   [modules]
   enabled = on
   LIVEND = on
   ```

3. Switch the camera off and on.

## 2. On the camera

| Where | What changes |
|---|---|
| Shooting Menu 2, Computational Modes, Live ND Shooting, **ND Number** | the popup lists ND2 to **ND64 (6EV)**, in place of ND2 to ND16 |
| Custom Menu, **CP Button Settings** | two more rows, **Live ND Shooting: ND32 (5EV)** and **ND64 (6EV)**, to put these steps in the CP button's cycle |
| the CP button's strip (hold the CP button and turn a dial) | the cells **ND32** and **ND64** after ND16 |
| the shooting screen with Live ND On | the sign **ND32** or **ND64** in front of **-LV** |
| shooting with Live ND On | the exposure takes 5 or 6 EV for ND32 or ND64; OMKit merges all 32 or 64 frames into the picture |
| the shutter speed at ND32 or ND64 | **60 s at the longest**, as ND2 to ND16 (frames of 2 s at ND32, 1 s at ND64, as the OM-3 has); **1 s at ND32 and 2 s at ND64 at the shortest** (frames of 1/32 s: shorter ones come in faster than OMKit can merge them, and the camera stops; the camera itself allows 1/2 s and 1 s) |

**How ND32 and ND64 keep every frame.** Live ND takes many short frames and merges them into one picture. The camera
holds every frame in memory until the end of the shot, and its memory holds 16: on its own it would lose every frame
past the 16th, and an ND32 or ND64 picture would show only the first half or quarter of the exposure. So at ND32 and
ND64 OMKit merges the frames itself while they come in, 4 at a time, and gives their memory back to the camera; at the
end it hands the camera one picture of all the frames, which the camera finishes as usual (noise reduction, the RAW,
the JPEG). OMKit makes the merge with the same settings as the camera would (white balance, highlight levels).

**ND2 to ND16 are the camera's own.** At ND16 and below OMKit takes no part in the shot: the camera merges its frames
as it always has.

**When OMKit cannot merge.** Should OMKit's merge fail during a shot, it gives the camera's memory back and the camera
finishes the shot; that picture comes out wrong (it holds the first frame alone), the camera keeps working. Should one
of OMKit's merges never end, OMKit leaves every later shot to the camera until you turn it off and on: then ND32 and
ND64 stop at 4 s and 8 s again (see `merge = off` below). The merge that never ended keeps the memory it works on (up
to 5 of the camera's 19 frame buffers) until then; everything else goes back to the camera. ND2 to ND8 are not
affected, but ND16 may lose its last frames, as ND32 and ND64 do with `merge = off` (this was worked out from the code,
not seen on a camera). The log (`CORE.LOG`) has a line for every ND32 and ND64 shot.

The names in the menus are the camera's own, in every language. The camera has no picture for the signs ND32 and ND64:
LIVEND puts them together when the camera starts, from the camera's own pictures of ND2 to ND16, in the same font.

## 3. Settings

Section `[LIVEND]` in `OMKIT.INI`:

| Key | Default | Effect |
|---|---|---|
| `max` | `64` | the highest step: `64` adds ND32 and ND64, `32` adds ND32 only |
| `merge` | `on` | `on`: OMKit merges every frame of ND32 and ND64, and their shutter speed goes to 60 s. `off`: the camera merges them itself, which keeps only the first 16 frames, and ND32 and ND64 stop at 4 s and 8 s (with longer frames the camera fails to write the shot). |
| `log` | `off` | **Debug build only** (a release build ignores it and says so in `CORE.LOG`). `on` writes every step of each Live ND shot (its frames, OMKit's merges, with their times) to `CORE.LOG`, for a bug report. |

## 4. Before you remove the card

The camera keeps the ND Number you chose. When the camera starts without OMKit while ND32 or ND64 is chosen:

- the ND Number popup shows an empty row;
- Live ND shoots without ND.

**Choose ND16 or less before you start the camera without the OMKit card.** The same applies to the CP button: take
ND32 and ND64 out of its cycle in CP Button Settings.

## 5. What is not known yet

These points need a test on a camera:

- the image at ND32 and ND64 over many shots: the OM-5 Mark II has 3 frame buffers for Live ND where the OM-1 and the
  OM-3 have 6;
- the live view simulation (Live ND Shooting, LV Simulation) at ND32 and ND64;
- the EXIF data of the shots;
- the signs ND32 and ND64 of the CP button's strip and of the shooting screen, on the camera.

How it works in the firmware: `src/platform/om5m2/fw1100/nddrv.c`. The API: [../../sdk.md](../../sdk.md) section 4.13b.
