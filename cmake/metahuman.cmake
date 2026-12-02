option(WEBENGINE_BUILD_METAHUMAN "Build optional DNA head, hair-card and performance support" OFF)
if(NOT WEBENGINE_BUILD_METAHUMAN)
  return()
endif()
get_filename_component(_mh_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(WEBENGINE_METAHUMAN_DEFAULT_HEAD "" CACHE FILEPATH "Prepared Gavin strand package staged as the studio default")
set(WEBENGINE_METAHUMAN_ADA_HEAD "" CACHE FILEPATH "Prepared Ada package for the full-character demo")
if(WEBENGINE_METAHUMAN_ADA_HEAD AND NOT EXISTS "${WEBENGINE_METAHUMAN_ADA_HEAD}")
  message(FATAL_ERROR "WEBENGINE_METAHUMAN_ADA_HEAD does not exist: ${WEBENGINE_METAHUMAN_ADA_HEAD}")
endif()
if(WEBENGINE_METAHUMAN_DEFAULT_HEAD AND NOT EXISTS "${WEBENGINE_METAHUMAN_DEFAULT_HEAD}")
  message(FATAL_ERROR "WEBENGINE_METAHUMAN_DEFAULT_HEAD does not exist: ${WEBENGINE_METAHUMAN_DEFAULT_HEAD}")
endif()
file(GLOB _mh_dialogue CONFIGURE_DEPENDS "${_mh_root}/assets/metahuman-dialogue/*.json" "${_mh_root}/assets/metahuman-dialogue/*.wav")
set(_mh_body "${_mh_root}/assets/metahuman-body/EdrinBody.fbx")
if(EMSCRIPTEN)
  add_executable(webengine_metahuman EXCLUDE_FROM_ALL examples/metahuman_browser.cpp examples/metahuman_studio.cpp
    src/renderer.cpp src/webgpu_host_browser.cpp src/webgpu_renderer.cpp src/webgpu_water.cpp
    src/webgl_renderer.cpp src/webgl_water.cpp src/gui_renderer.cpp)
  target_link_libraries(webengine_metahuman PRIVATE engine_metahuman engine_gui engine_audio_browser)
  target_include_directories(webengine_metahuman PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" src)
  target_compile_options(webengine_metahuman PRIVATE --use-port=emdawnwebgpu -fexceptions)
  target_link_options(webengine_metahuman PRIVATE --use-port=emdawnwebgpu -fexceptions
    -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=2147483648 -sSTACK_SIZE=1048576
    -sENVIRONMENT=web -sEXIT_RUNTIME=0 -sFILESYSTEM=0
    "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free']" "-sEXPORTED_RUNTIME_METHODS=['HEAPU8']")
  set_target_properties(webengine_metahuman PROPERTIES SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site")
  add_custom_target(webengine_metahuman_assets
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_mh_root}/third_party/openriglogic/LICENSE" "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/OpenRigLogic-LICENSE.txt"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/assets/facial-demo"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/assets/metahuman"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_mh_body}" "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/assets/metahuman/EdrinBody.fbx"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/assets/metahuman-dialogue"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_mh_dialogue} "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/assets/metahuman-dialogue"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_mh_root}/web/metahuman.html" "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/index.html"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_mh_root}/web/metahuman.js" "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/metahuman.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_mh_root}/web/audio-system.js" "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/audio-system.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_mh_root}/assets/facial-demo/welcome.wav" "${_mh_root}/assets/facial-demo/welcome.face.json" "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/assets/facial-demo"
    VERBATIM)
  add_dependencies(webengine_metahuman webengine_metahuman_assets)
  if(WEBENGINE_METAHUMAN_DEFAULT_HEAD)
    add_custom_command(TARGET webengine_metahuman_assets POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WEBENGINE_METAHUMAN_DEFAULT_HEAD}" "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/assets/metahuman/GavinStrands.wemh")
  endif()
  if(WEBENGINE_METAHUMAN_ADA_HEAD)
    add_custom_command(TARGET webengine_metahuman_assets POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WEBENGINE_METAHUMAN_ADA_HEAD}" "${CMAKE_CURRENT_BINARY_DIR}/metahuman-site/assets/metahuman/Ada.wemh")
  endif()
endif()
if(TARGET WebEngine::Desktop)
  add_executable(webengine_metahuman_windows examples/metahuman_windows.cpp examples/metahuman_studio.cpp)
  target_link_libraries(webengine_metahuman_windows PRIVATE engine_metahuman WebEngine::Desktop winhttp)
  target_compile_options(webengine_metahuman_windows PRIVATE /W4 /utf-8)
  add_custom_target(webengine_metahuman_dialogue_windows_assets
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:webengine_metahuman_windows>/assets/metahuman"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_mh_body}" "$<TARGET_FILE_DIR:webengine_metahuman_windows>/assets/metahuman/EdrinBody.fbx"
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:webengine_metahuman_windows>/assets/metahuman-dialogue"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_mh_dialogue} "$<TARGET_FILE_DIR:webengine_metahuman_windows>/assets/metahuman-dialogue"
    VERBATIM)
  add_dependencies(webengine_metahuman_windows webengine_windows webengine_facial_windows_assets webengine_metahuman_dialogue_windows_assets)
  add_custom_command(TARGET webengine_metahuman_windows POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_mh_root}/third_party/openriglogic/LICENSE" "$<TARGET_FILE_DIR:webengine_metahuman_windows>/OpenRigLogic-LICENSE.txt")
  if(WEBENGINE_METAHUMAN_DEFAULT_HEAD)
    add_custom_command(TARGET webengine_metahuman_windows POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:webengine_metahuman_windows>/assets/metahuman"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WEBENGINE_METAHUMAN_DEFAULT_HEAD}" "$<TARGET_FILE_DIR:webengine_metahuman_windows>/assets/metahuman/GavinStrands.wemh")
  endif()
  if(WEBENGINE_METAHUMAN_ADA_HEAD)
    add_custom_command(TARGET webengine_metahuman_dialogue_windows_assets POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WEBENGINE_METAHUMAN_ADA_HEAD}" "$<TARGET_FILE_DIR:webengine_metahuman_windows>/assets/metahuman/Ada.wemh")
  endif()
endif()
include(${CMAKE_CURRENT_LIST_DIR}/openriglogic.cmake)
add_library(engine_metahuman src/metahuman_dna.cpp src/metahuman.cpp src/metahuman_dialogue.cpp src/hair_cards.cpp src/facial_performance.cpp)
add_library(WebEngine::MetaHuman ALIAS engine_metahuman)
target_link_libraries(engine_metahuman PUBLIC engine_core engine_hair PRIVATE webengine_openriglogic)
target_include_directories(engine_metahuman PUBLIC include PRIVATE src)
if(EMSCRIPTEN)
  target_compile_options(engine_metahuman PRIVATE -fexceptions)
endif()
foreach(_test hair_cards facial_performance metahuman_dna metahuman_package metahuman_dialogue)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/${_test}_tests.cpp")
    add_executable(${_test}_tests tests/${_test}_tests.cpp)
    target_link_libraries(${_test}_tests PRIVATE engine_metahuman)
    if(_test STREQUAL "metahuman_dna" OR _test STREQUAL "metahuman_package")
      target_link_libraries(${_test}_tests PRIVATE webengine_openriglogic)
    endif()
    if(EMSCRIPTEN)
      target_compile_options(${_test}_tests PRIVATE -fexceptions)
      target_link_options(${_test}_tests PRIVATE -fexceptions -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sENVIRONMENT=node -sEXIT_RUNTIME=1)
      set_target_properties(${_test}_tests PROPERTIES SUFFIX ".js")
    else()
      add_test(NAME ${_test} COMMAND ${_test}_tests)
    endif()
  endif()
endforeach()
if(NOT EMSCRIPTEN)
  add_executable(metahuman_bind_cards tools/metahuman/bind_cards.cpp)
  target_link_libraries(metahuman_bind_cards PRIVATE engine_metahuman)
  add_executable(metahuman_inspect tools/metahuman/inspect.cpp)
  target_link_libraries(metahuman_inspect PRIVATE engine_metahuman)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/metahuman_dna_fixture.cpp")
    add_executable(metahuman_fixture tests/metahuman_dna_fixture.cpp)
    target_link_libraries(metahuman_fixture PRIVATE engine_metahuman webengine_openriglogic)
  endif()
endif()
