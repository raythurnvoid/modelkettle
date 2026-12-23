cmake_minimum_required(VERSION 3.26)
project(modelkettle VERSION 0.1.0 LANGUAGES C CXX)
# scripts/build.mjs runs all steps. By hand: cmake -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Release
# -DCMAKE_INSTALL_PREFIX=<folder>, then --build, ctest and --install.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
  add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()
include(CTest)
find_package(Threads REQUIRED)

include(cmake/downloads.cmake)
include(cmake/ggml.cmake)
add_subdirectory(engines/crispasr)

if(NOT WIN32)
  message(FATAL_ERROR "Only Windows for now: service/system_windows.cpp has no twin for this system yet.")
endif()

# The program: the front, and the worker of each engine.
function(add_front name)
  add_executable(${name} service/main.cpp service/connect.cpp service/engine.cpp service/system_windows.cpp common/child.cpp ${ARGN})
  target_include_directories(${name} PRIVATE common engines/crispasr ${httplib_SOURCE_DIR})
  target_compile_definitions(${name} PRIVATE MODELKETTLE_VERSION="${PROJECT_VERSION}")
  target_link_libraries(${name} PRIVATE ws2_32 shell32 ole32 advapi32 bcrypt)
  target_compile_options(${name} PRIVATE /EHsc /utf-8 /W4 /external:anglebrackets /external:W0)
endfunction()
add_front(modelkettle)
target_link_libraries(modelkettle PRIVATE crispasr-worker)
install(TARGETS modelkettle RUNTIME DESTINATION .)
install(FILES LICENSE NOTICE README.md DESTINATION .)
install(FILES licenses/cpp-httplib.txt DESTINATION licenses)

if(BUILD_TESTING)
  add_executable(engine-tests tests/engine_tests.cpp tests/fake_worker.cpp service/engine.cpp common/child.cpp)
  target_include_directories(engine-tests PRIVATE common service engines/crispasr)
  target_link_libraries(engine-tests PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(engine-tests PRIVATE /EHsc /utf-8 /W4)
  endif()
  add_test(NAME engine COMMAND engine-tests)
  set_tests_properties(engine PROPERTIES TIMEOUT 60)

  # The real front with the fake worker. It ends after 3 seconds without a job.
  add_front(modelkettle-fake tests/fake_worker.cpp)
  target_compile_definitions(modelkettle-fake PRIVATE UNUSED_SECONDS=3)
  find_program(NODE node REQUIRED)
  add_test(NAME service COMMAND ${NODE} ${CMAKE_SOURCE_DIR}/tests/service_tests.mjs $<TARGET_FILE:modelkettle-fake>)
  set_tests_properties(service PROPERTIES TIMEOUT 120)
endif()
