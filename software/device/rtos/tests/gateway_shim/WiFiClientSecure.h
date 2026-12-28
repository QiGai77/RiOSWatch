#pragma once
class WiFiClientSecure {
 bool is_connected = false;
public:
 void setCACert(const char*) {}
 void setHandshakeTimeout(unsigned) {}
 bool connected() const { return is_connected; }
 void set_connected(bool v) { is_connected = v; }
 void stop() { is_connected = false; }
};
