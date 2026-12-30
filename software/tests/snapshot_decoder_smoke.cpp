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
    // The MCU refuses invalid attachment identities and over-budget downloads.
    // The desktop/native simulator must enforce the same contract.
    auto attachment_wire = [&](const char* name, const char* size) {
        auto wire = snapshot("20");
        const std::string item = std::string(R"([{"id":7,"task_id":7,"is_image":false,"name":")")
            + name + R"(","size":)" + size + "}]";
        wire.replace(wire.find("[]"), 2, item);
        return wire;
    };
    CHECK(host_decode(attachment_wire("fixture.txt", "8388608"), host)
          && mcu_decode(attachment_wire("fixture.txt", "8388608"), mcu));
    for (const auto& invalid : {attachment_wire("", "1"), attachment_wire("fixture.txt", "8388609")}) {
        CHECK(!host_decode(invalid, host) && !mcu_decode(invalid, mcu));
    }

    auto proposal_wire = [&](const char* action, const char* scope, const char* ttl) {
        auto wire = snapshot("20");
        const std::string item = std::string(R"({"id":2,"session_epoch":77,"state":"pending","action":")")
            + action + R"(","scope":")" + scope + R"(","digest":")" + std::string(64, 'a')
            + R"(","expires_in_ms":)" + ttl + "}";
        wire.replace(wire.rfind("null"), 4, item);
        return wire;
    };
    CHECK(host_decode(proposal_wire("hash", "fixture.txt", "12"), host)
          && mcu_decode(proposal_wire("hash", "fixture.txt", "12"), mcu));
    CHECK(host.proposal.has_value() && mcu.has_proposal);
    // A pending server proposal can round down to zero milliseconds right
    // before expiry. Drop the approval, not the entire authenticated snapshot.
    CHECK(host_decode(proposal_wire("hash", "fixture.txt", "0"), host)
          && mcu_decode(proposal_wire("hash", "fixture.txt", "0"), mcu));
    CHECK(!host.proposal.has_value() && !mcu.has_proposal);
    CHECK(host.tasks.size()==1 && mcu.count==1);
    for (const auto& invalid : {proposal_wire("", "fixture.txt", "12"), proposal_wire("hash", "", "12")}) {
        CHECK(!host_decode(invalid, host) && !mcu_decode(invalid, mcu));
    }
    for (const char* invalid : {R"(bad\ntitle)", R"(bad\u007ftitle)"}) {
        auto wire = snapshot("20", "files", invalid);
        CHECK(!host_decode(wire, host) && !mcu_decode(wire, mcu));
    }
    std::puts("PASS Host/MCU production decoder parity: task, attachment and approval bounds");
    return 0;
}
