if(NOT EMSCRIPTEN AND NOT TARGET WebEngine::Desktop)
  return()
endif()

add_executable(scene_validation EXCLUDE_FROM_ALL
  examples/scene_validation/scene_audit.cpp)
set_target_properties(scene_validation PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/scene-validation")

if(EMSCRIPTEN)
  target_sources(scene_validation PRIVATE examples/scene_validation/browser.cpp)
  target_link_libraries(scene_validation PRIVATE WebEngine::Browser)
  set_target_properties(scene_validation PROPERTIES SUFFIX ".js")
  target_link_options(scene_validation PRIVATE -sALLOW_MEMORY_GROWTH=1
    -sSTACK_SIZE=1048576 -sENVIRONMENT=web "-sEXPORTED_FUNCTIONS=_main,_malloc,_free"
    "-sEXPORTED_RUNTIME_METHODS=HEAPU8")
  configure_file(examples/scene_validation/index.html
    "${CMAKE_CURRENT_BINARY_DIR}/scene-validation/index.html" COPYONLY)
  configure_file(examples/scene_validation/validation.js
    "${CMAKE_CURRENT_BINARY_DIR}/scene-validation/validation.js" COPYONLY)
else()
  target_sources(scene_validation PRIVATE examples/scene_validation/windows.cpp)
  target_link_libraries(scene_validation PRIVATE WebEngine::Desktop)
  add_custom_command(TARGET scene_validation POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "$<TARGET_FILE:SDL3::SDL3-shared>" "${WEBENGINE_DXC_DIR}/bin/x64/dxcompiler.dll"
    "${WEBENGINE_DXC_DIR}/bin/x64/dxil.dll" "$<TARGET_FILE_DIR:scene_validation>" VERBATIM)
endif()
