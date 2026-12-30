#pragma once
// Internal ingress contract: only the existing UI-owner thread can call these
// stateful entry points. Worker threads publish to their bounded mailboxes.
#include "rio_app_internal.h"
namespace rio_app_detail {
// A rejected or malformed snapshot must never consume its sequence number.
// Authentication and monotonic freshness are independent of per-domain validation.
inline bool remote_newer_sequence(uint32_t epoch, uint32_t sequence, uint32_t last) {
    return scoped(epoch) && sequence != 0 && sequence > last;
}
}
