#pragma once
// Host-only HTTP client. The owner provides a prevalidated local endpoint,
// token, optional cancellation flag and limits. Each request owns its handles.
// No retry, no redirects and no proxy; response framing is bounded and strict.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <nlohmann/json.hpp>
namespace rio_gateway_host_detail {
using json = nlohmann::json;
struct Reply { long status=0; bool transport_unavailable=false; std::string body,width,height,sha,content_type,epoch,task,attachment,page,pages,zoom,x,y;
 std::optional<size_t> declared_length;bool chunked=false;std::set<std::string> critical_headers;
};
bool trusted_loopback(const std::string& s);
bool media_is(const Reply& r, const char* type);
std::string sha256_hex(const std::string& s);
void http_initialize();
void http_cleanup();
Reply http_request(const std::string& base, const std::string& token, const std::string& path,
                   const json* data, uint32_t epoch, long timeout, std::atomic<bool>* cancelled);
}
