// Agent and external service summaries. Render the gateway-provided availability and metadata; never infer capability from missing data.
// UI owner only; the model is read-only.
#include "rio_apps_refresh_domains.h"

namespace rio_apps_detail {
void refresh_agent(AppView *a, const RioModel *m) {
    char buf[80];
    switch (a->app) {
    case RIO_APP_WEATHER: {
        const auto &w = m->watch_services.weather;
        control_enabled(a->utility[0], m->online && !m->demo);
        if (w.status == RIO_DATA_UNAVAILABLE || (w.status == RIO_DATA_STALE && !w.location[0])) {
            numeral(a->primary, "--");
            text(a->secondary, w.status == RIO_DATA_STALE ? "Weather stale" : "No weather data");
            text(a->detail, w.status == RIO_DATA_STALE ? "Needs refresh" : "Connect a provider");
            text(a->service_status, w.status == RIO_DATA_STALE ? "Open-Meteo" : "");
        } else {
            std::snprintf(buf, sizeof buf, "%.1f", double(w.temperature_c));
            numeral(a->primary, buf);
            text(a->secondary, w.location);
            text(a->detail, w.description[0] ? w.description : "Temperature in Celsius");
            text(a->service_status,
                 w.status == RIO_DATA_STALE ? "Open-Meteo • stale • °C" : "Open-Meteo • °C");
        }
        break;
    }
    case RIO_APP_AUTOMATIONS: {
        const auto &x = m->watch_services.automations;
        const bool live = m->online && !m->demo && m->watch_services_seq && rio_automation_valid(&x);
        if (live) {
            std::snprintf(buf, sizeof buf, "%u", unsigned(x.schedules));
            text(a->primary, buf);
            std::snprintf(buf, sizeof buf, "%u", unsigned(x.hooks));
            text(a->utility[0], buf);
            if (x.next_in_s < 0)
                text(a->detail, "No upcoming schedule");
            else if (x.next_in_s < 60)
                text(a->detail, "Next: under 1 min");
            else if (x.next_in_s < 3600) {
                std::snprintf(buf, sizeof buf, "Next: %u min", unsigned(x.next_in_s / 60));
                text(a->detail, buf);
            } else if (x.next_in_s < 86400) {
                std::snprintf(buf, sizeof buf, "Next: %uh %um", unsigned(x.next_in_s / 3600),
                              unsigned(x.next_in_s / 60 % 60));
                text(a->detail, buf);
            } else {
                std::snprintf(buf, sizeof buf, "Next: %u days", unsigned(x.next_in_s / 86400));
                text(a->detail, buf);
            }
            std::snprintf(buf, sizeof buf, "%u pending jobs", unsigned(x.pending));
            text(a->service_status, buf);
        } else {
            text(a->primary, "--");
            text(a->utility[0], "--");
            text(a->detail, "Automations unavailable");
            text(a->service_status, "Reconnect gateway");
        }
        break;
    }
    case RIO_APP_SKILLS: {
        const bool live = m->online && !m->demo && m->watch_services_seq;
        const auto &s = m->watch_services.skills;
        if (!live)
            text(a->service_status, "Gateway offline");
        else if (s.state == RIO_SKILLS_NOT_CONFIGURED)
            text(a->service_status, "Configure skills on PC");
        else if (s.state != RIO_SKILLS_CONFIGURED)
            text(a->service_status, "Skills unavailable");
        else {
            std::snprintf(buf, sizeof buf, "%u%s selected skills", unsigned(s.count), s.truncated ? "+" : "");
            text(a->service_status, buf);
        }
        for (unsigned i = 0; i < RIO_MAX_SKILLS; ++i) {
            const bool show = live && s.state == RIO_SKILLS_CONFIGURED && i < s.count;
            if (show) {
                lv_obj_remove_flag(a->service_rows[i], LV_OBJ_FLAG_HIDDEN);
                text(a->service_titles[i], s.aliases[i]);
            } else
                lv_obj_add_flag(a->service_rows[i], LV_OBJ_FLAG_HIDDEN);
        }
        text(a->detail, live && s.state == RIO_SKILLS_CONFIGURED
                            ? (s.truncated ? "More on PC. Say: skill name" : "Say: skill name + task")
                            : "");
        control_enabled(a->service_controls[0], live && s.state == RIO_SKILLS_CONFIGURED && s.count > 0);
        break;
    }
    case RIO_APP_CONNECTORS: {
        const bool live = m->online && !m->demo && m->watch_services_seq;
        const char *states[] = {"Unknown",     "Unavailable", "Not configured",
                                "Not checked", "Connected",   "Reauthorize"};
        for (unsigned i = 0; i < RIO_CONNECTOR_COUNT; ++i) {
            unsigned c = unsigned(m->watch_services.connectors[i]);
            if (c > RIO_CONNECTOR_REAUTHORIZE)
                c = RIO_CONNECTOR_UNKNOWN;
            text(a->service_meta[i], !live ? "Offline" : states[c]);
            if (a->service_meta[i])
                lv_obj_set_style_text_color(a->service_meta[i],
                                            rio_theme::color(live && c == RIO_CONNECTOR_VERIFIED ? GREEN
                                                             : live && (c == RIO_CONNECTOR_UNVERIFIED ||
                                                                        c == RIO_CONNECTOR_REAUTHORIZE)
                                                                 ? YELLOW
                                                                 : MUTED),
                                            0);
        }
        text(a->service_status, live ? "Owner-approved. Setup on PC" : "Reconnect the gateway");
        control_enabled(a->service_controls[0], live);
        break;
    }
    default:
        break;
    }
}
}
