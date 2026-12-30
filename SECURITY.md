# Security Policy

## Security Model

RiOS Watch is designed around **fail-closed, owner-authorized execution**:

- **No secrets in firmware or repository**: Model API keys, OAuth credentials, and gateway tokens must never be committed to Git or baked into public firmware images. Private Waveshare NVS images generated via `provision_waveshare.py` are not encrypted at rest by default and must stay local (`0600`).
- **Immutable approval digests**: Every agent tool proposal is bound to an immutable SHA-256 digest (`approval_fsm.py`). Write operations, terminal commands, GUI actions, and file generation are barred from read-only auto-approval.
- **Loopback by default**: The Python gateway listens on `127.0.0.1` by default. Private LAN TLS (`serve_tls`) requires an explicit private/loopback IPv4 bind, TLS 1.2+, certificate/key pair, and a 32+ character token.
- **Strict input & framing validation**: Gateway endpoints reject ambiguous `Content-Length` / `Transfer-Encoding` framing, duplicate JSON keys, non-finite numbers, and symlinks (`safe_open` / atomic `os.link` publication).
- **Hardware fail-closed**: Corrupted SPD2010 touch frames cancel the active LVGL gesture rather than synthesizing a click; uninitialized or untrusted RTC timestamps are rejected.

## Reporting a Vulnerability

If you discover a security issue in RiOS Watch, please **do not open a public issue with exploit details**.

Instead, report it privately to the maintainer (`QiGai77` / `qigai730@gmail.com`) with:
- Affected component and file path
- Steps to reproduce or minimal proof-of-concept
- Potential impact

We will acknowledge receipt and work on a fix before public disclosure.
