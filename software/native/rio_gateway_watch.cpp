// Read-only optional services and scoped ID projection. Malformed optional
// providers fail unavailable; main task/approval admission stays independent.
#include "rio_gateway_watch.h"
#include "rio_chat_text.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
namespace rio_gateway_host_detail {
    uint32_t WatchProjection::watch_id(std::map<std::string,uint32_t>& ids,const std::string& key){
      if(key.empty()||key.size()>64)return 0;
      for(unsigned char c:key)if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||c==':'))return 0;
      auto at=ids.find(key);if(at!=ids.end())return at->second;
      if(next_watch_id==UINT32_MAX)return 0;
      return ids[key]=++next_watch_id;
    }
    std::string WatchProjection::remote_watch_id(const std::map<std::string,uint32_t>& ids,uint32_t id){
      for(const auto& p:ids)if(p.second==id)return p.first;return {};
    }
    void WatchProjection::prune_watch_ids(const RioWatchServices& w){
      for(auto it=notice_ids.begin();it!=notice_ids.end();){bool visible=false;
        for(unsigned n=0;n<w.notification_count;++n)visible|=w.notifications[n].id==it->second;
        if(visible)++it;else it=notice_ids.erase(it);}
      for(auto it=track_ids.begin();it!=track_ids.end();){bool visible=w.music_selected_valid&&w.music_selected.id==it->second;
        for(unsigned n=0;n<w.playlist_count;++n)visible|=w.playlist[n].id==it->second;
        if(visible)++it;else it=track_ids.erase(it);}
    }
    RioWatchServices WatchProjection::watch_data(const json& j){
      RioWatchServices w{};w.music_position_ms=-1;w.music_volume=255;
      auto status=[](const json& v){auto s=v.value("status",std::string());return s=="available"?RIO_DATA_AVAILABLE:s=="stale"?RIO_DATA_STALE:RIO_DATA_UNAVAILABLE;};
      auto field=[&](const json& f,const char* key){RioServiceNumber n{};if(!f.contains(key))return n;auto& v=f.at(key);n.status=status(v);
        if(n.status==RIO_DATA_AVAILABLE){if(v.at("value").is_boolean())n.value=v.at("value").get<bool>()?1:0;
          else if(v.at("value").is_number()){n.value=v.at("value").get<float>();if(!std::isfinite(n.value))n.status=RIO_DATA_UNAVAILABLE;}
          else n.status=RIO_DATA_UNAVAILABLE;}return n;};
      auto copy=[](auto& dest,const json& v){if(!v.is_string())return;const auto& t=v.get_ref<const std::string&>();
        if(t.find('\0')!=std::string::npos)return;
        rio_chat_text::copy(dest,sizeof dest,t.c_str(),true,true);};
      try{
        try{
          auto& u=j.at("agent_ui");RioAgentOverview a{};a.available=u.value("available",false);a.provider_ready=u.value("provider_ready",false);a.provider_calls=u32(u.at("provider_calls"));a.local_calls=u32(u.at("local_calls"));a.token_reports=u32(u.at("token_reports"));a.reported_tokens=u32(u.at("reported_tokens"));a.last_provider_ms=u32(u.at("last_provider_ms"));a.readonly_auto_count=u32(u.at("readonly_auto_count"));copy(a.model,u.at("model"));copy(a.voice,u.at("voice"));
          if(j.contains("_local_gateway_latency_ms")){a.gateway_latency_ms=u32(j.at("_local_gateway_latency_ms"));a.latency_valid=a.gateway_latency_ms<=600000;}
          auto& mem=u.at("memory");a.memory_available=mem.value("available",false);if(a.memory_available){a.memory_count=u32(mem.at("count"));for(auto& item:mem.at("items")){if(a.memory_rows>=RIO_AGENT_MEMORY_ROWS)break;auto&r=a.memory[a.memory_rows++];copy(r.key,item.at("key"));copy(r.kind,item.at("kind"));}}
          for(auto& item:u.at("schedules")){if(a.schedule_rows>=RIO_AGENT_SCHEDULE_ROWS)break;auto&r=a.schedules[a.schedule_rows++];copy(r.title,item.at("title"));copy(r.kind,item.at("kind"));r.enabled=item.at("enabled").get<bool>();r.due=item.at("due").get<int64_t>();}
          if(u.contains("quiet")){auto&q=u.at("quiet");int st=q.at("start_min").get<int>(),en=q.at("end_min").get<int>(),tz=q.at("utc_offset_min").get<int>();if(st>=0&&st<1440&&en>=0&&en<1440&&tz>=-840&&tz<=840){a.quiet_available=true;a.quiet_enabled=q.at("enabled").get<bool>();a.quiet_start=st;a.quiet_end=en;a.quiet_offset=tz;}}
          w.agent=a;
        }catch(const std::exception&){}
        const auto& weather=j.at("weather");w.weather.status=status(weather);
        if(weather.contains("location"))copy(w.weather.location,weather.at("location"));
        if(w.weather.status==RIO_DATA_AVAILABLE){auto& c=weather.at("current");w.weather.temperature_c=c.at("temperature_c").get<float>();w.weather.weather_code=c.at("weather_code").get<int16_t>();if(c.contains("description"))copy(w.weather.description,c.at("description"));}
        if(w.weather.status==RIO_DATA_AVAILABLE){try{
          if(weather.contains("utc_offset_minutes")&&weather.at("utc_offset_minutes").is_number_integer()){int n=weather.at("utc_offset_minutes").get<int>();if(n>=-840&&n<=840){w.weather.local_offset_minutes=int16_t(n);w.weather.offset_valid=true;}}
          if(weather.contains("hourly")&&weather.at("hourly").is_array())for(const auto& q:weather.at("hourly")){if(w.weather.hourly_count>=RIO_WEATHER_HOURS)break;RioWeatherHour h{};h.utc_seconds=q.at("time").get<int64_t>();h.temperature_c=q.at("temperature_c").get<float>();h.weather_code=q.at("weather_code").get<int16_t>();if(h.utc_seconds<1577836800LL||h.utc_seconds>4102444800LL||!std::isfinite(h.temperature_c)||h.temperature_c<-100||h.temperature_c>100||(w.weather.hourly_count&&h.utc_seconds<=w.weather.hourly[w.weather.hourly_count-1].utc_seconds))continue;w.weather.hourly[w.weather.hourly_count++]=h;}
          if(weather.contains("sunrise_at")&&weather.contains("sunset_at")){auto a=weather.at("sunrise_at").get<int64_t>(),b=weather.at("sunset_at").get<int64_t>();if(a>=1577836800LL&&b>a&&b<=4102444800LL){w.weather.sunrise_at=a;w.weather.sunset_at=b;}}
        }catch(const std::exception&){w.weather.hourly_count=0;w.weather.sunrise_at=w.weather.sunset_at=0;}}

        try{
         const auto& notice=j.at("notifications");w.notifications_status=status(notice);w.unread=uint16_t(std::min<uint32_t>(u32(notice.at("unread")),UINT16_MAX));
         for(const auto& item:notice.at("items")){
          if(w.notification_count>=RIO_MAX_NOTIFICATIONS)break;
          try{
           RioNotification n{};n.read=item.at("read").get<bool>();copy(n.app,item.at("app"));copy(n.title,item.at("title"));copy(n.body,item.at("body"));
           if(!n.title[0])continue;
           if(item.at("received_at").is_string())copy(n.received_at,item.at("received_at"));else if(item.at("received_at").is_number())copy(n.received_at,json(std::to_string(item.at("received_at").get<int64_t>())));
           const auto raw_id=item.at("id").get<std::string>();
           if(item.value("source",std::string())=="personal_reminder")(void)rio_offline_notice_key(raw_id.c_str(),n.offline_key);
           n.id=watch_id(notice_ids,raw_id);if(!n.id)continue;n.wake_identity=rio_notice_wake_identity(raw_id.c_str());
           bool duplicate=false;for(unsigned k=0;k<w.notification_count;++k)duplicate|=w.notifications[k].id==n.id;
           if(!duplicate)w.notifications[w.notification_count++]=n;
          }catch(const std::exception&){}
         }
         unsigned unread=0;for(unsigned k=0;k<w.notification_count;++k)if(!w.notifications[k].read)++unread;
         if(unread>w.unread)throw std::runtime_error("invalid unread count");
        }catch(const std::exception&){w.notifications_status=RIO_DATA_UNAVAILABLE;w.unread=0;w.notification_count=0;std::memset(w.notifications,0,sizeof w.notifications);}
        try{
          RioOfflinePlan plan{};const auto& x=j.at("offline_cues");const auto& rows=x.at("items");
          bool ok=x.value("status",std::string())=="available"&&x.at("issued_at").is_number_integer()&&x.at("valid_until").is_number_integer()&&rows.is_array()&&rows.size()<=RIO_MAX_OFFLINE_CUES;
          if(ok){plan.issued_at=x.at("issued_at").get<int64_t>();plan.valid_until=x.at("valid_until").get<int64_t>();
            for(const auto& row:rows){const auto key=row.at("key").get<std::string>();
              if(key.size()!=32||key.find('\0')!=std::string::npos||!row.at("due_at").is_number_integer()){ok=false;break;}
              auto& cue=plan.items[plan.count++];std::memcpy(cue.key,key.c_str(),33);cue.due_at=row.at("due_at").get<int64_t>();
            }}
          plan.available=ok;if(rio_offline_plan_valid(&plan))w.offline_cues=plan;
        }catch(const std::exception&){}
        if(j.contains("calendar")){
          const auto& calendar=j.at("calendar");w.calendar_status=status(calendar);
          if(w.calendar_status==RIO_DATA_AVAILABLE)for(const auto& item:calendar.at("events")){
            if(w.calendar_count>=RIO_MAX_EVENTS)break;auto& ev=w.calendar[w.calendar_count++];
            copy(ev.title,item.at("title"));ev.starts_at=item.at("starts_at").get<int64_t>();ev.ends_at=item.at("ends_at").get<int64_t>();
          }
        }
        if(j.contains("phone")){
          try{const auto& p=j.at("phone");const auto& c=p.at("call");auto state=c.at("state").get<std::string>();
            w.phone.connected=p.at("connected").get<bool>();w.phone.pending=p.at("pending").get<bool>();w.phone.control=c.at("control").get<bool>();
            if(!rio_phone_state_parse(state.c_str(),&w.phone.state))throw std::runtime_error("phone state");
            if(!c.at("id").is_null()){auto target=c.at("id").get<std::string>();if(target.size()>64||target.find('\0')!=std::string::npos)throw std::runtime_error("phone ID");copy(w.phone.target_id,c.at("id"));}
            if(p.contains("link_state")||p.contains("lease_seconds")){
              auto link=p.at("link_state").get<std::string>();auto secs=u32(p.at("lease_seconds"));
              if(link.find('\0')!=std::string::npos||!rio_phone_link_parse(link.c_str(),&w.phone.link_state)||secs>900)throw std::runtime_error("phone lease");
              w.phone.lease_seconds=uint16_t(secs);
            }
            if(!rio_phone_status_valid(&w.phone))w.phone={};
          }catch(const std::exception&){w.phone={};}
        }
        if(j.contains("connectors")&&j.at("connectors").is_object()){
          const auto& cs=j.at("connectors");
          for(unsigned i=0;i<RIO_CONNECTOR_COUNT;++i){
            try{auto state=cs.at(rio_connector_key(i)).get<std::string>();
              if(state.find('\0')==std::string::npos)rio_connector_parse(state.c_str(),&w.connectors[i]);
            }catch(const std::exception&){} // Malformed optional status remains unknown.
          }
        }
        if(j.contains("skills")){
          try{const auto& v=j.at("skills");RioSkillsSummary skills{};
            auto state=v.at("state").get<std::string>();const auto& names=v.at("aliases");
            if(state.find('\0')!=std::string::npos||!rio_skills_state_parse(state.c_str(),&skills.state)||!names.is_array()||names.size()>RIO_MAX_SKILLS)throw std::runtime_error("skills");
            skills.truncated=v.at("truncated").get<bool>();
            for(const auto& item:names){auto alias=item.get<std::string>();if(alias.size()>24||alias.find('\0')!=std::string::npos||!rio_skill_alias_valid(alias.c_str()))throw std::runtime_error("skill alias");copy(skills.aliases[skills.count++],item);}
            if(rio_skills_valid(&skills))w.skills=skills;
          }catch(const std::exception&){w.skills={};}
        }
        if(j.contains("automations")){
          try{const auto& v=j.at("automations");RioAutomationSummary x{};
            if(v.at("status").get<std::string>()=="available"){
              auto schedules=u32(v.at("schedules")),hooks=u32(v.at("hooks")),pending=u32(v.at("pending"));
              auto next=v.at("next_in_s").is_null()?-1LL:int64_t(u32(v.at("next_in_s")));
              if(schedules>16||hooks>16||pending>128||next>INT32_MAX)throw std::runtime_error("automation summary");
              x.available=true;x.schedules=uint8_t(schedules);x.hooks=uint8_t(hooks);x.pending=uint8_t(pending);x.next_in_s=int32_t(next);
              if(rio_automation_valid(&x))w.automations=x;
            }
          }catch(const std::exception&){w.automations={};}
        }
        const auto& f=j.at("device").at("fields");w.battery_pct=field(f,"battery_pct");w.charging=field(f,"charging");
        w.accel_x_g=field(f,"accel_x_g");w.accel_y_g=field(f,"accel_y_g");w.accel_z_g=field(f,"accel_z_g");w.noise_dbfs=field(f,"noise_dbfs");
        const auto& music=j.at("music");w.music_status=status(music);w.music_playing=music.at("playing").get<bool>();
        auto vol=u32(music.at("volume"));if(vol<=100)w.music_volume=uint8_t(vol);
        auto track=[&](const json& item,RioTrack& t){t.id=watch_id(track_ids,item.at("id").get<std::string>());if(!t.id)return false;t.duration_ms=u32(item.at("duration_ms"));copy(t.title,item.at("title"));copy(t.artist,item.at("artist"));return true;};
        if(!music.at("selected").is_null())w.music_selected_valid=track(music.at("selected"),w.music_selected);
        for(auto& t:music.at("playlist")){if(w.playlist_count>=RIO_MAX_TRACKS)break;if(track(t,w.playlist[w.playlist_count]))++w.playlist_count;}
        if(music.at("position_ms").is_number_integer())w.music_position_ms=music.at("position_ms").get<int64_t>();
      }catch(const std::exception&){w=RioWatchServices{};w.music_position_ms=-1;w.music_volume=255;}
      return w;
    }
}
