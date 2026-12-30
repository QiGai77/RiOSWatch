cmake_minimum_required(VERSION 3.20)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" RIO_VERSION LIMIT_COUNT 1)
project(RiOSWatch VERSION ${RIO_VERSION} LANGUAGES C CXX ASM)

set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_CXX_EXTENSIONS OFF)

include(cmake/RioDependencies.cmake)
include(cmake/RioCore.cmake)
include(cmake/RioHost.cmake)

if(NOT RIO_PLATFORM_ONLY)
  include(cmake/RioNativeTests.cmake)
  include(cmake/RioDeviceTests.cmake)
  include(cmake/RioGatewayTests.cmake)
  include(cmake/RioSvgTests.cmake)
endif()

include(cmake/RioX11.cmake)
include(cmake/RioTestSettings.cmake)
