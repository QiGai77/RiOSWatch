#pragma once
// Single versioned route vocabulary for native host and ESP32 transports.
// Separate bounded decoders and platform-dependent transport remain intentional.
namespace rio_gateway_routes {
inline constexpr char actions[] = "/v1/actions";
inline constexpr char phone_request[] = "/v1/phone/watch/request";
inline constexpr char plan[] = "/v1/plan";
inline constexpr char plan_cancel[] = "/v1/plan/cancel";
inline constexpr char proposal_prefix[] = "/v1/proposals/";
inline constexpr char snapshot[] = "/v1/snapshot";
inline constexpr char task_prefix[] = "/v1/tasks/";
inline constexpr char watch_action[] = "/v1/watch/action";
inline constexpr char music_control[] = "/v1/watch/music/control";
inline constexpr char notification_read[] = "/v1/watch/notifications/read";
inline constexpr char watch_profile[] = "/v1/watch/profile";
inline constexpr char watch_snapshot[] = "/v1/watch/snapshot";
inline constexpr char weather_refresh[] = "/v1/watch/weather/refresh";
inline constexpr char attachments_segment[] = "/attachments/";
inline constexpr char preview_suffix[] = "/preview";
inline constexpr char decision_suffix[] = "/decision";
} // namespace rio_gateway_routes
