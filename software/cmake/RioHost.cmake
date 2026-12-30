if(NOT RIO_PLATFORM_ONLY)
  add_executable(rios_watch src/platform/platform_host.cpp)
  target_compile_definitions(rios_watch PRIVATE RIO_SVG_DEFAULT_PATH="${CMAKE_SOURCE_DIR}/assets/svg_design/rio_svg_assets.bin")
  target_link_libraries(rios_watch PRIVATE rios_app_core)

  option(RIO_ENABLE_MINI_APPS "Enable host signed local mini-app import/store" ON)
  if(RIO_ENABLE_MINI_APPS)
    find_package(OpenSSL QUIET COMPONENTS Crypto)
    if(OpenSSL_FOUND)
      target_sources(rios_watch PRIVATE native/rio_miniapps_host.cpp)
      target_include_directories(rios_watch PRIVATE native)
      target_compile_definitions(rios_watch PRIVATE RIO_ENABLE_MINI_APPS=1)
      target_link_libraries(rios_watch PRIVATE OpenSSL::Crypto)
    else()
      set(RIO_ENABLE_MINI_APPS OFF)
    endif()
  endif()

  option(RIO_ENABLE_GATEWAY "Build optional authenticated local HTTP gateway host adapter" OFF)
  set(RIO_JSON_DIR "${CMAKE_SOURCE_DIR}/third_party/json" CACHE PATH "Pinned nlohmann/json checkout")
  if(RIO_ENABLE_GATEWAY)
    find_package(PkgConfig REQUIRED)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    pkg_check_modules(RIO_CURL REQUIRED IMPORTED_TARGET libcurl)
    execute_process(
      COMMAND "${GIT_EXECUTABLE}" -C "${RIO_JSON_DIR}" rev-parse HEAD
      OUTPUT_VARIABLE rio_json_commit
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE rio_json_status
      ERROR_QUIET
    )
    if(NOT rio_json_status EQUAL 0 OR NOT rio_json_commit STREQUAL "9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03")
      message(FATAL_ERROR "Run scripts/bootstrap_gateway_json.sh; pinned nlohmann/json v3.11.3 required")
    endif()

    # Both headless and X11 entry points link exactly the same host adapter.
    set(RIO_GATEWAY_HOST_SOURCES
      native/rio_gateway_host.cpp
      native/rio_gateway_http.cpp
      native/rio_gateway_snapshot.cpp
      native/rio_gateway_watch.cpp)
    target_sources(rios_watch PRIVATE ${RIO_GATEWAY_HOST_SOURCES})
    target_include_directories(rios_watch PRIVATE native "${RIO_JSON_DIR}/single_include")
    target_compile_definitions(rios_watch PRIVATE RIO_ENABLE_GATEWAY=1)
    target_link_libraries(rios_watch PRIVATE PkgConfig::RIO_CURL OpenSSL::Crypto)
  endif()
endif()
