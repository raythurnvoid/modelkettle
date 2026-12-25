# Everything that the build downloads: the address, the fixed version and the SHA-256.
include(FetchContent)
# A file that is already in this folder is not downloaded again.
set(DOWNLOADS "${CMAKE_BINARY_DIR}/downloads" CACHE PATH "Folder for the pinned downloads")

# The model code of engines/crispasr.
FetchContent_Declare(crispasr
  URL https://codeload.github.com/cattworks-studio/CrispASR/tar.gz/06e575eee6500f6665a5be5580df6003d5a70d65
  URL_HASH SHA256=46404384679289f8564e41530a099f6dc99712dc20b6e4b15e493c81f057af19
  DOWNLOAD_DIR ${DOWNLOADS} DOWNLOAD_NAME crispasr.tar.gz
  # Without the ceiling, git finds a repository around the build folder and skips the patch.
  PATCH_COMMAND ${CMAKE_COMMAND} -E env "GIT_CEILING_DIRECTORIES=${FETCHCONTENT_BASE_DIR}" git apply --ignore-whitespace "${CMAKE_CURRENT_SOURCE_DIR}/engines/crispasr/crispasr.patch"
  SOURCE_SUBDIR none)
FetchContent_Declare(httplib
  URL https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.71.0/httplib.h
  URL_HASH SHA256=46b65a60191ad2ece1b3e15288ee95c10929d22b965a08f8e61dc44a45e2b9b9
  DOWNLOAD_DIR ${DOWNLOADS} DOWNLOAD_NAME httplib.h DOWNLOAD_NO_EXTRACT TRUE)

# GGML: the headers from the source, the libraries from the release of the same version. The CUDA files in
# engines/crispasr/worker.cpp must be from this version too.
FetchContent_Declare(llama
  URL https://codeload.github.com/ggml-org/llama.cpp/tar.gz/ade310008647ae40fd48287d0eab6563c061fc31
  URL_HASH SHA256=5f30a3bacc89e9d87e75a1167edda9a3b9c952b148ef3e37aea95bcdb8c88753
  DOWNLOAD_DIR ${DOWNLOADS} DOWNLOAD_NAME llama.tar.gz
  SOURCE_SUBDIR none)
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
  URL https://github.com/ggml-org/llama.cpp/releases/download/b13146/${ggml_file}
  URL_HASH SHA256=${ggml_hash}
  DOWNLOAD_DIR ${DOWNLOADS} DOWNLOAD_NAME ${ggml_file}
  SOURCE_SUBDIR none)
FetchContent_MakeAvailable(crispasr httplib llama ggml)
