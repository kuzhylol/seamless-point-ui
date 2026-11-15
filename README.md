# seamless-point-ui

Minimal LVGL v9.4 base app for the Seamless Point round display:

- Raspberry Pi 4, GC9A01 240x240 round panel via `gc9a01.dtbo` (Linux framebuffer)
- Optional touch input via evdev (e.g. CST816X)

The UI is a black screen with an animated ring, a centered "Seamless Point" title,
a percent value and a tap counter. Tapping toggles the ring color. Nothing is drawn
in the corners.

## Layout

- `src/main.c`: platform code (LVGL init, tick, fbdev/evdev or SDL, main loop, signals)
- `src/ui.c`, `src/ui.h`: UI only, no platform code
- `src/theme.c`, `src/theme.h`: palette, type scale, shared button style, toasts
- `lv_conf.h`: LVGL config for the standalone build (`LV_COLOR_DEPTH 16`, fbdev + evdev)

## Build modes

### Standalone (default)

LVGL v9.4.0 is fetched with CMake FetchContent and built statically with the
project's `lv_conf.h`:

```sh
cmake -B build
cmake --build build -j
```

Offline build with a local LVGL v9.4.0 checkout:

```sh
cmake -B build -DFETCHCONTENT_SOURCE_DIR_LVGL=/path/to/lvgl
```

For the target, use a cross toolchain file or the Yocto SDK environment
(`. environment-setup-*` then the same commands).

### Host simulator (SDL2)

Needs SDL2 development files (`pkg-config sdl2`). Opens a 240x240 window, mouse acts as touch:

```sh
cmake -B build-sdl -DSP_UI_SDL=ON
cmake --build build-sdl -j
./build-sdl/seamless-point-ui
```

Headless smoke test (exit status 0 means a clean shutdown):
`SDL_VIDEODRIVER=dummy timeout --preserve-status -s INT 2 ./build-sdl/seamless-point-ui`.
`SP_UI_SDL` can't be combined with `SP_UI_SYSTEM_LVGL`.

### System LVGL (Yocto)

Links against the installed lvgl via pkg-config (`lvgl.pc`). The installed
`lv_conf.h` from the lvgl package is used; the project's `lv_conf.h` is ignored.

```sh
cmake -B build -DSP_UI_SYSTEM_LVGL=ON
cmake --build build -j
```

## Run

```sh
./build/seamless-point-ui
```

Environment variables:

| Variable | Default | Meaning |
|---|---|---|
| `SP_UI_FBDEV` | `/dev/fb-round`, else `/dev/fb0` | Framebuffer device. `/dev/fb-round` is the udev link to the GC9A01 panel, whichever fbN it gets. |
| `SP_UI_EVDEV` | `/dev/input/touch-round`, else autodetect | Touch device. `/dev/input/touch-round` is the udev link to the CST816S. Autodetect picks the first `/dev/input/eventN` with absolute X and `INPUT_PROP_DIRECT`, falls back to `/dev/input/event0` (logged as a fallback, may not be a touchscreen), else runs without input. |
| `SP_UI_BACKLIGHT` | first `/sys/class/backlight/*` with levels, else none | Backlight used for dimming. It needs `max_brightness` above 1 and a writable `brightness`, else the UI dims with a black overlay. fbtft's on/off `fb_ili9340` (GPIO18, `max_brightness` 0) counts as none. |

Timeouts: after 15 s without touch the UI shows the active device with the cover on top, or the idle
screen without devices. On the Bluetooth screens that takes 45 s, a running scan, pairing or connect holds it off.
Dimming: after 60 s without touch the display goes to 20% brightness, never while the
now playing cover shows. A touch or the cover showing up brings it back to full brightness.
The touch that wakes it is swallowed, so a tap on the dark display never presses a button.
A running Bluetooth scan or pairing holds the dim off but doesn't wake a dimmed display.
The journal gets `seamless-point-ui: display dimmed` and `seamless-point-ui: display on`.
The panel's backlight is on/off only, so the UI dims with a black overlay at 80% opacity.
A PWM backlight in `/sys/class/backlight` is used instead once the device tree has one.

Headless host tests of the dimming, the tap to the cover and the metadata sessions
(no ctest needed, the binaries are the tests):
```sh
cmake -B build-test -DSP_UI_TESTS=ON
cmake --build build-test -j
./build-test/sp-ui-test overlay && ./build-test/sp-ui-test backlight && ./build-test/sp-ui-test tap
./build-test/sp-meta-test
```

The app prints the detected framebuffer geometry and touch device at startup. It exits
with status 1 if the framebuffer can't be opened. SIGINT/SIGTERM exit cleanly.

Memory log: the app writes one line to stderr (the journal under systemd) at start,
every 10 minutes, after a slow loop pass and when LVGL reports running out of memory
(those two at most once a minute), and once if anonymous memory grows by more than 16 MB:
```
seamless-point-ui: mem periodic: rss 29412 kB, anon 6120 kB (+384), heap 3876 kB, objs 187, timers 7
```
`rss` and `anon` come from `/proc/self/statm` (anonymous excludes file-backed pages such
as the mapped fonts), the number in brackets is the anonymous change since start. `heap`
is glibc `mallinfo2()`. With LVGL's builtin allocator it is replaced by
`lv <used>/<total> kB, frag <n>%, free block <n> B`. `objs` and `timers` count LVGL
objects and timers. Watch it with `journalctl -u seamless-point-ui | grep "mem "`.
If touch axes are swapped or inverted on hardware, use `lv_evdev_set_swap_axes()` /
`lv_evdev_set_calibration()` in `input_init()`.

## Yocto recipe notes

No recipe is provided yet. A recipe would need:

```
DEPENDS = "lvgl"
inherit cmake pkgconfig
EXTRA_OECMAKE = "-DSP_UI_SYSTEM_LVGL=ON"
```

The meta-oe `lvgl_9.4.0.bb` defaults to `PACKAGECONFIG ??= "drm"`, which has no fbdev.
Without fbdev, the build stops with `#error "lvgl built without LV_USE_LINUX_FBDEV or LV_USE_SDL"`.

meta-seamless-point's `recipes-graphics/lvgl/lvgl_%.bbappend` takes care of this. It sets
`PACKAGECONFIG = "fbdev"` (fbdev + evdev) and adds `seamless-point.cfg`
(`CONFIG_LV_COLOR_DEPTH_16=y`, `CONFIG_LV_FONT_MONTSERRAT_24=y`, printf logging). The
cfg also selects the C library malloc, string and sprintf instead of LVGL's 64 KB
builtin pool, which the FreeType glyph caches outgrew, and pins the image and FreeType
cache bounds (`LV_CACHE_DEF_SIZE=0`, `LV_IMAGE_HEADER_CACHE_DEF_CNT=0`,
`LV_FREETYPE_CACHE_FT_GLYPH_CNT=256`).

Without that bbappend, enable fbdev yourself:

```
PACKAGECONFIG:append:pn-lvgl = " fbdev"
```

The title then falls back to Montserrat 14, because stock Kconfig only enables 14. Color
depth doesn't matter: the fbdev driver picks RGB565 from the framebuffer's bpp.
