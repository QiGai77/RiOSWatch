#pragma once
#include <string>
#include <memory>
class RioMiniHost {struct Impl;std::unique_ptr<Impl> impl;public:RioMiniHost(std::string pubkey_path,std::string store_path);~RioMiniHost();bool valid()const;bool offer(const std::string& path);};
