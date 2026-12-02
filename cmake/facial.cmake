# Shared portable facial playback, with thin platform demonstration hosts.
get_filename_component(_facial_engine_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(_facial_assets
  "${_facial_engine_root}/assets/facial-demo/EdrinVale.face.glb"
  "${_facial_engine_root}/assets/facial-demo/welcome.face.json"
  "${_facial_engine_root}/assets/facial-demo/welcome.pcm"
  "${_facial_engine_root}/assets/facial-demo/welcome.wav")
if(EMSCRIPTEN)
  foreach(_test facial_animation facial_stream facial_stream_receiver)
    add_executable(${_test}_wasm_tests EXCLUDE_FROM_ALL tests/${_test}_tests.cpp)
    target_link_libraries(${_test}_wasm_tests PRIVATE engine_core)
    target_compile_options(${_test}_wasm_tests PRIVATE -fexceptions)
    target_link_options(${_test}_wasm_tests PRIVATE -fexceptions -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sENVIRONMENT=node -sEXIT_RUNTIME=1)
    set_target_properties(${_test}_wasm_tests PROPERTIES SUFFIX ".js")
  endforeach()
  target_sources(facial_stream_receiver_wasm_tests PRIVATE examples/facial_demo.cpp)
  add_executable(webengine_facial EXCLUDE_FROM_ALL examples/facial_browser.cpp examples/facial_demo.cpp
    src/renderer.cpp src/webgpu_host_browser.cpp src/webgpu_renderer.cpp src/webgpu_water.cpp
    src/webgl_renderer.cpp src/webgl_water.cpp src/gui_renderer.cpp)
  target_link_libraries(webengine_facial PRIVATE engine_core engine_gui engine_audio_browser)
  target_include_directories(webengine_facial PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" src)
  target_compile_options(webengine_facial PRIVATE --use-port=emdawnwebgpu -fexceptions)
  target_link_options(webengine_facial PRIVATE --use-port=emdawnwebgpu -fexceptions
    -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576
    -sENVIRONMENT=web -sEXIT_RUNTIME=0 -sFILESYSTEM=0
    "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free']" "-sEXPORTED_RUNTIME_METHODS=['HEAPU8']")
  set_target_properties(webengine_facial PROPERTIES SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/facial-site")
  add_custom_target(webengine_facial_assets
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/facial-site/assets/facial-demo"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_facial_engine_root}/web/facial.html" "${CMAKE_CURRENT_BINARY_DIR}/facial-site/index.html"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_facial_engine_root}/web/facial.js" "${CMAKE_CURRENT_BINARY_DIR}/facial-site/facial.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_facial_engine_root}/web/audio-system.js" "${CMAKE_CURRENT_BINARY_DIR}/facial-site/audio-system.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_facial_assets} "${CMAKE_CURRENT_BINARY_DIR}/facial-site/assets/facial-demo"
    DEPENDS ${_facial_assets}
    VERBATIM)
  add_dependencies(webengine_facial webengine_facial_assets)
elseif(BUILD_TESTING)
  foreach(_test facial_animation facial_stream facial_stream_receiver)
    add_executable(${_test}_tests tests/${_test}_tests.cpp)
    target_link_libraries(${_test}_tests PRIVATE engine_core)
    add_test(NAME ${_test} COMMAND ${_test}_tests)
  endforeach()
  target_sources(facial_stream_receiver_tests PRIVATE examples/facial_demo.cpp)
endif()
if(TARGET WebEngine::Desktop)
  add_executable(webengine_facial_windows examples/facial_windows.cpp examples/facial_demo.cpp)
  target_link_libraries(webengine_facial_windows PRIVATE WebEngine::Desktop winhttp)
  target_compile_options(webengine_facial_windows PRIVATE /W4 /utf-8)
  add_dependencies(webengine_facial_windows webengine_windows)
  add_custom_target(webengine_facial_windows_assets
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:webengine_facial_windows>/assets/facial-demo"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_facial_assets} "$<TARGET_FILE_DIR:webengine_facial_windows>/assets/facial-demo"
    DEPENDS ${_facial_assets}
    VERBATIM)
  add_dependencies(webengine_facial_windows webengine_facial_windows_assets)
endif()
