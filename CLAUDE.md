# Known issues

## PixelAnim: custom animation speed leaks into built-ins

Reported 2026-08-24, not yet fixed.

In `PixelAnim_SetAnim()` (`src/driver/drv_pixelAnim.c`, the `else if (PixelAnimUser_GetLoadedSpeed() >= 0)` branch, ~line 439), `g_speed` is only overwritten when the newly-selected animation's file specifies `speed=`. There's no `else` to reset `g_speed` back to a default when the new animation doesn't request one. Built-in animations never set `speed=`, so selecting a custom animation with `speed=8` and then a built-in leaves the built-in silently running at 1/8 rate.

A `// BUG:` comment marks the exact spot in the source. Fix: reset `g_speed` to a default (0, matching its declared initial value at `drv_pixelAnim.c:290` — confirm 0 truly means "normal rate" in the tick logic before reusing it) whenever the newly-selected animation doesn't request its own speed. Add a self-test in `src/selftest/selftest_pixelAnim_user.c` that selects a `speed=` animation, then a built-in, and asserts the built-in runs at normal rate.
