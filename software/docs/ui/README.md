# Native watch interaction review

This is the actual 466 × 466 LVGL application rendered on a host using the
same C++ UI core as the firmware, not a browser approximation. The before
captures are from the previous native build; the after captures come from this
revision. No physical watch, paid model or private phone data was used.

![Actual native launcher after the redesign](launcher.jpg)

![Comparison of actual native UI captures](before-after.jpg)

## Changes

- Replace the 25-item application list with five grouped, two-column pages:
  Daily, Connected, Health, Tools and System. All 25 entry points are preserved.
  Left/right gestures and two dedicated touch buttons change group; crown
  detents navigate the shared app order (including multiple detents in one
  input). Returning from an app restores the group and selected tile.
- Draw distinct 24 px outline icons with LVGL primitives, using the existing
  M3-inspired low-saturation color palette, not emoji or imported images.
  Four-item groups have larger hit areas. The bottom pager fits inside the
  circular panel. Only the visible group creates tiles.
- Keep the original RIO mascot and working-state glow. Refine home hints,
  transcript spacing and Tasks/Talk buttons, and retain the existing
  Dynamic-Island-like task presentation with clock and larger navigation.
- Timer/stopwatch controls inset from the circle; timer and alarm
  adjustment steps are explicit. Timer/battery arcs leave a top time gap.
  Calendar eliminates the dense cell borders; world-clock labels and times
  align in a single row. Disable unavailable controls visibly instead of
  implying they work. Add Chinese fallback to daily app text.
- Notification, Files and Mini apps empty/offline states describe the
  actual missing connection/setup, with clear icon and text. Real Agent
  messages and existing file/approval actions are preserved.

## Actual verification

The new `tests/launcher_touch_flow.txt` traverses all 25 entries by actual
LVGL pointer clicks (not direct app dispatch), returns via their real back
controls, verifies multi-detent crown navigation, both wrap directions and
group swipe. `tests/apps_smoke.cpp` additionally checks group buttons,
swiping, exact action dispatch, timer/alarm controls and disabled buttons.

A full native CTest run passed 26/26, including real local HTTP gateway,
companion, document previews, native mini apps, phone services, UI and
controller tests. The final small task-header change is additionally tested
with task, home, launcher and demo UI tests. The gateway regression now
explicitly verifies both real preceding task-completion notices before
testing the independent notification and uses a real pointer click to mark
it read, rather than silently assuming only the fixture notice exists.

A separate real SHA256 file task was also executed via localhost; its
verified output, completion card and notification were displayed and the
wrist mark-read action was checked. Test data was explicitly synthetic.
The physical ESP32-S3 board and touch accuracy on the actual 1.43-inch panel
remain untested. WebAssembly site is a separate deployment.

### Follow-up browser QA
A long checksum filename exposed title wrapping over metadata in the actual WASM document viewer. The title and directory-row filename are now explicitly single-line and ellipsized with a separate metadata row, a visible gap above the preview and non-overlapping Back/Full buttons; the native long-name PDF integration checks the rendered gap as well as document page/zoom interactions.
