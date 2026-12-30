# Speech to text with Kiita Nano: the model code of CrispASR with crispasr.patch, and the worker around it.
add_library(crispasr-model STATIC
  ${crispasr_SOURCE_DIR}/src/cohere_v2.cpp
  ${crispasr_SOURCE_DIR}/src/cohere_v2_verified.cpp
  ${crispasr_SOURCE_DIR}/src/cohere_v2_spotter.cpp
  ${crispasr_SOURCE_DIR}/src/core/gguf_loader.cpp
  ${crispasr_SOURCE_DIR}/src/core/mel.cpp
  ${crispasr_SOURCE_DIR}/src/align.cpp)
target_include_directories(crispasr-model PUBLIC . ${crispasr_SOURCE_DIR}/src)
target_compile_definitions(crispasr-model PUBLIC _USE_MATH_DEFINES)
target_link_libraries(crispasr-model PUBLIC ggml-release)
add_library(crispasr-worker STATIC worker.cpp ${CMAKE_SOURCE_DIR}/common/card.cpp)
target_include_directories(crispasr-worker PUBLIC . PRIVATE ${CMAKE_SOURCE_DIR}/common)
target_link_libraries(crispasr-worker PRIVATE crispasr-model)
if(MSVC)
  target_compile_options(crispasr-model PRIVATE /EHsc /utf-8 /w)
  target_compile_options(crispasr-worker PRIVATE /EHsc /utf-8 /W4 /external:anglebrackets /external:W0)
endif()
install(FILES ${crispasr_SOURCE_DIR}/LICENSE DESTINATION licenses RENAME CrispASR.txt)
install(FILES ${crispasr_SOURCE_DIR}/THIRD_PARTY_NOTICES.txt DESTINATION licenses RENAME CrispASR-notices.txt)
install(FILES licenses/Kiita-Apache-2.0.txt licenses/Kiita-NOTICE.txt licenses/Unicode.txt DESTINATION licenses)
