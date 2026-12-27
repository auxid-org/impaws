cmake_minimum_required(VERSION 3.28)

# The library as WebAssembly, and dist/, which is all of the package. `npm run build` does it.
project(impaws-js C CXX)

add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../libauxid" libauxid)
auxid_setup_project()
set(impaws_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../.." impaws)

set(DIST "${CMAKE_CURRENT_SOURCE_DIR}/dist")
add_executable(impaws-wasm src/layout.c)
target_link_libraries(impaws-wasm PRIVATE impaws_c)
set_target_properties(impaws-wasm PROPERTIES
    OUTPUT_NAME impaws SUFFIX ".mjs" LINKER_LANGUAGE CXX RUNTIME_OUTPUT_DIRECTORY "${DIST}"
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/exports.txt"
)
target_link_options(impaws-wasm PRIVATE
    --no-entry
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sENVIRONMENT=web,worker,node
    -sALLOW_MEMORY_GROWTH=1
    -sMAXIMUM_MEMORY=4GB
    -sSTACK_SIZE=1MB
    -sALLOW_TABLE_GROWTH=1
    -sFILESYSTEM=0
    "-sEXPORTED_FUNCTIONS=@${CMAKE_CURRENT_SOURCE_DIR}/src/exports.txt"
    -sEXPORTED_RUNTIME_METHODS=HEAPU8,addFunction
)

foreach(file IN ITEMS index.js index.d.ts memory.js records.js records.d.ts)
    add_custom_command(OUTPUT "${DIST}/${file}"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/src/${file}" "${DIST}/${file}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/${file}")
    list(APPEND files "${DIST}/${file}")
endforeach()
add_custom_target(impaws-dist ALL DEPENDS ${files})
