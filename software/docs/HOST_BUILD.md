# Native LVGL host build

The watch UI is native LVGL v9.4.0 from official https://github.com/lvgl/lvgl, pinned commit c016f72d4c125098287be5e83c0f1abed4706ee5. No HTML/web screenshots or mock drawing. The Linux/WSL host gives LVGL 466×466 RGB565 partial draw buffers (40 rows), copies each real flush area/stride into a framebuffer, and calls flush_ready. PNG files encode that framebuffer; PPM also supported. Time is deterministic controlled 5ms ticks. Pointer taps, holds and swipes are actual LVGL input-device events. Native device adapter uses the same app and UI, but physical ESP32/display/touch/audio are separate qualification.

## Build

Linux with git, GCC/G++, cmake ≥3.20, make, pthread and libc. No SDL, browser, libpng or installed GUI kit required by default.

    cd /mnt/e/RiOS-Watch
    bash scripts/build_host.sh

The bootstrap verifies the exact commit. On WSL /mnt/ paths it uses a Linux native cache under ~/.cache/rios-watch (building directly from the thousands of source files on NTFS is much slower). Native Linux without mounted NTFS uses third_party/lvgl and build-host. Output binary path printed at end. Set RIO_LVGL_DIR to an existing verified checkout, RIO_BUILD_DIR for specific build, RIO_JOBS for parallelism. RIO_PLATFORM_ONLY=ON builds independent software display smoke. Default builds core application, all UI sources and assets, plus tests. Third-party caches and binaries are ignored by Git.

## Run

    ./rios_watch --output home.png
    ./rios_watch --demo --output demo.png
    ./rios_watch --demo --script /mnt/e/RiOS-Watch/tests/demo_flow.txt
    ./rios_watch --script /mnt/e/RiOS-Watch/tests/offline_flow.txt
    ./rios_watch --interactive

Default is honest offline no task data/no gateway/no microphone. Explicit --demo adds simulated sample states only. Screenshots of demo are not live tasks. --interactive reads one command per line; wait, tap, hold and swipe commands drive the actual LVGL pointer. Example:

    wait 250
    hold 233 180 700
    assert-page APPS
    snapshot apps.png
    crown
    assert-page HOME
    quit

Host controls: crown (click), turn -1/1 (rotation), plus, minus, talk down/up. Other tests can dispatch app action names, not fabricated network. demo-state / demo-music / demo-clock permitted only with --demo. No real backend connection.

## Waveshare 1.46 panel preview

    ./rios_watch --panel-pixels --output panel.png
    ./rios_watch --panel-pixels --script tests/waveshare_pixels_flow.txt

The same native LVGL tree renders into the 466px design framebuffer. This mode
exports the board BSP's exact 412×412 nearest-pixel sampling (black outside the
circular visible panel); tap/hold/swipe arguments are physical panel pixels,
mapped with the same BSP touch transform. It does not simulate LCD optics or
claim hardware measurements. The usual --waveshare mode retains logical input
for existing tests. Demo sources are explicitly simulated.

## Optional X11 live window

With X11 development headers and libX11 available:

    bash scripts/build_host.sh -DRIO_ENABLE_X11=ON
    ./rios_watch_x11 --demo

Interactive window displays real LVGL flushes. Mouse left-button touch, drag scroll/swipe, hold the mascot to open applications, Enter crown click, arrows crown rotation, +/- physical buttons, Space push-to-talk (demo or safe offline), Esc close. No system settings changed. 
WSL Ubuntu 24.04 on test PC already had libX11.so.6 and WSLg DISPLAY but development headers absent. To avoid installation, matching official package libx11-dev_1.8.7-1build1_amd64.deb and x11proto-dev_2023.2-1_all.deb were downloaded and extracted locally via dpkg-deb -x into ignored third_party/x11-dev-cache/root. The optional override flags on this computer:

    bash scripts/build_host.sh -DRIO_ENABLE_X11=ON \
      -DRIO_X11_INCLUDE_DIR=/mnt/e/RiOS-Watch/third_party/x11-dev-cache/root/usr/include \
      -DRIO_X11_LIBRARY=/lib/x86_64-linux-gnu/libX11.so.6

To add a short own-window smoke test when a display is connected, add -DRIO_X11_SMOKE=ON. The ordinary suite remains headless. X11 optional smoke opens and closes only RiOS's own window, checks rendering and its own synthetic button input. 
Package source: https://packages.ubuntu.com/noble/libx11-dev and https://packages.ubuntu.com/noble/x11proto-dev. Development headers/cache are not committed.

## Tests

Eight default CTests: platform_smoke, offline_flow, demo_flow, home_smoke, tasks_smoke, apps_smoke, device_port_sync, device_port_async. Tests assert actual framebuffer writes, pointer input, original Home mascot gestures, task ownership/select/attachment/error behavior, local apps, service-offline honesty, and host fake-driver buffer transfer ownership. The optional ninth X11 test needs a connected local display. Tests do not imply real ESP32 flashing, panel electrical compatibility, live AI provider connection, physical microphone, Bluetooth or phone/PC control.

Official LVGL built-in fonts used on host include Montserrat 8–48 even sizes and Source Han Sans SC 16 (limited built-in CJK coverage); supplemental RiOS generated font is included from assets. The device build uses its own LVGL configuration and memory constraints.
