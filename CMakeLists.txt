cmake_minimum_required(VERSION 3.26)
project(SpeechEngine VERSION 0.1.0 LANGUAGES C CXX)
# cmake -B <build> -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=<folder>, then --build and --install.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
  add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()
include(CTest)
include(FetchContent)
# A file that is already in this folder is not downloaded again.
set(DOWNLOADS "${CMAKE_BINARY_DIR}/downloads" CACHE PATH "Folder for the pinned downloads")

# The model code, with the changes in patches/crispasr.patch.
FetchContent_Declare(crispasr
  URL https://codeload.github.com/cattworks-studio/CrispASR/tar.gz/06e575eee6500f6665a5be5580df6003d5a70d65
  URL_HASH SHA256=46404384679289f8564e41530a099f6dc99712dc20b6e4b15e493c81f057af19
  DOWNLOAD_DIR ${DOWNLOADS} DOWNLOAD_NAME crispasr.tar.gz
  # Without the ceiling, git finds a repository around the build folder and skips the patch.
  PATCH_COMMAND ${CMAKE_COMMAND} -E env "GIT_CEILING_DIRECTORIES=${FETCHCONTENT_BASE_DIR}" git apply --ignore-whitespace "${CMAKE_CURRENT_SOURCE_DIR}/patches/crispasr.patch"
  SOURCE_SUBDIR none)
# Only the headers. The libraries come from the release of the same version.
FetchContent_Declare(llama
  URL https://codeload.github.com/ggml-org/llama.cpp/tar.gz/ade310008647ae40fd48287d0eab6563c061fc31
  URL_HASH SHA256=5f30a3bacc89e9d87e75a1167edda9a3b9c952b148ef3e37aea95bcdb8c88753
  DOWNLOAD_DIR ${DOWNLOADS} DOWNLOAD_NAME llama.tar.gz
  SOURCE_SUBDIR none)
FetchContent_Declare(httplib
  URL https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.71.0/httplib.h
  URL_HASH SHA256=46b65a60191ad2ece1b3e15288ee95c10929d22b965a08f8e61dc44a45e2b9b9
  DOWNLOAD_DIR ${DOWNLOADS} DOWNLOAD_NAME httplib.h DOWNLOAD_NO_EXTRACT TRUE)
set(release https://github.com/ggml-org/llama.cpp/releases/download/b13146)
if(WIN32)
  set(ggml_file llama-b13146-bin-win-vulkan-x64.zip)
  set(ggml_hash 58b409381586c749e74fca92e13223056a1723180e15600c27fc421a69b32257)
elseif(APPLE)
  set(ggml_file llama-b13146-bin-macos-arm64.tar.gz)
  set(ggml_hash e00958feecabd205a904fe6a3bab7083ec39bd47ee2915cb926d810cda1f8c32)
else()
  set(ggml_file llama-b13146-bin-ubuntu-vulkan-x64.tar.gz)
  set(ggml_hash fddf8052d740f6c072e2deff3a9e8d8194a7f6a51ef57330d97eb7f51c3db331)
endif()
FetchContent_Declare(ggml
  URL ${release}/${ggml_file}
  URL_HASH SHA256=${ggml_hash}
  DOWNLOAD_DIR ${DOWNLOADS} DOWNLOAD_NAME ${ggml_file}
  SOURCE_SUBDIR none)
FetchContent_MakeAvailable(crispasr llama httplib ggml)
find_package(Threads REQUIRED)

set(ggml_libraries)
foreach(name IN ITEMS ggml ggml-base)
  if(WIN32)
    # The release has no import libraries. Make them from the names in each DLL.
    set(def "${CMAKE_BINARY_DIR}/${name}.def")
    set(lib "${CMAKE_BINARY_DIR}/${name}.lib")
    execute_process(COMMAND dumpbin /nologo /exports "${ggml_SOURCE_DIR}/${name}.dll" OUTPUT_VARIABLE exports COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "[0-9A-F]+ (ggml|gguf)_[A-Za-z0-9_]+" exports "${exports}")
    list(TRANSFORM exports REPLACE "^[0-9A-F]+ " "")
    list(JOIN exports "\n" exports)
    file(WRITE "${def}" "LIBRARY ${name}.dll\nEXPORTS\n${exports}\n")
    execute_process(COMMAND lib /nologo /machine:x64 "/def:${def}" "/out:${lib}" COMMAND_ERROR_IS_FATAL ANY OUTPUT_QUIET)
    list(APPEND ggml_libraries "${lib}")
  else()
    find_library(library_${name} NAMES ${name} PATHS "${ggml_SOURCE_DIR}" PATH_SUFFIXES . bin lib NO_DEFAULT_PATH REQUIRED)
    list(APPEND ggml_libraries "${library_${name}}")
  endif()
endforeach()

add_library(model STATIC
  ${crispasr_SOURCE_DIR}/src/cohere_v2.cpp
  ${crispasr_SOURCE_DIR}/src/cohere_v2_verified.cpp
  ${crispasr_SOURCE_DIR}/src/cohere_v2_spotter.cpp
  ${crispasr_SOURCE_DIR}/src/core/gguf_loader.cpp
  ${crispasr_SOURCE_DIR}/src/core/mel.cpp
  ${crispasr_SOURCE_DIR}/src/align.cpp)
target_include_directories(model PUBLIC src ${crispasr_SOURCE_DIR}/src ${llama_SOURCE_DIR}/ggml/include ${llama_SOURCE_DIR}/ggml/src)
target_compile_definitions(model PUBLIC GGML_BACKEND_DL _USE_MATH_DEFINES)
target_link_libraries(model PUBLIC ${ggml_libraries} Threads::Threads ${CMAKE_DL_LIBS})
add_executable(speech-engine src/main.cpp src/engine.cpp src/worker.cpp src/child.cpp)
target_include_directories(speech-engine PRIVATE ${httplib_SOURCE_DIR})
target_link_libraries(speech-engine PRIVATE model)
if(WIN32)
  target_link_libraries(speech-engine PRIVATE ws2_32 shell32)
else()
  set_target_properties(speech-engine PROPERTIES INSTALL_RPATH "$<IF:$<PLATFORM_ID:Darwin>,@loader_path,$ORIGIN>")
endif()
if(MSVC)
  target_compile_options(model PRIVATE /EHsc /utf-8 /w)
  target_compile_options(speech-engine PRIVATE /EHsc /utf-8 /W4 /external:anglebrackets /external:W0)
endif()

# The program, the processor libraries, and a folder for each kind of card.
install(TARGETS speech-engine RUNTIME DESTINATION .)
file(GLOB_RECURSE libraries "${ggml_SOURCE_DIR}/*ggml*" "${ggml_SOURCE_DIR}/libomp*")
foreach(file IN LISTS libraries)
  cmake_path(GET file FILENAME name)
  if(name MATCHES "\\.(exe)$" OR name MATCHES "rpc" OR NOT name MATCHES "\\.(dll|so|dylib)")
    continue()
  elseif(name MATCHES "ggml-(vulkan|metal)")
    install(FILES "${file}" DESTINATION ${CMAKE_MATCH_1})
  else()
    install(FILES "${file}" DESTINATION .)
  endif()
endforeach()
if(MSVC)
  # The libraries of the release need the Visual C++ runtime. A clean PC does not have it.
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
  include(InstallRequiredSystemLibraries)
endif()
install(FILES README.md DESTINATION .)
install(FILES ${crispasr_SOURCE_DIR}/LICENSE DESTINATION licenses RENAME CrispASR.txt)
install(FILES ${crispasr_SOURCE_DIR}/THIRD_PARTY_NOTICES.txt DESTINATION licenses RENAME CrispASR-notices.txt)
install(FILES ${llama_SOURCE_DIR}/LICENSE DESTINATION licenses RENAME llama.cpp-GGML.txt)
install(FILES licenses/Kiita-Apache-2.0.txt licenses/Kiita-NOTICE.txt licenses/cpp-httplib.txt licenses/Unicode.txt DESTINATION licenses)
if(EXISTS "${ggml_SOURCE_DIR}/LICENSE-LLVM-OpenMP")
  install(FILES "${ggml_SOURCE_DIR}/LICENSE-LLVM-OpenMP" DESTINATION licenses RENAME LLVM-OpenMP.txt)
endif()

if(BUILD_TESTING)
  add_executable(engine-tests tests/engine_tests.cpp src/engine.cpp src/child.cpp)
  target_include_directories(engine-tests PRIVATE src)
  target_link_libraries(engine-tests PRIVATE Threads::Threads)
  if(MSVC)
    target_compile_options(engine-tests PRIVATE /EHsc /utf-8 /W4)
  endif()
  add_test(NAME engine COMMAND engine-tests)
  set_tests_properties(engine PROPERTIES TIMEOUT 60)
endif()
