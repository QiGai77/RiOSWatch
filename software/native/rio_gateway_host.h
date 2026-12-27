#pragma once
#include "rio_app.h"
#include <memory>
#include <string>

// Optional host-only transport. Worker never calls LVGL or mutates the app.
// The UI thread calls pump(); sync() is reserved for CLI integration tests.
class RioGatewayHost {
public:
    RioGatewayHost(std::string endpoint, std::string token);
    ~RioGatewayHost();
    RioGatewayHost(const RioGatewayHost&) = delete;
    RioGatewayHost& operator=(const RioGatewayHost&) = delete;
    void pump();
    bool sync(unsigned timeout_ms = 3000);
    bool chat(std::string text);
    bool chat_sync(unsigned timeout_ms = 25000);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool start_chat(std::string text);
    static void enqueue(RioAction action, uint32_t value, void* ctx);
};
