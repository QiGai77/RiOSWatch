# RiOS Phone Link V3 — Android/native checkpoint

Actual scoped phone software and native LVGL Phone23 integration, not a physically verified Android or ESP32 release. Android API 35, minimum API 33, Java 17, Android Gradle Plugin 8.7.3. See the latest build evidence for APK compilation status; physical OPPO testing remains pending.

## Owner control

- The owner explicitly selects up to twelve notification applications in the phone UI. Android system Notification Access is required. Default is generic new-notification metadata only; no title/body, history, secret notifications or work-profile content. A single currently active notification may be shared only after its actual selected text is previewed and confirmed on the phone. Change/removal rejects stale previews; likely OTP content is blocked. No notification actions are invoked, and marking watch notices read does not dismiss phone notifications.
- The owner selects one media application. Track title/artist sharing is separately opt-in. Existing native Music controls queue an exact action; the phone must confirm each operation visibly against the selected live media session. Play/pause/next/previous/stop/absolute volume are only provided if supported by the actual Android MediaController. There is no implicit player launch or audio stream.
- TelephonyCallback supplies actual cellular call status after READ_PHONE_STATE permission. The optional actual call controls require Android CompanionDeviceManager WATCH association of a physical owner watch, OS-granted MANAGE_ONGOING_CALLS, and one current eligible InCallService Call. The native Phone page queues answer/hangup; a separate visible phone-owner confirmation is required before the real Call.answer or Call.disconnect. No outgoing dialing, contacts, phone numbers, call logs, microphone recording, emergency/work-profile/unknown call actions or deprecated TelecomManager fallback. Emergency-number check stays on phone. Dispatch acknowledgment is not proof that the call was answered/ended; observe the later OS state.

## Setup

Build in Android Studio with SDK 35, Gradle 8.9 and JDK 17, or from companion/android run installed Gradle:

    gradle :app:assembleDebug

A debug APK build is not a real-device validation or an installation. For a dependency-free local SDK-only compilation fixture, use `bash build-sdk-fixture.sh` from companion/android. It creates a different local signing key and is not an upgrade APK. Run `bash test-lease.sh` for the pure-Java lease regression. On a trusted private gateway host, provision a TLS certificate with IP SAN matching its actual private IPv4 and the usual owner gateway bearer RIO_GATEWAY_TOKEN, then launch:

    python -m gateway.phone_link --workspace ./rio-workspace --tls-bind <private-ip> --tls-cert <cert.pem> --tls-key <key.pem>

The owner's local console shows a one-use separate phone setup credential (expires after 5 min) and SHA256 fingerprint of expected leaf certificate. Android app requires normal platform certificate-chain and IP-hostname validation plus an exact manually entered leaf fingerprint. Install the owner CA in device trust if needed, never disable validation or publish either port.

In a combined gateway launcher, before serve_forever:

    from gateway.phone_link import install as install_phone
    pair_token = secrets.token_urlsafe(32)
    phone_link = install_phone(server, pair_token)

Print setup credential and leaf fingerprint only to the visible owner's local console. Phone scoped credential is separate; it cannot authorize normal gateway tasks or send Agent instructions. On the Android app enter private HTTPS endpoint, fingerprint, setup token, select capabilities, then explicitly authorize Android permissions. Sync is finite (15 minutes by default, or explicit renewable opt-in for up to 6 hours subject to the Android system foreground-service limit), visible through ongoing foreground notification with STOP, no boot receiver, automatic restart, credential storage or content logs. Missing heartbeat/expiry/revoke clears gateway data. If phone music was explicitly selected, disconnect leaves its view unavailable instead of silently starting playback on another source; request a fresh, one-time setup credential with the owner-authenticated pair-code endpoint below, without restarting the gateway. No silent re-pairing after expiration or revocation.

For call control the owner enters actual physical watch BLE advertised name and confirms the matching device in the Android system chooser. No guessed association. Physical OPPO/ESP32 association and InCallService behavior are not tested; status-only is available when supported by the system.

## Gateway and native

- Phone endpoints: POST /v1/phone/pair (separate setup bearer and explicit scopes), POST /event, GET /commands, POST /claim, /result, /renew, /close, all under /v1/phone. Pair returns a scoped session bearer, 15-minute lease and absolute expiry. Only an explicitly renewable session (optional pairing field `renewable: true`) can POST an empty object to /renew before expiry; the original 6-hour cap and 25-second heartbeat requirement remain in force. The phone keeps all credentials in RAM and stops on permission loss or connection failure. No public endpoint, cross-origin or cleartext LAN.
- Watch owner bearer + current X-RIO-Session: GET /v1/phone/watch/status, POST /v1/phone/watch/request body with request_id, action, target_id, value (null except integer 0..100 media.volume), POST /v1/phone/watch/revoke with empty object. Once disconnected, the same owner authentication can POST an empty object to /v1/phone/watch/pair-code; the response contains a new one-time `pair_token` and five-minute `expires_in`. Enter it only in the owner's paired phone. A new code invalidates the old unused setup credential. A pending action expires in 30 seconds; same digest can be claimed once only.
- Native watch existing /v1/watch/snapshot notifications and music are backed by selected phone state; phone field exposes connected/call/pending status and optional bounded `link_state` / `lease_seconds`. The Phone screen distinguishes gateway offline, needing a first pairing, heartbeat loss, lease expiry and owner revocation; an available read-only link shows remaining lease time. Older gateways without this metadata still work. The owner-only status endpoint also reports renewability and remaining absolute lease. Neither the 15-minute lease nor 6-hour explicit opt-in cap is extended by status polling. Phone23 app actions 111/112 queue matching target only from a live visible page and current service sequence. Gateway host and RTOS ESP transport reuse authenticated epoch, no automatic phone-side action. A local phone owner must confirm again. Native Phone view is not a dialer or Bluetooth HFP audio service.
- Actual branch files include native shared-source edits based on V2 c7061c4; optional archive/apply_phone_native.py.txt (historical, not an active script) is for a pristine copy of that V2 only, with include/rio_phone.h already copied into it. Do not apply to already patched code or blindly override other V3 enum/source edits; merge manually if conflicts.
- iOS ANCS requires BLE accessory authorization. The Android app does not implement iOS notification or cellular-call APIs.

## Evidence and limits

Five actual localhost HTTP/TLS tests of gateway.phone_link passed; tested separate auth, selective metadata/text, revocation, media queue/approval/result, exact current call, stale state, session expiry; all phone data fixtures, no personal device or real call read. Native C++ phone_wire_smoke passed malformed-target rejection, backward compatibility, ringing, active, pending and status-only. Native src/rio_app.cpp, src/rio_apps.cpp, src/platform_host.cpp and native/rio_gateway_host.cpp passed compiler syntax checks using pinned LVGL headers. No full target link/flash, physical Android permission or media/call tests. New Android source requires actual SDK build and physical owner consent validation.

Official API references:
[NotificationListenerService](https://developer.android.com/reference/android/service/notification/NotificationListenerService),
[MediaSessionManager](https://developer.android.com/reference/android/media/session/MediaSessionManager),
[TelephonyCallback](https://developer.android.com/reference/android/telephony/TelephonyCallback.CallStateListener),
[InCallService wearable access](https://developer.android.com/reference/android/telecom/InCallService),
[Companion device pairing](https://developer.android.com/guide/topics/connectivity/companion-device-pairing),
[Call](https://developer.android.com/reference/android/telecom/Call),
[Apple ANCS](https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/).
