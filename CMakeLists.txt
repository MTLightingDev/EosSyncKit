cmake_minimum_required(VERSION 3.20)
project(EosSyncKit VERSION 1.0.0 LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(EOSSYNCKIT_TOP_LEVEL ON)
  if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
  endif()
else()
  set(EOSSYNCKIT_TOP_LEVEL OFF)
endif()
option(EOSSYNCKIT_BUILD_TESTS "Build the tests" ${EOSSYNCKIT_TOP_LEVEL})
option(EOSSYNCKIT_BUILD_TOOLS "Build the command-line tools and examples" ${EOSSYNCKIT_TOP_LEVEL})

option(EOSSYNCKIT_TESTING "Offer EosSyncKit::testing, a stand-in console for tests" OFF)
option(EOSSYNCKIT_DISCOVERY_ONLY "Build only the console search, which doesn't need EosSyncLib" OFF)
set(_discovery_only ${EOSSYNCKIT_DISCOVERY_ONLY})
if(NOT APPLE AND NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT _discovery_only)
  message(STATUS "EosSyncKit: only EosSyncKit::discovery is available here. The rest needs macOS, Windows or Linux.")
  set(_discovery_only ON)
endif()

find_package(Threads REQUIRED)

function(eossynckit_settings target)
  target_compile_features(${target} PUBLIC cxx_std_17)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endif()
  if(WIN32)
    target_compile_definitions(${target} PRIVATE NOMINMAX)
  endif()
endfunction()

# Finding consoles. It must not use EosSyncLib, so that it also builds where EosSyncLib doesn't.
add_library(eossynckit_discovery STATIC src/discovery.cpp)
add_library(EosSyncKit::discovery ALIAS eossynckit_discovery)
target_include_directories(eossynckit_discovery PUBLIC include)
target_link_libraries(eossynckit_discovery PUBLIC Threads::Threads)
if(WIN32)
  target_link_libraries(eossynckit_discovery PUBLIC ws2_32 iphlpapi)
endif()
eossynckit_settings(eossynckit_discovery)

if(EOSSYNCKIT_BUILD_TESTS)
  enable_testing()
  add_executable(test-discovery tests/test_discovery.cpp)
  target_include_directories(test-discovery PRIVATE src)
  target_link_libraries(test-discovery PRIVATE eossynckit_discovery)
  eossynckit_settings(test-discovery)
  add_test(NAME discovery COMMAND test-discovery)
  set_tests_properties(discovery PROPERTIES TIMEOUT 60)
endif()

if(_discovery_only)
  return()
endif()
include(cmake/EosSyncLib.cmake)

# Reading. Nothing in this target can change a show.
add_library(eossynckit STATIC
  src/change_tracker.cpp src/changes.cpp src/compat.cpp src/connection.cpp src/console_check.cpp src/console_event.cpp
  src/features.cpp
  src/live_show.cpp src/message.cpp src/net.cpp src/number.cpp src/packet_joiner.cpp src/reader.cpp src/server.cpp src/session.cpp
  src/show_identity.cpp)
add_library(EosSyncKit::eossynckit ALIAS eossynckit)
target_include_directories(eossynckit PUBLIC include PRIVATE src)
target_link_libraries(eossynckit PUBLIC eossynckit_discovery eossynclib Threads::Threads)
eossynckit_settings(eossynckit)

# Typing commands on the console. Separate, so that an app that only reads never links it.
add_library(eossynckit_commands STATIC src/commander.cpp)
add_library(EosSyncKit::commands ALIAS eossynckit_commands)
target_link_libraries(eossynckit_commands PUBLIC eossynckit)
eossynckit_settings(eossynckit_commands)

# Sending anything at all, for libraries that build on this one. Separate for the same reason.
add_library(eossynckit_write_access STATIC src/write_access.cpp)
add_library(EosSyncKit::write_access ALIAS eossynckit_write_access)
target_link_libraries(eossynckit_write_access PUBLIC eossynckit)
eossynckit_settings(eossynckit_write_access)

# A stand-in console for tests, here and in other projects. Never link it into an app.
if(EOSSYNCKIT_TESTING OR EOSSYNCKIT_BUILD_TESTS)
  add_library(eossynckit_testing INTERFACE)
  add_library(EosSyncKit::testing ALIAS eossynckit_testing)
  target_include_directories(eossynckit_testing INTERFACE testing/include)
  target_link_libraries(eossynckit_testing INTERFACE eossynckit)
endif()

if(EOSSYNCKIT_BUILD_TOOLS)
  add_executable(eossynckit-compat tools/compat_report.cpp)
  target_link_libraries(eossynckit-compat PRIVATE eossynckit)
  eossynckit_settings(eossynckit-compat)
  add_executable(eossynckit-list-cues examples/list_cues.cpp)
  target_link_libraries(eossynckit-list-cues PRIVATE eossynckit)
  eossynckit_settings(eossynckit-list-cues)
endif()

if(EOSSYNCKIT_BUILD_TESTS)
  foreach(suite unit compat session)
    add_executable(test-${suite} tests/test_${suite}.cpp)
    target_include_directories(test-${suite} PRIVATE src tests)
    target_link_libraries(test-${suite} PRIVATE eossynckit eossynckit_commands eossynckit_write_access eossynckit_testing)
    eossynckit_settings(test-${suite})
    add_test(NAME ${suite} COMMAND test-${suite})
    set_tests_properties(${suite} PROPERTIES TIMEOUT 60)
  endforeach()

  # An app that links only EosSyncKit::eossynckit can't send a write: the same program links with write_access and not
  # without. The second is built by its test, which looks for the name that the linker misses.
  add_executable(test-can-write tests/link/write.cpp)
  target_link_libraries(test-can-write PRIVATE eossynckit_write_access)
  add_test(NAME can-write COMMAND test-can-write)
  add_executable(test-cannot-write EXCLUDE_FROM_ALL tests/link/write.cpp)
  target_link_libraries(test-cannot-write PRIVATE eossynckit)
  add_test(NAME cannot-write COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target test-cannot-write --config $<CONFIG>)
  set_tests_properties(cannot-write PROPERTIES PASS_REGULAR_EXPRESSION "WriteAccess::send" TIMEOUT 120)
endif()
