option(RIO_PLATFORM_ONLY "Build only isolated LVGL platform smoke (without UI/app)" OFF)

file(GLOB_RECURSE RIO_ASSETS CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/assets/*.c"
  "${CMAKE_SOURCE_DIR}/assets/*.cpp"
)

# Keep product sources explicit so new modules receive an intentional build target.
set(RIO_APP_SOURCES
  src/rio_agent_settings_visual.cpp
  src/rio_app.cpp
  src/rio_apps.cpp
  src/rio_chat.cpp
  src/rio_documents.cpp
  src/rio_fitness.cpp
  src/rio_fitness_ui.cpp
  src/rio_home.cpp
  src/rio_local_music.cpp
  src/rio_miniapp_core.cpp
  src/rio_miniapps.cpp
  src/rio_onboarding_visual.cpp
  src/rio_smart_island.cpp
  src/rio_svg_bridge.cpp
  src/rio_svg_live_apps.cpp
  src/rio_svg_native.cpp
  src/rio_task_island.cpp
  src/rio_tasks.cpp
)

enable_testing()

add_library(rios_host_backend STATIC src/platform_host.cpp)
target_compile_definitions(rios_host_backend PRIVATE RIO_PLATFORM_ONLY=1)
target_include_directories(rios_host_backend PUBLIC include)
target_link_libraries(rios_host_backend PUBLIC lvgl::lvgl Threads::Threads m)

add_executable(rios_platform_smoke tests/platform_smoke.cpp)
target_link_libraries(rios_platform_smoke PRIVATE rios_host_backend)
add_test(NAME platform_smoke COMMAND rios_platform_smoke "${CMAKE_BINARY_DIR}/platform-smoke.png")

if(NOT RIO_PLATFORM_ONLY)
  add_library(rios_app_core STATIC ${RIO_APP_SOURCES} ${RIO_ASSETS})
  target_include_directories(rios_app_core PUBLIC include assets src)
  target_link_libraries(rios_app_core PUBLIC lvgl::lvgl Threads::Threads m)
endif()
