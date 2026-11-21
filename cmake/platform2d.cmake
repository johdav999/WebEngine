option(WEBENGINE_BUILD_PLATFORM2D "Build the portable Platform2D gameplay plugin" OFF)
if(NOT WEBENGINE_BUILD_PLATFORM2D)
  return()
endif()

include("${CMAKE_CURRENT_LIST_DIR}/WebEngineModule.cmake")
webengine_add_module(engine_platform2d ALIAS WebEngine::Platform2D
  PUBLIC_INCLUDE_DIR "${PROJECT_SOURCE_DIR}/include"
  SOURCES src/platform2d/movement.cpp src/platform2d/sprite_atlas.cpp
  PUBLIC_DEPENDENCIES engine_core)

if(BUILD_TESTING)
  enable_testing()
  foreach(check IN ITEMS movement sprite)
    set(target platform2d_${check}_tests)
    add_executable(${target} tests/${target}.cpp)
    target_link_libraries(${target} PRIVATE WebEngine::Platform2D)
    if(EMSCRIPTEN)
      set_target_properties(${target} PROPERTIES SUFFIX ".cjs")
      target_link_options(${target} PRIVATE -sENVIRONMENT=node -sEXIT_RUNTIME=1
        -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576)
    endif()
    add_test(NAME platform2d_${check} COMMAND ${target})
  endforeach()
endif()
