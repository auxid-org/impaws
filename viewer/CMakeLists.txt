cmake_minimum_required(VERSION 3.28)

# The viewer: a web app that imports and draws models in the browser. It is a project of its own, because the library
# needs nothing of what is fetched here.
project(impaws-viewer C CXX)
enable_testing()

# The library's own build adds it too, but only for what is below up to the web app, so that its checks see that.
if(PROJECT_IS_TOP_LEVEL)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../libauxid" "${CMAKE_CURRENT_BINARY_DIR}/libauxid")
    auxid_setup_project()
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_BINARY_DIR}/impaws")
endif()

# What works without a GPU and without a page.
add_library(impaws-viewer-model STATIC src/impaws-viewer.cpp)
target_sources(impaws-viewer-model
    PUBLIC FILE_SET project_modules TYPE CXX_MODULES
        BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/src"
        FILES src/impaws-viewer.cppm
)
target_link_libraries(impaws-viewer-model PUBLIC libauxid iamath impaws)
set_target_properties(impaws-viewer-model PROPERTIES CXX_SCAN_FOR_MODULES ON)

option(impaws_viewer_BUILD_TESTS "Build the tests" ON)

if(EMSCRIPTEN AND PROJECT_IS_TOP_LEVEL)
    include(FetchContent)
    set(IAVis_BUILD_3D ON CACHE BOOL "" FORCE)
    set(IAVis_BUILD_GUI ON CACHE BOOL "" FORCE)
    set(IAVis_BUILD_CANVAS2D OFF CACHE BOOL "" FORCE)
    set(IAVis_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(IAVis_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        IAVis
        GIT_REPOSITORY https://github.com/auxid-org/iavis.git
        GIT_TAG        36a650d676e949a1f5374067d1fecfaa4afcf4b2
        GIT_SUBMODULES ""
        OVERRIDE_FIND_PACKAGE
    )
    FetchContent_MakeAvailable(IAVis)

    # There is one build for WebGPU and one for WebGL 2, and the page loads the one that the browser can run.
    if(IAGHI_BACKEND STREQUAL "WEBGL2")
        set(VIEWER_TARGET impaws-viewer-webgl2)
    else()
        set(VIEWER_TARGET impaws-viewer-webgpu)
    endif()
    add_executable(${VIEWER_TARGET} src/main.cpp)
    if(IAGHI_BACKEND STREQUAL "WEBGL2")
        target_compile_definitions(${VIEWER_TARGET} PRIVATE VIEWER_USES_WEBGL2=1)
    endif()
    set_target_properties(${VIEWER_TARGET} PROPERTIES CXX_SCAN_FOR_MODULES ON SUFFIX ".mjs")
    target_link_libraries(${VIEWER_TARGET} PRIVATE impaws-viewer-model IAVis IAVisGui)
    target_link_options(${VIEWER_TARGET} PRIVATE
        -sMODULARIZE=1
        -sEXPORT_ES6=1
        -sALLOW_MEMORY_GROWTH=1
        -sMAXIMUM_MEMORY=4GB
        -sNO_EXIT_RUNTIME=1
        -sENVIRONMENT=web
        -sSTACK_SIZE=1MB
        "-sEXPORTED_FUNCTIONS=_main,_malloc,_free"
        "-sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAPU32,HEAPF32,UTF8ToString,stringToUTF8,lengthBytesUTF8"
    )

    # Always, because a step after linking would miss changes of the page.
    add_custom_target(${VIEWER_TARGET}-page ALL
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/web" "$<TARGET_FILE_DIR:${VIEWER_TARGET}>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../logo.png"
            "$<TARGET_FILE_DIR:${VIEWER_TARGET}>/logo.png"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../examples/models/character.glb"
            "$<TARGET_FILE_DIR:${VIEWER_TARGET}>/character.glb"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${iavis_SOURCE_DIR}/web/iavis-canvas/index.js"
            "$<TARGET_FILE_DIR:${VIEWER_TARGET}>/iavis-canvas.js"
        COMMENT "Copying the page"
    )
    add_dependencies(${VIEWER_TARGET}-page ${VIEWER_TARGET})
endif()

if(impaws_viewer_BUILD_TESTS)
    add_subdirectory(tests)
endif()
