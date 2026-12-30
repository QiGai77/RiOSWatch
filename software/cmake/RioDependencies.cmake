set(RIO_LVGL_COMMIT "c016f72d4c125098287be5e83c0f1abed4706ee5")
set(RIO_LVGL_DIR "${CMAKE_SOURCE_DIR}/third_party/lvgl" CACHE PATH "Verified LVGL v9.4.0 checkout")

find_package(Git REQUIRED)
execute_process(
  COMMAND "${GIT_EXECUTABLE}" -C "${RIO_LVGL_DIR}" rev-parse HEAD
  OUTPUT_VARIABLE actual_commit
  OUTPUT_STRIP_TRAILING_WHITESPACE
  RESULT_VARIABLE git_status
  ERROR_QUIET
)
if(NOT git_status EQUAL 0 OR NOT actual_commit STREQUAL RIO_LVGL_COMMIT)
  message(FATAL_ERROR "LVGL missing or wrong revision. Run scripts/bootstrap_lvgl.sh. Required ${RIO_LVGL_COMMIT}; found '${actual_commit}'")
endif()

configure_file("${CMAKE_SOURCE_DIR}/lv_conf.h" "${CMAKE_BINARY_DIR}/lv_conf.h" COPYONLY)
set(LV_BUILD_CONF_PATH "${CMAKE_BINARY_DIR}/lv_conf.h" CACHE PATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
add_subdirectory("${RIO_LVGL_DIR}" "${CMAKE_BINARY_DIR}/lvgl")

find_package(Threads REQUIRED)
