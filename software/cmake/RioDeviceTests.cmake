add_executable(rios_r30_power_smoke tests/r30_power_smoke.cpp)
target_include_directories(rios_r30_power_smoke PRIVATE device/rtos/firmware)
target_link_libraries(rios_r30_power_smoke PRIVATE Threads::Threads)
add_test(NAME r30_power_smoke COMMAND rios_r30_power_smoke)

add_executable(rios_r30_wire_smoke tests/r30_wire_smoke.cpp device/rtos/firmware/rio_r30_wire.cpp)
target_include_directories(rios_r30_wire_smoke PRIVATE tests/fixtures/r30-wire device/rtos/firmware)
target_link_libraries(rios_r30_wire_smoke PRIVATE Threads::Threads)
add_test(NAME r30_wire_smoke COMMAND rios_r30_wire_smoke)

add_executable(rios_ppg_smoke tests/ppg_smoke.cpp device/rtos/firmware/rio_ppg.cpp device/rtos/firmware/rio_sensor_hub.cpp)
target_include_directories(rios_ppg_smoke PRIVATE include device/rtos/firmware)
add_test(NAME ppg_smoke COMMAND rios_ppg_smoke)

add_executable(rios_ppg_wire_smoke tests/ppg_wire_smoke.cpp device/rtos/firmware/rio_ppg_wire.cpp)
target_include_directories(rios_ppg_wire_smoke PRIVATE tests/fixtures/ppg-wire tests/fixtures/r30-wire device/rtos/firmware include)
target_link_libraries(rios_ppg_wire_smoke PRIVATE Threads::Threads)
add_test(NAME ppg_wire_smoke COMMAND rios_ppg_wire_smoke)

set_tests_properties(ppg_smoke ppg_wire_smoke r30_wire_smoke r30_power_smoke PROPERTIES TIMEOUT 15)

add_executable(rios_device_port_smoke tests/device_port_smoke.cpp device/rio_device_port.cpp)
target_link_libraries(rios_device_port_smoke PRIVATE rios_app_core)
add_test(NAME device_port_sync COMMAND rios_device_port_smoke sync)
add_test(NAME device_port_async COMMAND rios_device_port_smoke async)
set_tests_properties(device_port_sync device_port_async PROPERTIES TIMEOUT 120)
