#pragma once
// Core-only access to the single UI owner. Event domains use explicit references.
#include "rio_app_state.h"
namespace rio_app_detail {
extern AppState app_state;
}
