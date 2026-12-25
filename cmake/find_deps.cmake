include(FetchContent)

FetchContent_Declare(
  meshoptimizer
  GIT_REPOSITORY https://github.com/zeux/meshoptimizer
  GIT_TAG        v1.3
  OVERRIDE_FIND_PACKAGE
)

FetchContent_Declare(
  earcut
  GIT_REPOSITORY https://github.com/mapbox/earcut.hpp
  GIT_TAG        v3.2.4
  OVERRIDE_FIND_PACKAGE
)

set(EARCUT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(EARCUT_BUILD_BENCH OFF CACHE BOOL "" FORCE)
set(EARCUT_BUILD_VIZ OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(meshoptimizer earcut)

if(NOT TARGET iamath)
    if(NOT EXISTS "${impaws_ROOT}/iamath/CMakeLists.txt")
        message(FATAL_ERROR "iamath submodule missing! Run: git submodule update --init")
    endif()
    add_subdirectory("${impaws_ROOT}/iamath" "${CMAKE_CURRENT_BINARY_DIR}/iamath")
endif()
