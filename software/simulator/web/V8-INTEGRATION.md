# V8 real-data integration (independent simulator)
 
## Owner-local job viewer
Run:
 
```sh
node local-dev.mjs --port 4173 --gateway-port 8765 --companion-port 8767
```
 
Open http://127.0.0.1:4173 on that same computer. Choose "真实本机任务" or Applications → Connect → Local tasks, select the running owner-authenticated Gateway or Companion and explicitly authorize a read-only session using the existing token or a new Companion pairing code. A new Companion pairing only sees that session's jobs; use the integrated Gateway for existing approved tasks. Upstream credentials stay in the local server's memory; a separate short-lived viewer token is all the browser receives. Disconnect revokes the viewer only, never cancels an actual job. No public host, cross-origin tunnel, remote execution, mutation, approval or filesystem enumeration is added. The hosted simulator does not proxy local or LAN requests and only points to owner-local instructions.

Results show actual stored task status, approved stdout/stderr, and result metadata. Attachment previews are restricted to hash-verified safe PNG/JPEG and text; other attachments download original bytes. Nothing claims the synthetic tests prove real Windows, Android, or ESP32 hardware compatibility.

## Weather
Choose a city search result or enter coordinates explicitly, then request Open-Meteo. No default city or IP/geolocation inference; if upstream fails, unavailable instead of simulated values. Same-origin fixed official endpoints only; no user keys forwarded. Current conditions and humidity/wind are displayed, no inferred forecasts.

## Optional notes and selected files
AI settings → Local memory permits manually entered notes in this browser, export/delete/clear, and one-turn explicit inclusion in the user's next real model request. Default off. Never automatically persist API keys, chats, files or audio. Memory is local to that browser profile; do not store secrets.

Imported DOCX/XLSX/PPTX files stay in browser memory and extract text, cell values/formulas or slide paragraphs. Not a visual render. Real local image/text preview works as before; PDF opens with the browser's own viewer, and full paginated Office rendering requires an explicitly authorized host converter. Original imported files remain available as local Blob downloads. Clear imported files releases the Blob URLs.

## Verification
- `python tests/local-integration.py`: real owner-local Gateway and Companion test fixtures, actual subprocess stdout, generated-file and staged PNG hashes, access controls, revocation, rejection of mutation.
- `node --test tests/worker.test.mjs tests/weather-memory.test.mjs`: HTTP contracts tested with deterministic upstream responses; 9 tests passed.
- `node tests/tasks-smoke.cjs`: simulation regression.
- `node build.mjs`: static assets generated.
- `python tests/browser-fixture.py`: opens isolated fixture on loopback only for manual local browser inspection. Test-only synthetic credential is printed in its source. Cloud browser cannot reach this isolated server (connection refused); local Chromium installation lacks executable. Actual browser/physical device validation remains outstanding.
- Public Open-Meteo Berlin documentation example probe timed out in the execution environment; no actual live weather response claimed.
