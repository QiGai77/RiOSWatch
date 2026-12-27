# RiOS watch services

Real service boundary for weather, owner-submitted notifications, measured hardware state and local audio. **No credentials or live phone/account location are obtained automatically.** The module opens no listening socket and does not scan media, query GPS, read a mailbox, or discover phone notifications. It is intended to be called only behind the existing gateway bearer-token authentication and body-size limit. No third-party requests on initialization or snapshot. No audio on initialization, registration, selection, next, or previous.

## Embed in the gateway

From the repository root (standard library, Python 3.10+):

```python
from services import WatchServices, ServiceError
watch = WatchServices(workspace / 'media')  # dedicated owner-controlled media directory
# After the existing HTTP bearer token check and bounded JSON parser:
try:
    data = watch.handle(method, path, body, authenticated=True)
except ServiceError as exc:
    # Respond with exc.status and {"ok": false, "error": exc.code}
    pass
# At shutdown:
watch.close()
```

The gateway must authenticate before calling the router; `authenticated` is a trusted server-side flag, not a request body field. All integrated client routes require the gateway bearer credential and current `X-RIO-Session` header (obtain session epoch through `/v1/snapshot`); the module rejects unsigned calls to `handle`. Never expose bearer credentials or `/v1/watch/snapshot` publicly. Device identifiers and submitted messages are owner-authenticated assertions, not cryptographic attestation that a physical device measured them. Notifications remain in local memory only (at most 32), and device state expires. If clients need different roles or identities later, a gateway per principal or role-based scoped tokens are required.

## HTTP routes

Returns a JSON object; gateway may wrap success in `ok: true` and add a session envelope. All POSTs have an exact-field contract, and malformed input produces fixed error codes.

| Method/path | Body or returned value |
| --- | --- |
| GET `/v1/watch/snapshot` | `{weather, notifications, device, music}` |
| GET `/v1/watch/weather` | Current available/stale/unavailable snapshot |
| POST `/v1/watch/weather/search` | `{city}`; up to 5 candidates with coordinates, `selection_required:true` |
| POST `/v1/watch/weather/forecast` | `{latitude, longitude, label?}`; explicitly selected coordinates |
| GET `/v1/watch/notifications` | Local structured notifications |
| POST `/v1/watch/notifications/push` | `{id, app, title, body}` |
| POST `/v1/watch/notifications/read` | `{id}`; owner acknowledgment |
| GET `/v1/watch/device` | Typed current device reports |
| POST `/v1/watch/device/report` | `{device_id, observed_at, values}`; UNIX seconds and typed measured fields |
| GET `/v1/watch/music` | Explicit local playlist and current player state |
| POST `/v1/watch/music/add` | `{id, name, title?, artist?}`; single WAV basename the owner intentionally staged |
| POST `/v1/watch/music/control` | `{action:"select",id}`, `{action:"volume",volume}`, or `{action:"play"|"pause"|"resume"|"stop"|"next"|"previous"}` |

There is no route for arbitrary URL, shell command, path or phone-control action. GET operations never initiate location/weather requests. `next` and `previous` select a track but do not initiate playback; `play` is always explicit.

### Weather

Source: [Open-Meteo Forecast API](https://open-meteo.com/en/docs), [Geocoding API](https://open-meteo.com/en/docs/geocoding-api). Weather model data is attributed to **Open-Meteo, CC BY 4.0**; location names are attributed to Open-Meteo / GeoNames. Free public endpoint intended for non-commercial personal use; review provider usage terms before deployment for commerce. Only the selected city text or coordinates are sent to fixed official HTTPS hosts (not notification/account data). No automatic IP-geolocation, guessed city or location fallback, redirects, proxy environment, API key, or paid endpoint. Six requests/minute/process. User chooses the correct search candidate rather than blindly accepting the first result.

```json
{
  "status": "available",
  "source": "Open-Meteo",
  "attribution": "Open-Meteo weather model data (CC BY 4.0)",
  "location": "Selected coordinates",
  "timezone": "Etc/UTC",
  "fetched_at": 1800000000,
  "current": {"time": 1800000000, "temperature_c": 23.1, "weather_code": 2,
              "description": "Partly cloudy", "humidity_pct": 50, "wind_kmh": 10},
  "hourly": [{"time": 1800000000, "temperature_c": 23.1, "weather_code": 2}]
}
```

The numbers above are schema illustrations, never startup defaults. `time` is Unix seconds. `weather_code` is the official WMO code; description is a bounded English label, not an AI prediction. Provider response units are validated; temperature is °C, humidity %, wind km/h. Stale (>1h) and unavailable objects contain no current/hourly values. Failed refresh invalidates prior displayed weather so a new location is not mislabeled. Calls are explicit; no automatic polling or location storing.

### Notification data

`{status:"available",source:"authenticated_client_push",unread:number,items:[{id,app,title,body,received_at,read,source:"authenticated_client"}]}`. Newest-first, bounded 32. Repeated ID with identical content returns current record; same ID with different content rejects. Notifications come only from an authenticated client's explicit request. Do not label them phone/email notifications unless the client is actually a paired, authorized source. No OS permissions are automatically requested; no inbox or device scraping. Not persisted or uploaded.

### Device reports

`{status, fields:{battery_pct,charging,battery_mv,wifi_rssi_dbm,temperature_c,accel_x_g,accel_y_g,accel_z_g,noise_dbfs}}`.

Each field is `{status:"available",value,observed_at,received_at,device_id,source:"authenticated_device_report"}` or `{status:"unavailable",value:null,reason:"no_fresh_report"}`. The initial state contains **no measured values**. Reports expire after 120 seconds; old observation times and changing device identifiers within a process are rejected; restart the service to change the paired source. Partial fresh reports update only fields provided. `battery_pct`/`charging` are reported values, not estimates; accelerometer components in g support a local level calculation if all three are valid; `noise_dbfs` is digital relative level and **not an absolute sound-pressure meter**. Physical sensor sampling, paired phone and calibration are device-port responsibilities, not emulated by this service. Do not render unavailable values as zero percent, zero degrees or a fabricated health value. No health/step monitoring included.

### Music

`{status:"available"|"unavailable",source:"authorized_local_wav",state:"stopped"|"playing"|"paused"|"completed"|"unavailable",playing:boolean,position_ms:null,volume:0..100,selected:null|{id,title,artist,duration_ms},playlist:[{id,title,artist,duration_ms}]}`.

Use a private, owner-controlled `media/` directory, stage only an audio file the user supplied or is authorized to play, and explicitly register its basename. Supported initial format is uncompressed PCM WAV (1–2 channels, 8–96kHz, 0.5–600s, max 64 MiB); up to 32 registrations. No external music provider, downloads, ripping, subscription/account integration, recursive filesystem discovery, arbitrary paths, symlink media or streaming playlists. Audio hash and complete WAV frame validation are rechecked before every playback and a temporary immutable private file copy is passed on stdin. The actual backend, Linux ffplay + local PulseAudio/PipeWire (`pactl`), is optional; requires a verified non-dummy output and playback stream matching the child PID. Missing executable, audio server, device or stream returns 503, `playing:false`. Only actual selected file plays; no generated music or fabricated track titles. Stop/pause/resume control the child process; a short already-buffered tail on pause is possible. Volume change targets only the matching player sink-input, not system/global volume, and idle volume is a startup setting. Position is intentionally `null` until a backend can report actual playback position. A completed process ends playback; no automatic next-track playback. Current backend is Linux POSIX/PulseAudio only; ESP32 and phone audio require an actual device adapter and permission.

## Validation

```sh
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest -v services.test_watch_services services.test_http_watch_services
```

11 deterministic unit tests plus 2 real localhost HTTP integration tests passed (no personal data, no paid requests, no audible music): initial unknown state, authorization and route allowlist, explicit weather selection and staleness, invalid coordinates/SSRF-like extra fields, failure and rate cap, notifications and bounds, measured reports and expiry, explicit silent WAV selection, path traversal/symlink/change rejection, actual no-backend rejection, and injected playback fixture control. The HTTP tests also verify bearer authorization, wrong-session rejection, real local notifications and measurements, weather fixture through the gateway, staged silent WAV and truthful 503 playback. Injection tests demonstrate application control flow only, not real sound output. The default cloud Linux runtime returned `audio_backend_unavailable`; no sound was played.

A separate public-docs example probe using Open-Meteo's published Berlin coordinates failed with DNS name-resolution error in this cloud environment (no user location involved); endpoint contract checked against official documentation and deterministic parser fixtures. A real network response and physical audio playback remain environment-dependent acceptance tests. No hardware sensors, private phone notifications or personal audio were accessed.
