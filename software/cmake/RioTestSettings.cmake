# Release builds normally define NDEBUG. Keep fixture assertions active only on
# host test executables, including device shim sources compiled into those tests.
# Do not change production app or LVGL compiler options.
get_property(rio_host_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(target IN LISTS rio_host_targets)
  if(target MATCHES "^rios_.*_smoke$"
     OR target STREQUAL "rios_phone_wire"
     OR target STREQUAL "rios_local_audio"
     OR target STREQUAL "rios_waveshare_catalog")
    if(MSVC)
      target_compile_options(${target} PRIVATE /UNDEBUG)
    else()
      target_compile_options(${target} PRIVATE -UNDEBUG)
    endif()
  endif()
endforeach()
