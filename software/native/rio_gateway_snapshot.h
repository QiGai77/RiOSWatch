#pragma once
// Host-only authenticated snapshot wire contract. No UI, network, credentials
// or mutable session state; decode either returns a complete typed value or throws.
#include "rio_app.h"
#include <nlohmann/json.hpp>
#include <cstring>
#include <optional>
#include <string>
#include <vector>
namespace rio_gateway_host_detail {
using json = nlohmann::json;
template<size_t N> bool text_field(char (&dst)[N],const json& v){
    if(!v.is_string()) return false;
    const auto& s=v.get_ref<const std::string&>();
    if(s.size()>=N)return false;
    // Snapshot fields are single-line wire text, matching the ESP32 decoder.
    for(unsigned char c:s)if(c<32||c==127)return false;
    std::memcpy(dst,s.data(),s.size());dst[s.size()]=0;return true;
}
uint32_t u32(const json& v);
struct ProposalWire { RioApproval model{};std::string digest; };
struct Snap {
    uint32_t epoch=0,seq=0;
    std::vector<RioTask> tasks;
    std::vector<RioAttachment> attachments;
    json watch;std::optional<ProposalWire> proposal;
};
json parse_snapshot_json(const std::string& raw);
Snap decode(const json& j);
}
