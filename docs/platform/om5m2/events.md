# OM-5 Mark II 1.1: the platform's events and services

What `core` shares of the sites it holds on this firmware ([extensions.md](../../extensions.md)). The driver declares
the events and `core` offers the services before any extension loads (`drv_offers`, drv.c); extensions and modules
find them by name. Types: `src/ext/include/omk_om5m2.h`.

## Events

Raised in `core`'s own hooks of the UI settings object's methods, on CPU 0 only (the GUI task), NOTIFY_AFTER only: the
firmware's work is done when they come, there is nothing to replace. Register with `on_named`. They come only while
`core`'s hooks of the UI's settings methods are in: from the profile in force at the start (below), a module that owns
the profiles or the film look, or Live ND beyond the camera's own. With none of these on, the names can be registered
and never fire.

| Name | Where | Data |
|---|---|---|
| `om5m2.ui_write` | the write of 111 (picture mode), after `core`'s fix of the value | `om5m2_ui_write`: setting, value asked, value stored, the profile in force before and after (`OMK_PROF_*`, 0 none) |
| `om5m2.ui_after_write` | after any write through the UI settings object, once the picture mode is rebuilt; a write made by its handler (through the setter) does not raise it again | none |
| `om5m2.ui_read` | the read of 111, before `core`'s fix | `om5m2_ui_read`: setting 111, the value the firmware gave |

## Services

`om5m2.still` (version 1, `om5m2_still`): values `core`'s take filter puts into a profile's still parameters after its
own fields, on whatever CPU reads them - `core`'s code, never the owner's. `set(m, prof, param, value)` from CPU 0
(value 0: none; one owner per parameter, free again once all its values are 0 or when its owner fails to start);
`get(prof, param)`. Parameters: `OM5M2_STILL_SHARP` (the sharpness, s16). The table is 128 bytes (32 profiles, an s32
each), read and written past the cache.

`om5m2.settings` (version 1, `om5m2_settings`): the camera's settings written as its own editors write them (the
setting's followers run, the picture mode is rebuilt as after a menu change) and read through its getter. Only the
settings in `setlist.h` - the Colour and Monochrome Profiles' picture settings, the stock picture modes' own settings
and white balance - with the values their stock descriptors allow, at most 32 in one call, checked all before any is
written. The camera saves its settings to flash itself, so nothing outside the list can reach it. From CPU 0, in a task.
An event handler in the GUI task is where it has been used on a camera; the setter locks its own state, but the
setting's followers run in the caller's task, and from the core task that is not tried. `write`: 0; -1 an id or value
outside the list (nothing written); -3 not CPU 0. `read`: 0; -1 an id outside the list.

## The profile in force from the start

The profiles are the driver's, in memory only: the camera itself keeps Natural. `core` keeps the profile in force in its
store (`CORE`, key 7) with its owner's name and sets it at its start, before any extension or module loads, so a quick
first shot has it. On a camera the hooks are in 1.4 to 2.1 s after power-on: a shot taken before that still has the
camera's own picture mode. It is not set when the owner is off in `OMKIT.INI` (or `[modules] enabled = off`), nor when a
power-off is already under way, nor in safe mode or when two starts stopped in it (it is a step of the start record:
[extensions.md](../../extensions.md), section 6). The owner takes over when it enables the service. With no owner by the
end of the loading, the camera's own picture mode comes back and the profile is forgotten (logged); the hooks stay in
and `core` keeps them. An owner whose init fails has the profile forgotten too. Until the owner has set the profile's
sign (`OMK_PIC_SHOOT`), or the loading is over, the GUI's reads of 111 answer the camera's own Natural, while the
shooting, live view and the rebuild have the profile: the GUI reads 111 once at about 2.5 s and draws the sign from it,
and the place stayed blank with an owner that loaded after that. Then the picture mode is rebuilt once more and the sign
is drawn. A profile set before the GUI's first read of 111 is rebuilt at the GUI's first read of any setting, and the
live view block is published right after the rebuild.
