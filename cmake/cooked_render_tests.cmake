if(NOT WEBENGINE_BUILD_COOKING_TESTS OR (NOT EMSCRIPTEN AND NOT TARGET WebEngine::Desktop))
  return()
endif()
add_executable(cooked_render_tests EXCLUDE_FROM_ALL tests/cooked_render_tests.cpp)
set_target_properties(cooked_render_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/cooked-render")
if(EMSCRIPTEN)
  target_link_libraries(cooked_render_tests PRIVATE WebEngine::Browser engine_assets_browser)
  set_target_properties(cooked_render_tests PROPERTIES SUFFIX ".js")
  target_link_options(cooked_render_tests PRIVATE -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sENVIRONMENT=web)
  add_custom_command(TARGET cooked_render_tests POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/web/asset-worker.js" "$<TARGET_FILE:asset_decode_worker>"
    "$<TARGET_FILE_DIR:asset_decode_worker>/asset_decode.wasm" "$<TARGET_FILE_DIR:cooked_render_tests>" VERBATIM)
else()
  target_link_libraries(cooked_render_tests PRIVATE WebEngine::Desktop)
  add_custom_command(TARGET cooked_render_tests POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "$<TARGET_FILE:SDL3::SDL3-shared>" "${WEBENGINE_DXC_DIR}/bin/x64/dxcompiler.dll" "${WEBENGINE_DXC_DIR}/bin/x64/dxil.dll"
    "$<TARGET_FILE_DIR:cooked_render_tests>" VERBATIM)
endif()
