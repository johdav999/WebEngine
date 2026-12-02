# Attach a game-owned recipe to its application build. The host tool always runs
# on the build machine, including when the application is cross-compiled to Wasm.
include_guard(GLOBAL)

function(webengine_cook_assets target)
  cmake_parse_arguments(COOK "" "RECIPE;OUTPUT_DIR;CACHE_DIR;HOST_COOKER;FORMAT" "" ${ARGN})
  if(NOT TARGET "${target}" OR NOT COOK_RECIPE OR NOT COOK_OUTPUT_DIR OR COOK_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "webengine_cook_assets requires a target, RECIPE and OUTPUT_DIR")
  endif()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  get_filename_component(recipe "${COOK_RECIPE}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
  if(NOT COOK_CACHE_DIR)
    set(COOK_CACHE_DIR "${CMAKE_BINARY_DIR}/asset-cook-cache")
  endif()
  if(NOT COOK_FORMAT)
    set(COOK_FORMAT portable-v1)
  endif()
  if(COOK_HOST_COOKER)
    set(tool "${COOK_HOST_COOKER}")
  elseif(CMAKE_CROSSCOMPILING)
    if(NOT WEBENGINE_HOST_ASSET_COOKER)
      message(FATAL_ERROR "Build native target asset_cook and set WEBENGINE_HOST_ASSET_COOKER to its executable")
    endif()
    set(tool "${WEBENGINE_HOST_ASSET_COOKER}")
  else()
    set(tool "$<TARGET_FILE:asset_cook>")
  endif()
  # Revisit recipe and companion-file contents even when the executable is up to
  # date. The persistent cache decides which individual assets need cooking.
  add_custom_target(${target}_cooked_assets
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/cook_assets.py"
      --recipe "${recipe}" --cache "${COOK_CACHE_DIR}" --output "${COOK_OUTPUT_DIR}"
      --cooker "${tool}" --target "${COOK_FORMAT}"
    VERBATIM)
  add_dependencies(${target} ${target}_cooked_assets)
endfunction()
