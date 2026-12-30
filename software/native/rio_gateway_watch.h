#pragma once
// Optional watch-service projection. All methods run on the UI owner while
// consuming authenticated snapshots; workers never touch these identity maps.
// Track/notice IDs are monotonic within a session; explicit reset is epoch-bound.
#include "rio_gateway_snapshot.h"
#include <map>
namespace rio_gateway_host_detail {
class WatchProjection {
public:
    RioWatchServices watch_data(const json& j);
    void prune_watch_ids(const RioWatchServices& w);
    std::string notice_id(uint32_t id) const { return remote_watch_id(notice_ids, id); }
    std::string track_id(uint32_t id) const { return remote_watch_id(track_ids, id); }
    void clear_mappings() { notice_ids.clear(); track_ids.clear(); }
    void reset() { clear_mappings(); next_watch_id = 0; }
private:
    uint32_t next_watch_id = 0;
    std::map<std::string,uint32_t> notice_ids,track_ids;
    uint32_t watch_id(std::map<std::string,uint32_t>& ids,const std::string& key);
    static std::string remote_watch_id(const std::map<std::string,uint32_t>& ids,uint32_t id);
};
}
