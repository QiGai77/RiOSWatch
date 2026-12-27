# RiOS native LVGL Tasks view

- Source: `src/rio_tasks.cpp`; fixed vector task-icon geometry, 18 original task categories, in `src/rio_task_icons.h`. Uses actual LVGL 9.4 draw events, not HTML or screenshot compositing.
- A tap on the Tasks capsule expands/collapses the list. Two tasks per page (up to six valid unique task IDs); use the arrows or a horizontal swipe. Both running tasks can display their independent animated progress at once.
- A row click resolves the stable task ID at release. A reorder/removal during press invalidates that gesture. Detail uses the ID and refreshes from RioModel. Returning from attachments restores selected_task and task_detail_open. Crown selection in list highlights the selected card and jumps to its page without opening it; task_detail_open=true alone opens detail. A visible selected ID retains focus across model reordering. Back from detail clears selection via RIO_ACT_SELECT_TASK(0).
- Determinate progress reflects the actual bounded 0…100 model value without a numeric label; measured zero remains empty. Unknown progress (-1) has a moving indeterminate segment only while running. The native horizontal 5-stop colors evolve with time; card rims are low-intensity, rounded, gradient-filled insets. Completed, failed or cancelled tasks have distinct result markers and no progress bar.
- Screenshot/files controls have separate 68×48-px hit areas and outline glyphs, counts are exact from the model; zero-count controls do not dispatch actions. Actual metadata/content belongs to root attachment page/service. Task tiles are illustrations, not screenshots.
- Stop and resume dispatch only when model indicates availability. The service owns execution, approvals and state updates. No local completion or fabricated files.
- Demo label visible when model.demo. UI update happens on LVGL thread. One 50ms timer per view, deleted with owning view. Only working header/cards are invalidated per tick. No animated timers after deletion; actual device performance and physical touch/AMOLED behavior not verified.
- Selected title/subtitle uses native LVGL font availability; Latin Montserrat baseline, shared OFL-derived rio_font_cjk (3,785 glyphs from original R11 asset, optionally chained to LVGL bundled Source Han Sans SC subset) as task title/subtitle fallback; coverage is limited, not all Unicode.

## Native host test
`tests/tasks_smoke.cpp` is an independent executable against the existing host platform and LVGL library. It renders PNG files from actual RGB565 framebuffer, checks animated changes, rejects reordered press/release, verifies paging, real selected IDs, attachment action dispatch, disabled zero-count control, stop, completion, removal and timer cleanup. No APIs, network requests or physical watch involved.


Verified on host (WSL Ubuntu GCC 13, LVGL v9.4.0 pinned revision, real RGB565 output):
```
PASS native LVGL task flow: animated pixels, stable-ID reorder, page, select, attachments, stop, terminal, crown focus/confirm/reorder, removal, timer cleanup
```
PNG snapshots in docs/tasks-native/ are actual native flush output. After visual review, list-only hiding of action buttons and single-action centering were fixed; rerun passed, including list button-area pixel assertion. Demo values are test fixtures, not a report of real tasks.

