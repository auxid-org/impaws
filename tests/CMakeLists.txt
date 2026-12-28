set(SRC_FILES
    "cpp/main.cpp"
    "cpp/api_tests.cpp"
    "cpp/export_tests.cpp"
    "cpp/fbx_tests.cpp"
    "cpp/gltf_tests.cpp"
    "cpp/image_tests.cpp"
    "cpp/obj_tests.cpp"
    "cpp/ply_tests.cpp"
    "cpp/process_tests.cpp"
    "cpp/stl_tests.cpp"
)

add_executable(TestSuite ${SRC_FILES})
target_link_libraries(TestSuite PRIVATE libauxid libauxid-test impaws impaws_c)
target_include_directories(TestSuite PRIVATE "${impaws_ROOT}/src/hpp")
target_compile_definitions(TestSuite PRIVATE
    IMPAWS_MODELS="${impaws_ROOT}/vendor/cgltf/fuzz/data"
    IMPAWS_FBX_MODELS="${impaws_ROOT}/vendor/ufbx/data"
    IMPAWS_IMAGES="${impaws_ROOT}/vendor/wuffs/test/data"
    IMPAWS_TEST_IMAGES="${CMAKE_CURRENT_LIST_DIR}/images"
    IMPAWS_FBX_LIST="${CMAKE_CURRENT_LIST_DIR}/fbx_models.txt"
)
set_target_properties(TestSuite PROPERTIES CXX_SCAN_FOR_MODULES ON)
if(EMSCRIPTEN)
    # The tests read files, and some models are larger than the memory and the stack that a program gets by default.
    target_link_options(TestSuite PRIVATE -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1MB)
endif()
add_test(NAME TestSuite COMMAND TestSuite)

# A plain C99 program: proves that impaws.h compiles as C and that the C API links and runs.
add_executable(CApiSmoke "c/c_api_smoke.c")
target_link_libraries(CApiSmoke PRIVATE impaws_c)
set_target_properties(CApiSmoke PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    LINKER_LANGUAGE CXX
)
target_compile_options(CApiSmoke PRIVATE -Wall -Wextra -pedantic -Werror)
add_test(NAME CApiSmoke COMMAND CApiSmoke)

# The C API and its wrapper against the shared library. tests/consumer does it with other compilers.
if(TARGET impaws_shared)
    add_executable(CApi "c/c_api_import.c")
    set_target_properties(CApi PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    add_executable(CppWrapper "c/wrapper.cpp")
    foreach(program IN ITEMS CApi CppWrapper)
        target_link_libraries(${program} PRIVATE impaws_shared)
        target_compile_options(${program} PRIVATE -Wall -Wextra -pedantic -Werror)
        if(WIN32)
            add_custom_command(TARGET ${program} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:impaws_shared> $<TARGET_FILE_DIR:${program}>)
        endif()
        add_test(NAME ${program} COMMAND ${program})
    endforeach()
    if(CMAKE_NM AND NOT WIN32)
        add_test(NAME CApiExports COMMAND ${CMAKE_COMMAND}
            "-DNM=${CMAKE_NM}" "-DLIBRARY=$<TARGET_FILE:impaws_shared>" "-DDYNAMIC=$<$<PLATFORM_ID:Linux>:-D>"
            "-DHEADER=${impaws_ROOT}/include/impaws/impaws.h" -P "${CMAKE_CURRENT_LIST_DIR}/c/exports.cmake")
    endif()
endif()

option(impaws_FUZZ "Build the fuzz test of the importers, with sanitizers" OFF)
if(impaws_FUZZ)
    add_executable(Fuzz "fuzz/fuzz.cpp")
    target_link_libraries(Fuzz PRIVATE libauxid impaws)
    set_target_properties(Fuzz PROPERTIES CXX_SCAN_FOR_MODULES ON)
    target_link_options(Fuzz PRIVATE -fsanitize=fuzzer)
endif()

option(impaws_COMPARE "Build the program that compares Impaws with an installed assimp" OFF)
if(impaws_COMPARE)
    find_package(assimp REQUIRED)
    add_executable(CompareAssimp "compare/assimp.cpp")
    target_link_libraries(CompareAssimp PRIVATE libauxid impaws assimp::assimp)
    set_target_properties(CompareAssimp PROPERTIES CXX_SCAN_FOR_MODULES ON)
endif()
