# What works without a GPU.
add_executable(ViewerModelTests model_tests.cpp)
target_link_libraries(ViewerModelTests PRIVATE libauxid libauxid-test iamath impaws impaws-viewer-model)
target_compile_definitions(ViewerModelTests PRIVATE IMPAWS_FBX_MODELS="${CMAKE_CURRENT_SOURCE_DIR}/../../vendor/ufbx/data")
set_target_properties(ViewerModelTests PROPERTIES CXX_SCAN_FOR_MODULES ON)
if(EMSCRIPTEN)
    target_link_options(ViewerModelTests PRIVATE -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1MB)
endif()
add_test(NAME ViewerModelTests COMMAND ViewerModelTests)

# The whole viewer in Chrome without a window. Its WebGPU needs a real GPU, which build machines do not have.
find_program(VIEWER_NODE NAMES node)
if(VIEWER_TARGET AND VIEWER_NODE AND IAGHI_BACKEND STREQUAL "WEBGL2")
    add_test(NAME ViewerInChrome
        COMMAND "${VIEWER_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/viewer_tests.mjs" "$<TARGET_FILE_DIR:${VIEWER_TARGET}>")
endif()
