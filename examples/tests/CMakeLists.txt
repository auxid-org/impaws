# What works without a window.
add_executable(ExampleModelTests model_tests.cpp)
target_link_libraries(ExampleModelTests PRIVATE libauxid libauxid-test iamath impaws example-model)
target_compile_definitions(ExampleModelTests PRIVATE
    EXAMPLE_VENDOR="${CMAKE_CURRENT_SOURCE_DIR}/../../vendor"
    EXAMPLE_MODELS="${CMAKE_CURRENT_SOURCE_DIR}/../models"
)
set_target_properties(ExampleModelTests PROPERTIES CXX_SCAN_FOR_MODULES ON)
if(EMSCRIPTEN)
    target_link_options(ExampleModelTests PRIVATE -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1MB)
endif()
add_test(NAME ExampleModelTests COMMAND ExampleModelTests)
