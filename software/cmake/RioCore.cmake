option(RIO_PLATFORM_ONLY "Build only isolated LVGL platform smoke (without UI/app)" OFF)

file(GLOB_RECURSE RIO_ASSETS CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/assets/*.c"
  "${CMAKE_SOURCE_DIR}/assets/*.cpp"
)

# Single explicit source manifest for both host and ESP32. Fail closed on
# omitted or stale sources instead of silently building different products.
set(RIO_APP_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/src/app-sources.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${RIO_APP_MANIFEST}")
file(STRINGS "${RIO_APP_MANIFEST}" RIO_APP_MANIFEST_ENTRIES REGEX "^src/")
file(GLOB_RECURSE RIO_APP_DISCOVERED RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
list(REMOVE_ITEM RIO_APP_DISCOVERED "src/platform/platform_host.cpp")
list(SORT RIO_APP_DISCOVERED)
list(SORT RIO_APP_MANIFEST_ENTRIES)
if(NOT "${RIO_APP_DISCOVERED}" STREQUAL "${RIO_APP_MANIFEST_ENTRIES}")
  message(FATAL_ERROR "Native app source manifest mismatch; add/remove the exact path in src/app-sources.txt")
endif()
set(RIO_APP_SOURCES ${RIO_APP_MANIFEST_ENTRIES})
list(FILTER RIO_APP_SOURCES INCLUDE REGEX "\.(cpp|c)$")

enable_testing()

add_library(rios_host_backend STATIC src/platform/platform_host.cpp)
target_compile_definitions(rios_host_backend PRIVATE RIO_PLATFORM_ONLY=1)
target_include_directories(rios_host_backend PUBLIC include)
target_link_libraries(rios_host_backend PUBLIC lvgl::lvgl Threads::Threads m)

add_executable(rios_platform_smoke tests/platform_smoke.cpp)
target_link_libraries(rios_platform_smoke PRIVATE rios_host_backend)
add_test(NAME platform_smoke COMMAND rios_platform_smoke "${CMAKE_BINARY_DIR}/platform-smoke.png")

if(NOT RIO_PLATFORM_ONLY)
  add_library(rios_app_core STATIC ${RIO_APP_SOURCES} ${RIO_ASSETS})
  target_include_directories(rios_app_core PUBLIC include assets src PRIVATE src/app src/apps src/ui src/services)
  target_link_libraries(rios_app_core PUBLIC lvgl::lvgl Threads::Threads m)
endif()
