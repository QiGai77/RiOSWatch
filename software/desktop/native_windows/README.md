# RiOS Desktop — Native Windows workbench

The Windows desktop frontend uses WPF, not LVGL, a framebuffer, screenshots or a WebView. The round 466 × 466 face is a native hierarchy of clickable controls, textbox, task/app pages and crown navigation. The original RIO mascot is a decorative asset, with native eye shapes and vector icons. The adaptive workbench uses the dark RiOS design, customizable cards and Google Sans (with Chinese system fallback).

## Build and run

Use Windows with .NET Framework 4.8 WPF references. Run `build.ps1`, and place the resulting EXE next to the existing portable RiOS Desktop python/node/software runtime, Google Sans font files and original `rio_seed.png`. The hardware firmware and LVGL regression simulator remain unchanged; the WPF program is the Windows user-facing frontend.

Experiment mode uses the existing Pi SDK fixture and authenticated loopback Gateway. In live mode the owner configures the provider using a password box and the existing OpenAI-compatible watch profile route. Exact-digest task approval and separate PC consent remain authoritative. No API credentials are embedded.

## Verification

`--self-test <new-dir>` runs the native button event, sends real requests to the experimental Pi backend, performs an exact approval, verifies a result attachment, and renders 28 app entry routes. It does not demonstrate every application's end-to-end behavior, physical peripherals, microphone capture, external account connectors, or a real model provider. Hardware-dependent data is explicitly simulated in experiment mode. ALLTEST runs the existing backend suite, not a substitute for live manual GUI validation.
