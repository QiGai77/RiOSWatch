#pragma once
// Shared task-kind vocabulary for Host and MCU snapshot decoders. Keep the
// transport parsers separate; this mapping is pure, allocation-free and uses
// a previously validated NUL-terminated wire field. Unknown future kinds use
// the generic UI icon without changing task identity or permissions.
#include "rio_ui.h"
#include <string.h>
namespace rio_task_wire {
inline RioTaskKind kind(const char* value) {
    if (!strcmp(value, "files") || !strcmp(value, "generate") || !strcmp(value, "hash"))
        return RIO_KIND_FILE;
    if (!strcmp(value, "computer")) return RIO_KIND_COMPUTER;
    if (!strcmp(value, "phone")) return RIO_KIND_PHONE;
    if (!strcmp(value, "code")) return RIO_KIND_CODE;
    if (!strcmp(value, "document")) return RIO_KIND_PDF;
    return RIO_KIND_GENERAL;
}
}
