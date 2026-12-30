add_executable(rios_svg_native_smoke tests/svg_native_smoke.cpp)
target_link_libraries(rios_svg_native_smoke PRIVATE rios_app_core rios_host_backend)
add_test(NAME svg_native_smoke COMMAND rios_svg_native_smoke "${CMAKE_SOURCE_DIR}/assets/svg_design/rio_svg_assets.bin" "${CMAKE_BINARY_DIR}/svg-native-preview")

add_test(NAME svg_live_flow COMMAND rios_watch --demo --svg-assets "${CMAKE_SOURCE_DIR}/assets/svg_design/rio_svg_assets.bin" --script "${CMAKE_SOURCE_DIR}/tests/svg_live_flow.txt" --output "${CMAKE_BINARY_DIR}/svg-live-home.png")
add_test(NAME source_agent_settings_visual COMMAND rios_agent_settings_visual_smoke "${CMAKE_BINARY_DIR}/source-agent-settings" "${CMAKE_SOURCE_DIR}/assets/svg_design/rio_svg_assets.bin")

# Existing scripted coordinate fixtures exercise the pre-source fallback explicitly.
# New source tests use actual source geometry (or the default pack) instead.
foreach(test offline_flow demo_flow chat_flow launcher_touch_flow local_time_flow settings_restart watch_profile_native wrist_brief gateway_host_integration companion_gateway_integration native_documents_gateway miniapps_native)
  if(TEST ${test})
    set_tests_properties(${test} PROPERTIES ENVIRONMENT "RIO_LEGACY_UI=1")
  endif()
endforeach()
add_test(NAME source_default_flow COMMAND rios_watch --demo --script "${CMAKE_SOURCE_DIR}/tests/svg_live_flow.txt")
add_test(NAME source_onboarding_visual COMMAND rios_onboarding_visual_smoke "${CMAKE_BINARY_DIR}/source-onboarding" "${CMAKE_SOURCE_DIR}/assets/svg_design/rio_svg_assets.bin")
