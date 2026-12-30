cmake_minimum_required(VERSION 3.26)
project(modelkettle VERSION 0.5.0 LANGUAGES C CXX)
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
include(engines/llama/llama.cmake)

if(NOT WIN32)
  message(FATAL_ERROR "Only Windows for now: service/system_windows.cpp has no twin for this system yet.")
endif()

# The program: the front, and the worker of each engine.
function(add_front name version mutex)
  add_executable(${name} service/main.cpp service/connect.cpp service/models.cpp service/engine.cpp service/upkeep.cpp service/system_windows.cpp service/chat.cpp common/child.cpp engines/llama/worker.cpp ${ARGN})
  target_include_directories(${name} PRIVATE common engines service)
  # The header of JSON is in the source of llama.cpp.
  target_include_directories(${name} SYSTEM PRIVATE ${httplib_SOURCE_DIR} ${llama_SOURCE_DIR}/vendor)
  target_compile_definitions(${name} PRIVATE MODELKETTLE_VERSION="${version}" REPAIR_MUTEX="${mutex}")
  target_link_libraries(${name} PRIVATE ws2_32 shell32 ole32 advapi32 bcrypt userenv user32 uuid)
  target_compile_options(${name} PRIVATE /EHsc /utf-8 /W4 /external:anglebrackets /external:W0)
endfunction()
add_front(modelkettle ${PROJECT_VERSION} modelkettle-repair service/release.cpp)
target_link_libraries(modelkettle PRIVATE crispasr-worker)
install(TARGETS modelkettle RUNTIME DESTINATION .)
install(FILES LICENSE NOTICE DESTINATION .)
install(FILES licenses/cpp-httplib.txt DESTINATION licenses)

if(BUILD_TESTING)
  add_executable(engine-tests tests/engine_tests.cpp tests/fake_worker.cpp service/engine.cpp common/child.cpp)
  target_include_directories(engine-tests PRIVATE common service engines)
  target_link_libraries(engine-tests PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(engine-tests PRIVATE /EHsc /utf-8 /W4)
  endif()
  add_test(NAME engine COMMAND engine-tests)
  set_tests_properties(engine PROPERTIES TIMEOUT 60)

  add_executable(align-tests tests/align_tests.cpp)
  target_link_libraries(align-tests PRIVATE crispasr-model)
  if(MSVC)
    target_compile_options(align-tests PRIVATE /EHsc /utf-8 /W4)
  endif()
  add_test(NAME align COMMAND align-tests)

  # It is llama-server.exe and llama-fit-params.exe in the tests.
  add_executable(fake-llama tests/fake_llama.cpp)
  target_include_directories(fake-llama SYSTEM PRIVATE ${httplib_SOURCE_DIR} ${llama_SOURCE_DIR}/vendor)
  target_link_libraries(fake-llama PRIVATE ws2_32)
  if(MSVC)
    target_compile_options(fake-llama PRIVATE /EHsc /utf-8 /W4 /external:anglebrackets /external:W0)
  endif()

  # The real front with the fake worker, in two versions. The times are shorter, in the real order: a model leaves before the
  # quiet minute is over, and long before the service ends.
  add_front(modelkettle-fake 0.1.0 modelkettle-test-repair tests/fake_worker.cpp)
  add_front(modelkettle-fake-next 0.10.0 modelkettle-test-repair tests/fake_worker.cpp)
  foreach(name IN ITEMS modelkettle-fake modelkettle-fake-next)
    target_compile_definitions(${name} PRIVATE GRACE_SECONDS=2 MINUTE_SECONDS=3 UNUSED_SECONDS=6 DAY_SECONDS=9 TEXT_SECONDS=3 RESTART_JOBS=5 RESTART_SECONDS=1)
  endforeach()
  find_program(NODE node REQUIRED)
  add_test(NAME release COMMAND ${NODE} ${CMAKE_SOURCE_DIR}/tests/release_tests.mjs $<TARGET_FILE:modelkettle-fake-next> $<TARGET_FILE:modelkettle> ${PROJECT_VERSION})
  add_test(NAME service COMMAND ${NODE} ${CMAKE_SOURCE_DIR}/tests/service_tests.mjs $<TARGET_FILE:modelkettle-fake> $<TARGET_FILE:modelkettle-fake-next> $<TARGET_FILE:fake-llama>)
  set_tests_properties(service PROPERTIES TIMEOUT 300)
endif()
