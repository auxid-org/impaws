# A project of its own, which finds the installed C library like any other user would. It needs no Clang:
#
#   cmake --install <build directory> --component impaws --prefix <somewhere>
#   cmake -S tests/consumer -B <another directory> -DCMAKE_PREFIX_PATH=<somewhere>

cmake_minimum_required(VERSION 3.28)

project(impaws-consumer C CXX)
enable_testing()

find_package(impaws 0.10 REQUIRED)

set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)

add_executable(SmokeC ../c/c_api_smoke.c)
add_executable(ImportC ../c/c_api_import.c)
# The same program as C++17.
configure_file(../c/c_api_import.c "${CMAKE_CURRENT_BINARY_DIR}/import.cpp" COPYONLY)
add_executable(ImportCpp "${CMAKE_CURRENT_BINARY_DIR}/import.cpp")
add_executable(Wrapper ../c/wrapper.cpp)

get_filename_component(vendor "${CMAKE_CURRENT_LIST_DIR}/../../vendor" ABSOLUTE)
set(models
    "${vendor}/cgltf/fuzz/data/Box.glb"
    "${vendor}/ufbx/data/blender_279_default_7400_binary.fbx"
)

foreach(program IN ITEMS SmokeC ImportC ImportCpp Wrapper)
    target_link_libraries(${program} PRIVATE impaws::impaws)
    if(MSVC)
        target_compile_options(${program} PRIVATE /W4 /WX)
    else()
        target_compile_options(${program} PRIVATE -Wall -Wextra -pedantic -Werror)
    endif()
    if(WIN32)
        add_custom_command(TARGET ${program} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:impaws::impaws> $<TARGET_FILE_DIR:${program}>)
    endif()
endforeach()
add_test(NAME SmokeC COMMAND SmokeC)
add_test(NAME ImportC COMMAND ImportC ${models})
add_test(NAME ImportCpp COMMAND ImportCpp ${models})
add_test(NAME Wrapper COMMAND Wrapper ${models})
