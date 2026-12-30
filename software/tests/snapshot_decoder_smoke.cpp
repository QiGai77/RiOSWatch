// Same actual wire bytes through the two independent production decoders.
// No UI, network or board access needed for this contract regression.
#include "rio_gateway_snapshot.h"
#include "../device/rtos/firmware/rio_wire.h"
#include <cstdio>
#include <string>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static std::string snapshot(const char* progress, const char* kind = "files", const char* title = "Fixture") {
    return std::string(R"({"session_epoch":77,"seq":1,"service":"online","tasks":[{"id":7,"state":"running","kind":")")
        + kind + R"(","progress":)" + progress + R"(,"title":")" + title
        + R"(","subtitle":"","shots":0,"files":0,"can_resume":false,"can_stop":true}],"attachments":[],"proposal":null})";
}

static bool host_decode(const std::string& wire, rio_gateway_host_detail::Snap& out) {
    try {
        out = rio_gateway_host_detail::decode(rio_gateway_host_detail::parse_snapshot_json(wire));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
static bool mcu_decode(const std::string& wire, rio_wire::Snap& out) {
    rio_wire::Parser parser(wire.data(), wire.size());
    return parser.snapshot(out);
}

int main() {
    rio_gateway_host_detail::Snap host;
    rio_wire::Snap mcu{};
    for (const char* valid : {"-1", "0", "20", "100"}) {
        auto wire = snapshot(valid);
        CHECK(host_decode(wire, host) && mcu_decode(wire, mcu));
        CHECK(host.tasks.size() == 1 && mcu.count == 1 && host.tasks[0].progress == mcu.tasks[0].progress);
    }
    for (const char* invalid : {"20.5", "20.0", "2e1", "true", "\"20\"", "-2", "101", "4294967316", "-4294967276", "18446744073709551615"}) {
        auto wire = snapshot(invalid);
        CHECK(!host_decode(wire, host) && !mcu_decode(wire, mcu));
    }
    for (const auto& expected : {std::pair<const char*,RioTaskKind>{"files", RIO_KIND_FILE}, {"computer", RIO_KIND_COMPUTER}, {"phone", RIO_KIND_PHONE}, {"code", RIO_KIND_CODE}, {"document", RIO_KIND_PDF}, {"unknown", RIO_KIND_GENERAL}}) {
        auto wire = snapshot("20", expected.first);
        CHECK(host_decode(wire, host) && mcu_decode(wire, mcu));
        CHECK(host.tasks[0].kind == expected.second && mcu.tasks[0].kind == expected.second);
    }
    const auto empty = snapshot("20", "files", "");
    CHECK(!host_decode(empty, host) && !mcu_decode(empty, mcu));
    std::puts("PASS Host/MCU production decoder parity: numeric bounds, task kind and required title");
    return 0;
}
