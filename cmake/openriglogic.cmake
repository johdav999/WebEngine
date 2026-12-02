# Epic OpenRigLogic 5.8, d3d329bbd6992ac38adc1c1b24203ceb998f75c0 (MIT).
# Upstream's standalone build references unshipped CMakeModulesExtra. Build its
# bundled source inventory directly, without downloading build-time dependencies.
function(webengine_add_openriglogic)
  if(TARGET webengine_openriglogic)
    return()
  endif()
  get_filename_component(_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../third_party/openriglogic" ABSOLUTE)
  if(NOT EXISTS "${_root}/cmake/RLDependencies.cmake")
    message(FATAL_ERROR "OpenRigLogic source missing; run tools/metahuman/setup-openriglogic.ps1")
  endif()
  find_package(Git REQUIRED)
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_root}" rev-parse HEAD
    OUTPUT_VARIABLE _revision OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _git_result)
  if(NOT _git_result EQUAL 0 OR NOT _revision STREQUAL "d3d329bbd6992ac38adc1c1b24203ceb998f75c0")
    message(FATAL_ERROR "Unsupported OpenRigLogic revision; use tools/metahuman/setup-openriglogic.ps1")
  endif()
  include("${_root}/cmake/RLDependencies.cmake")
  list(FILTER SOURCES INCLUDE REGEX "\\.cpp$")
  list(TRANSFORM SOURCES PREPEND "${_root}/")
  add_library(webengine_openriglogic STATIC ${SOURCES})
  target_include_directories(webengine_openriglogic SYSTEM PUBLIC "${_root}/include" PRIVATE "${_root}/src")
  target_compile_features(webengine_openriglogic PUBLIC cxx_std_17)
  target_compile_definitions(webengine_openriglogic PRIVATE
    RL_DISABLE_RUNTIME_FEATURE_DETECTION
    RL_BUILD_WITH_XYZ_ROTATION_ORDER RL_BUILD_WITH_XZY_ROTATION_ORDER
    RL_BUILD_WITH_YXZ_ROTATION_ORDER RL_BUILD_WITH_YZX_ROTATION_ORDER
    RL_BUILD_WITH_ZXY_ROTATION_ORDER RL_BUILD_WITH_ZYX_ROTATION_ORDER)
  if(EMSCRIPTEN)
    target_compile_options(webengine_openriglogic PRIVATE -fexceptions)
  endif()
endfunction()
webengine_add_openriglogic()
