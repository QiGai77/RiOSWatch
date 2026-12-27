# RiOS Watch · Browser Simulator

Independent, owner-private preview, not the firmware or an update to QiGai77/RiOS-Watch.
The approved Seed mascot and sample native LVGL framebuffer image assets are reused from the
user's RiOS-Watch project revision eda3ca5. Original design workflow builds on Oriole (MIT),
and user-owned RiOS additions. The sample native render previews are test fixtures.

Browser simulation handles interactions and test tasks locally. Actual AI requests are opt-in:
a user-entered DeepSeek key exists only in the active page's memory and is used in an explicit
same-origin request to a private proxy with fixed official DeepSeek endpoint. No saved local
credentials, secret in URLs, request logging or automatic third-party model invocation.

Run `node build.mjs` then `node dev.mjs` for local preview. The worker deployment is
`dist/server/index.js` plus generated assets.js. No hardware or actual PC/phone controls are
claimed. Music requires owner-selected local content; simulated device states are marked.

## Display reference
V2 aligns browser components to the original native RiOS LVGL framebuffer screenshots. PCB, code and PDF tile artwork is cropped from the project’s own 466×466 sample framebuffers, with live labels and controls rendered separately. Montserrat is distributed under the included SIL OFL license. The website remains a browser simulation, not native firmware.

### Daily watch interaction update
The simulator preserves the original RIO AI face. Quick controls open by tapping time or swiping down; side swipe or turning the crown opens Glance. Swiping up opens notifications. Launcher preferences pin four favorites and select list/grid. Timer presets, stopwatch laps, calculator, screen flashlight and simulated display dimming work locally. Network and device state are explicitly browser-only; no hardware pairing or health data is invented.

Design references (independent implementation):
- [Wear OS Material 3 Expressive](https://developer.android.com/design/ui/wear/guides/get-started) — round display, tonal controls and tiles.
- [watchOS HIG](https://developer.apple.com/design/human-interface-guidelines/designing-for-watchos/) — crown navigation, shallow hierarchy and glanceable information.
- [InfiniTime](https://docs.infinitime.io/en/latest/user-documentation/index.html) — quick control and utility apps.
- [Bangle.js app ecosystem](https://github.com/espruino/BangleApps) — app launcher and reusable widgets.

### Files and RiOS Connect
Files app includes folder navigation, sample document pages genuinely rendered from seven generated formats, page turns and zoom, local image/text/code imports (kept in browser memory), and generated task outputs. Personal Office/PDF rendering requires the independent host document converter. No automatic file scanning or upload.

RiOS Connect opens the explicitly configured owner-local Companion control page. The hosted website neither receives pairing tokens nor serves as a public terminal proxy. Physical Windows/Android and native-watch connection must be verified separately.
