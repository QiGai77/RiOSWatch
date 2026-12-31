# RiOS Watch · Pair once, stay in control

Native Android implementation of the owner-supplied eight-screen concept. The app uses the project's original Seed texture, native vector eye/face art, floating three-destination navigation, translucent outlined cards, radial blue/violet/teal light pools, white capsule primary actions, and Google Sans Flex. No concept screenshots are overlaid on controls. System bars and the keyboard use actual Android insets.

## Pages and interaction states

| Concept | Native state |
|---|---|
| 01 Discover | Decorative RiOS watch and explicit Pair action; remembered link only appears when local binding exists. |
| 02 Verify | Full private HTTPS endpoint, pinned certificate fingerprint, and masked 32–128-character setup credential. The six segments indicate input only, not a fictional six-character protocol. |
| 03 Pair | Animated ring while the actual TLS and one-use credential handshake runs. Local cancel stops pending/current session. |
| 04 Linked | Verification succeeds only when the real original session is ready; real lease timer and measured Gateway poll round-trip time. |
| 05 Share | Explicit opt-in toggle rows for selected notification apps, media, call state and call control; all off by default. The real protocol fixes scopes at pairing, so this step appears before the network handshake. |
| 06 Home | Real link/session state, selected apps/player, pending approvals, and a lease progress indicator. No invented device battery or Agent task progress. |
| 07 Confirm | Native bottom dialog showing action, package, target ID, value and digest; Approve/Reject still call the original exact proposal confirmation path. |
| 08 Privacy | Actual lease cap and countdown, authorized manual renew/stop, remembered device revocation, per-notification preview always required, system permissions and optional BLE association. A new code must be issued by the owner at Gateway. |

The supplied artwork's 69% firmware task, 82% battery, sample 24 ms and six-symbol code are illustrative, not runtime data. The watch drawing is an illustration, not proof of device discovery. The current phone protocol does not expose a watch battery or Agent task progress to this phone scope.

## Code boundaries

- `GlassUi.java`: native styling, original Seed watch illustration, outlines and decorative motion.
- `ConceptPages.java`: eight concept-state layouts and notification/request list.
- `MainActivity.java`: navigation and explicit user consent, system authorization and exact command approval; no network worker.
- `PhoneSession.java` and `PhoneLease.java`: read-only session projection and manual renewal only for the already-authorized renewable lease within the original cap. The existing TLS, P-256 binding, reconnect and receipt reconciliation remain intact.

Google Sans Flex is provided by the [official Google Fonts project](https://github.com/googlefonts/googlesans-flex) under SIL OFL 1.1; see `GOOGLE-SANS-FLEX-OFL.txt`. Seed is copied from `software/assets/rio_seed.png`, the existing project-owned illustration.
