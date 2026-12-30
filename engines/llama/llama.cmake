# Text models with the released llama-server.exe of llama.cpp. worker.cpp is a part of the front: it uses no library of a card.
foreach(name IN ITEMS llama-server.exe llama-server-impl.dll llama-fit-params.exe llama-fit-params-impl.dll llama-common.dll llama.dll mtmd.dll)
  install(FILES "${ggml_SOURCE_DIR}/${name}" DESTINATION .)
endforeach()
install(FILES ${llama_SOURCE_DIR}/licenses/LICENSE-jsonhpp DESTINATION licenses RENAME nlohmann-json.txt)
