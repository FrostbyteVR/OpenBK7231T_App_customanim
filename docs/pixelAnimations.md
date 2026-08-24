# User animations for the PixelAnim driver

The `PixelAnim` driver ships six built-in effects for addressable LED strips.
You can add your own without rebuilding the firmware: drop a text file into the
LittleFS directory `anims`, and it becomes an ordinary entry in the animation
list - a button in the web panel, a name you can pass to `Anim`, and an effect
in the Home Assistant light card.

Ready-to-upload examples live in [docs/anims](anims). Every one of them is
reproduced in this page.

- [What you need](#what-you-need)
- [Quick start](#quick-start)
- [Getting files onto the device](#getting-files-onto-the-device)
- [Frame mode](#frame-mode-literal-colours)
- [Op mode](#op-mode-a-program-per-frame)
- [Header keys](#header-keys)
- [Op reference](#op-reference)
- [Expressions](#expressions)
- [Speed, and why ops work on the whole strip](#speed-and-why-ops-work-on-the-whole-strip)
- [Managing the list](#managing-the-list)
- [Home Assistant](#home-assistant)
- [autoexec.bat and startup](#autoexecbat-and-startup)
- [Troubleshooting](#troubleshooting)

## What you need

- A firmware build with the `PixelAnim` driver and LittleFS. Most builds have
  both; a few small platforms disable the driver.
- A driver for the strip itself, started **before** `PixelAnim` - `SM16703P`,
  `SM15155E` or whichever one matches your hardware - with its pixel count set.

## Quick start

Enter these in the web console, or see
[autoexec.bat and startup](#autoexecbat-and-startup) to make them permanent:

```
startDriver SM16703P
SM16703P_Init 60
startDriver PixelAnim
```

Now create `anims/police.anim` (see the next section for how) containing:

```
name=Police
speed=8
frame FF0000 FF0000 0000FF 0000FF
frame 0000FF 0000FF FF0000 FF0000
```

then run `AnimReload`. A **Police** button appears in the LED panel next to the
built-in effects, and `AnimList` prints:

```
Anim 0: Rainbow Cycle [built-in]
Anim 1: Fire [built-in]
...
Anim 6: Police [anims/police.anim]
```

## Getting files onto the device

You do not have to create the `anims` directory first - writing a file to a path
inside it brings it into existence.

- **Web app** - open the LittleFS tab and create a file called
  `anims/police.anim`.
- **HTTP** - `POST` the file body to `api/lfs/anims/<name>.anim`, e.g.
  `curl -X POST --data-binary @police.anim http://<device>/api/lfs/anims/police.anim`.

The extension does not matter; every regular file in `anims` is treated as an
animation. The single exception is `hidden.txt`, which the driver uses to
remember which entries you have hidden.

Newly uploaded files are picked up by `AnimReload`, or by the **Reload from LFS**
button in the panel, or at the next reboot.

## Frame mode: literal colours

If a file contains at least one `frame` line it is a frame animation. Frames are
played in order, one per animation tick, then it loops.

```
# Frame mode: two literal frames, played one after the other and looped.
name=Police
speed=8
frame FF0000 FF0000 0000FF 0000FF
frame 0000FF 0000FF FF0000 FF0000
```

Each colour is six hex digits, `RRGGBB`, optionally with a leading `#`. Colours
may be separated by spaces or by commas.

A frame **does not have to be as long as your strip**. It is tiled, so the four
pixels above repeat all the way along - the same file works on 4 LEDs and on
300. A frame longer than the strip simply has its tail ignored.

## Op mode: a program per frame

If a file has no `frame` line, its lines are ops, and the whole list runs once
per tick. Ops act on the whole strip, so a typical animation is a handful of
lines rather than one line per pixel.

```
# Op mode: a bright head running along the strip, leaving a fading tail.
name=Tail Chaser
speed=2
fade 40
shift 1
pixel 0 $r $g $b
```

Each frame this dims what is already lit, slides the whole strip along by one
pixel - which turns the previous head into the start of a tail - and paints a
fresh head at pixel 0 in whatever colour the light is currently set to.

Blank lines are ignored, and so are lines starting with `#` or `//`. Comments
must be on **their own line**: there are no trailing comments, so
`fade 40 # dim` is not valid.

## Header keys

Both modes accept two optional keys. They must appear near the top of the file:
only the first ~190 bytes are scanned for `name=`.

| key | meaning |
|---|---|
| `name=My Comet` | the name shown in the panel, in `AnimList` and in Home Assistant. Defaults to the file name with its extension dropped. May contain spaces. |
| `speed=2` | the tick divider applied when this animation is selected. `speed=2` runs it at half rate. Optional; it stays adjustable afterwards with `AnimSpeed` or from the panel, but selecting the animation again re-applies it. |

## Op reference

`<r> <g> <b>` are 0-255 components. Everything numeric is an
[expression](#expressions), so `$t`, `$n` and friends can be used anywhere a
number can.

| op | arguments | what it does |
|---|---|---|
| `fill` | `<r> <g> <b>` | paints every pixel the same colour |
| `clear` | *(none)* | paints every pixel black |
| `fade` | `<0-255>` | dims the whole strip; larger fades faster (`fade 255` is a clear) |
| `shift` | `<n>` | rotates the strip by `n` pixels, wrapping around. Negative shifts the other way |
| `pixel` | `<index> <r> <g> <b>` | paints one pixel |
| `gradient` | `<from> <to> <r> <g> <b> <r> <g> <b>` | interpolates between the two colours across the pixel range. The endpoints are clamped to the strip and swapped if given the wrong way round |
| `rainbow` | `<offset> <spread>` | the built-in rainbow. `offset` 0-255 rotates the colours, `spread` is how much of the colour wheel fits on the strip (256 = one full rainbow) |
| `chase` | `<spacing> <offset> <r> <g> <b>` | lights every `spacing`-th pixel. `spacing` is clamped to at least 1 |
| `sparkle` | `<chance> <r> <g> <b>` | lights random pixels. `chance` is out of 256, so 4 is roughly one pixel in 64 per frame |
| `heat` | `<flameHeight> <sparks>` | the built-in fire. Larger `flameHeight` gives shorter flames (the built-in default is 50); `sparks` is 0-255 and controls how lively it is |
| `set` | `<index> <value>` | stores a value in variable `$v<index>`. The index is a plain number 0-7, not `$v0` |

Nothing clears the strip between frames, which is what makes `fade`/`shift`
trails work. `fill`, `clear`, `rainbow` and `heat` touch every pixel and so
overwrite whatever was there; the others paint over it, which is how `sparkle`
ends up as an overlay. To start each frame from scratch, begin with `clear`.

An op given too few arguments is rejected with an error in the log and skipped;
the rest of the file still runs.

## Expressions

Any numeric argument may be an expression instead of a number. Expressions go
through the same evaluator as the rest of OpenBeken, so `+ - * / %` and the
comparisons `> < >= <= == != && ||` all work, and parentheses group as usual.
`%` works on whole numbers.

**An expression must not contain spaces** - arguments are split on whitespace
and commas, so `$n - 1` is three arguments while `$n-1` is one.

| variable | value |
|---|---|
| `$t` | frame counter, starts at 0 when the animation is selected and counts up every frame |
| `$n` | number of pixels on the strip |
| `$r` `$g` `$b` | the light's current colour, so an animation can follow the colour picker |
| `$v0` .. `$v7` | your own variables, written with `set` |

Plain numbers are resolved once when the file is parsed and cost nothing per
frame. Only arguments that are actually expressions are re-evaluated, so there
is no reason to avoid them - just don't put one where a constant would do.

Comparisons evaluate to 1 or 0, which is how you branch without an `if`. This is
`pulse.anim`, which breathes the strip in and out in its own colour:

```
name=Pulse
speed=1
set 0 $t%64
set 1 ($v0<32)*$v0+($v0>=32)*(64-$v0)
fill ($r*$v1)/32 ($g*$v1)/32 ($b*$v1)/32
```

`$v0` is a sawtooth counting 0..63. `$v1` follows it upward for the first half
and back down for the second, giving a triangle that runs 0 -> 32 -> 0, and the
`fill` scales the light's own colour by it.

And this is `sunset.anim`, where `$t%$n` is a horizon that climbs the strip and
wraps around:

```
name=Sunset
speed=3
gradient 0 $t%$n 255 60 0 255 160 40
gradient $t%$n $n-1 120 40 90 10 0 60
```

## Speed, and why ops work on the whole strip

Animations are driven by the firmware's 25 ms timer, so 40 frames per second is
the ceiling. `speed=` in the file and the `AnimSpeed` command are dividers on
top of that: `speed=2` gives 20 fps, `speed=8` gives 5. `speed=0` and `speed=1`
both mean every tick.

That is also why there is no per-pixel loop in this format. The obvious
alternative - writing animations as OpenBeken scripts - runs into the script
VM's budget of 20 commands per tick: a 60-LED strip painted a pixel at a time
needs several times that for a single frame, so it would take several ticks to
draw one frame while starving every other script on the device. Here each op
paints the whole strip in native code, so a five-line program is five
operations per frame however long the strip is.

## Managing the list

Built-in animations keep indexes 0-5 and user animations are appended after
them, in the order the directory lists them. Hiding an entry does **not**
renumber anything, so `Anim 3` keeps meaning the same effect.

| command | what it does |
|---|---|
| `Anim <nameOrIndex>` | selects an animation. Names are matched without regard to case and may contain spaces (`Anim Candy Chase`). `Anim None` stops |
| `AnimSpeed <n>` | tick divider, as above |
| `AnimList` | logs every entry with its index, source file and whether it is hidden |
| `AnimReload` | rescans `anims` without a reboot |
| `AnimEnable <nameOrIndex> <1 or 0>` | shows or hides an entry, built-ins included. The flag may be left off, and then means show |

Hidden entries are left out of the panel's button grid and of the Home Assistant
effect list, but keep their index and can still be selected by command. The
choice is saved to `anims/hidden.txt` and survives reboots, so `AnimEnable` does
not need to be repeated at startup.

The panel has the same controls: a **Reload from LFS** button, and a `Hide ...`
toggle for every entry.

## Home Assistant

The effect list published by MQTT discovery is built from the visible entries,
and Home Assistant sends the effect **name** back, so your animations show up in
the light card's effect selector alongside the built-ins and work without any
index bookkeeping.

**Home Assistant does not notice new animations on its own.** After adding,
removing, renaming or hiding one, re-publish discovery:

- run `scheduleHADiscovery 1`, or
- press **Start Home Assistant Discovery** on the device's Home Assistant
  config page.

If the old list is still showing afterwards, reload the MQTT integration in Home
Assistant - it caches the discovery payload per entity.

## autoexec.bat and startup

`autoexec.bat` in the root of LittleFS runs on every boot. See
[autoexec.bat examples](autoexecExamples.md) for the general idea. A complete
LED strip setup looks like this:

```
// the strip driver first, with the pixel count
startDriver SM16703P
SM16703P_Init 60
// then PixelAnim, which scans the anims directory as it starts
startDriver PixelAnim
Anim Campfire
// AnimSpeed goes after Anim: selecting an animation applies the speed= from
// its file, so setting the speed first would just be overwritten
AnimSpeed 3
```

The order matters: `PixelAnim` needs the strip to exist before it can paint it.

`AnimReload` is **not** needed here - the driver scans `anims` as part of
starting up, so anything already on the filesystem is found. `AnimEnable` is not
needed either, because `hidden.txt` is read during that same scan. `AnimReload`
is only for picking up files you have just uploaded on a running device.

## Troubleshooting

| symptom | cause |
|---|---|
| the file is not in `AnimList` | it is not directly inside `anims`, or it is called `hidden.txt`, which is reserved. Run `AnimReload` after uploading |
| `... has no frames and no ops` in the log | the file is empty, or every line in it is a comment, or every line was rejected. The log lines just above will name the bad ones |
| `file name too long` in the log | the path `anims/<file>` has to fit in 64 characters, so keep file names under about 55 |
| the name in the list is the file name | `name=` is missing, misspelt, or further than ~190 bytes into the file. Put it in the first line or two |
| `Anim <name>` selects the wrong effect | two entries share a name and the first one wins - a user animation called `Comet` is shadowed by the built-in `Comet`. Rename yours, or select it by index |
| `bad color` or `unknown op` in the log | a colour that is not exactly six hex digits, or a misspelt op. The rest of the file still loads |
| an argument is ignored or reads as 0 | an expression with a space in it got split into several arguments. Write `$n-1`, not `$n - 1` |
| the effect is missing in Home Assistant | discovery has not been re-published - see [Home Assistant](#home-assistant) above |
| colours look wrong | check the strip's channel order in the driver's settings, not the animation |
| it runs too fast or too slow | `speed=` in the file sets the initial rate; `AnimSpeed` changes it live. The ceiling is 40 fps |
