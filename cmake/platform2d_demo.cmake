option(WEBENGINE_BUILD_PLATFORM2D_DEMO "Build an original Platform2D consumer example" OFF)
if(NOT WEBENGINE_BUILD_PLATFORM2D_DEMO)
  return()
endif()
if(NOT TARGET WebEngine::Platform2D)
  message(FATAL_ERROR "Platform2D demo requires WEBENGINE_BUILD_PLATFORM2D=ON")
endif()

if(EMSCRIPTEN)
  add_executable(platform2d_demo examples/platform2d/browser.cpp examples/platform2d/level.cpp)
  target_link_libraries(platform2d_demo PRIVATE WebEngine::Platform2D WebEngine::Browser)
  target_link_options(platform2d_demo PRIVATE
    -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sENVIRONMENT=web)
  set_target_properties(platform2d_demo PROPERTIES
    SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/platform2d-site")
  configure_file(examples/platform2d/index.html platform2d-site/index.html COPYONLY)
  configure_file(examples/platform2d/controls.js platform2d-site/controls.js COPYONLY)
elseif(TARGET WebEngine::Desktop)
  add_executable(platform2d_demo_windows examples/platform2d/windows.cpp examples/platform2d/level.cpp)
  target_link_libraries(platform2d_demo_windows PRIVATE WebEngine::Platform2D WebEngine::Desktop)
  add_custom_command(TARGET platform2d_demo_windows POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "$<TARGET_FILE:SDL3::SDL3-shared>" "${WEBENGINE_DXC_DIR}/bin/x64/dxcompiler.dll"
    "${WEBENGINE_DXC_DIR}/bin/x64/dxil.dll" "$<TARGET_FILE_DIR:platform2d_demo_windows>" VERBATIM)
else()
  message(FATAL_ERROR "Platform2D demo requires Emscripten or WEBENGINE_BUILD_WINDOWS=ON")
endif()
