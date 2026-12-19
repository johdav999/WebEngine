if(BUILD_TESTING)
  add_executable(runtime_mesh_tests tests/runtime_mesh_tests.cpp)
  target_link_libraries(runtime_mesh_tests PRIVATE engine_core)
  if(EMSCRIPTEN)
    target_compile_options(runtime_mesh_tests PRIVATE -fexceptions)
    target_link_options(runtime_mesh_tests PRIVATE -fexceptions -sENVIRONMENT=node
      -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sEXIT_RUNTIME=1)
    set_target_properties(runtime_mesh_tests PROPERTIES SUFFIX ".cjs")
  endif()
  add_test(NAME runtime_mesh COMMAND runtime_mesh_tests)
endif()

if(EMSCRIPTEN OR TARGET WebEngine::Desktop)
  add_executable(runtime_mesh_render_tests EXCLUDE_FROM_ALL tests/runtime_mesh_render_tests.cpp)
  set_target_properties(runtime_mesh_render_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/runtime-mesh-render")
  if(EMSCRIPTEN)
    target_link_libraries(runtime_mesh_render_tests PRIVATE WebEngine::Browser)
    target_compile_options(runtime_mesh_render_tests PRIVATE -fexceptions)
    target_link_options(runtime_mesh_render_tests PRIVATE -fexceptions
      -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sENVIRONMENT=web)
    set_target_properties(runtime_mesh_render_tests PROPERTIES SUFFIX ".js")
  else()
    target_link_libraries(runtime_mesh_render_tests PRIVATE WebEngine::Desktop)
    add_custom_command(TARGET runtime_mesh_render_tests POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3-shared>"
      "${WEBENGINE_DXC_DIR}/bin/x64/dxcompiler.dll" "${WEBENGINE_DXC_DIR}/bin/x64/dxil.dll"
      "$<TARGET_FILE_DIR:runtime_mesh_render_tests>" VERBATIM)
  endif()
endif()
