# Provides the target `eossynclib`: ETC's library exactly as released, never patched here.
#
# To use another copy, set EOSSYNCKIT_EOSSYNCLIB_DIR to a checkout, or EOSSYNCKIT_EOSSYNCLIB_TAG to another commit.
# An app that already has a target called `eossynclib` keeps its own.
if(TARGET eossynclib)
  return()
endif()

set(EOSSYNCKIT_EOSSYNCLIB_DIR "" CACHE PATH "An EosSyncLib checkout to use instead of downloading one")
set(EOSSYNCKIT_EOSSYNCLIB_REPOSITORY "https://github.com/ETCLabs/EosSyncLib.git" CACHE STRING "Where EosSyncLib comes from")
set(EOSSYNCKIT_EOSSYNCLIB_TAG "d5170d7b364aecaaf9a33d686211ae144ef6d9d4" CACHE STRING "The EosSyncLib commit to use")

if(EOSSYNCKIT_EOSSYNCLIB_DIR)
  set(_root "${EOSSYNCKIT_EOSSYNCLIB_DIR}")
else()
  include(FetchContent)
  FetchContent_Declare(eossynclib_upstream
    GIT_REPOSITORY "${EOSSYNCKIT_EOSSYNCLIB_REPOSITORY}"
    GIT_TAG "${EOSSYNCKIT_EOSSYNCLIB_TAG}"
    SOURCE_SUBDIR no-cmake-project-here)  # download only, even if upstream gains a CMakeLists.txt
  FetchContent_MakeAvailable(eossynclib_upstream)
  set(_root "${eossynclib_upstream_SOURCE_DIR}")
endif()
set(_src "${_root}/EosSyncLib")
if(NOT EXISTS "${_src}/EosSyncLib.h")
  message(FATAL_ERROR "No EosSyncLib in ${_root}: expected EosSyncLib/EosSyncLib.h")
endif()

if(WIN32)
  set(_os Win)
else()
  set(_os Mac)  # on Linux too, see below
endif()
add_library(eossynclib STATIC
  ${_src}/EosLog.cpp ${_src}/EosOsc.cpp ${_src}/EosSyncLib.cpp ${_src}/EosTcp.cpp ${_src}/EosTimer.cpp ${_src}/EosUdp.cpp
  ${_src}/OSCParser.cpp ${_src}/EosTcp_${_os}.cpp ${_src}/EosUdp_${_os}.cpp)
target_include_directories(eossynclib SYSTEM PUBLIC ${_src})
target_compile_features(eossynclib PUBLIC cxx_std_17)
if(WIN32)
  target_compile_definitions(eossynclib PUBLIC WIN32 _CRT_SECURE_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS)
  target_link_libraries(eossynclib PUBLIC ws2_32 winmm iphlpapi)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # EosSyncLib supports macOS and Windows only. Its Mac code needs two things that Linux hasn't got: they are in linux/.
  target_include_directories(eossynclib PRIVATE ${CMAKE_CURRENT_LIST_DIR}/linux)
  target_compile_options(eossynclib PRIVATE -include ${CMAKE_CURRENT_LIST_DIR}/linux/eossynclib_linux.h)
endif()
if(MSVC)
  target_compile_options(eossynclib PRIVATE /w)
else()
  target_compile_options(eossynclib PRIVATE -w)
endif()
