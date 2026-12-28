add_library(impaws STATIC
    cpp/impaws.cpp
    cpp/scene.cpp
    cpp/images/blocks.cpp
    cpp/images/dds.cpp
    cpp/images/decode.cpp
    cpp/images/etc1s.cpp
    cpp/images/ktx2.cpp
    cpp/images/uastc.cpp
    cpp/images/zstd.cpp
    cpp/images/pixels.cpp
    cpp/process/bake.cpp
    cpp/process/convert.cpp
    cpp/process/flatten.cpp
    cpp/process/merge.cpp
    cpp/process/mesh.cpp
    cpp/process/normals.cpp
    cpp/process/optimize.cpp
    cpp/process/place.cpp
    cpp/process/process.cpp
    cpp/process/tangents.cpp
    cpp/process/weld.cpp
    cpp/exporters/common.cpp
    cpp/exporters/gltf.cpp
    cpp/exporters/json.cpp
    cpp/exporters/obj.cpp
    cpp/exporters/ply.cpp
    cpp/exporters/stl.cpp
    cpp/importers/common.cpp
    cpp/importers/draco.cpp
    cpp/importers/fbx.cpp
    cpp/importers/fbx_cache.cpp
    cpp/importers/fbx_parse.cpp
    cpp/importers/files.cpp
    cpp/importers/gltf.cpp
    cpp/importers/gltf_parse.cpp
    cpp/importers/gltf_unpack.cpp
    cpp/importers/obj.cpp
    cpp/importers/ply.cpp
    cpp/importers/stl.cpp
    cpp/importers/text.cpp
    cpp/importers/validate.cpp
)

target_sources(impaws
    PUBLIC FILE_SET project_modules TYPE CXX_MODULES
        BASE_DIRS "${CMAKE_CURRENT_LIST_DIR}/modules"
        FILES
            modules/impaws-definitions.cppm
            modules/impaws-arena.cppm
            modules/impaws-scene.cppm
            modules/impaws-importers.cppm
            modules/impaws-draco.cppm
            modules/impaws-exporters.cppm
            modules/impaws-fbx.cppm
            modules/impaws-gltf.cppm
            modules/impaws-images.cppm
            modules/impaws-process.cppm
            modules/impaws.cppm
)

target_include_directories(impaws PUBLIC
    "$<BUILD_INTERFACE:${impaws_ROOT}/include>"
)

# Other people's code: its warnings are not ours to fix, and only Impaws' own files see its headers.
set(impaws_VENDOR "${impaws_ROOT}/vendor/cgltf.c" "${impaws_ROOT}/vendor/images.c" "${impaws_ROOT}/vendor/ufbx.c")
target_sources(impaws PRIVATE ${impaws_VENDOR})
set_source_files_properties(${impaws_VENDOR} PROPERTIES COMPILE_OPTIONS "-w")
target_include_directories(impaws SYSTEM PRIVATE "${impaws_ROOT}/vendor/cgltf" "${impaws_ROOT}/vendor/stb"
    "${impaws_ROOT}/vendor/ufbx" "${impaws_ROOT}/vendor/wuffs/release/c" "${impaws_CORRECTED}")

target_link_libraries(impaws PUBLIC libauxid iamath PRIVATE meshoptimizer)
set_target_properties(impaws PROPERTIES CXX_SCAN_FOR_MODULES ON)

# The C API: a thin shim over the C++ API, with every symbol hidden except IMPAWS_API ones.
add_library(impaws_c STATIC
    cpp/impaws_c.cpp
)

target_compile_definitions(impaws_c PRIVATE IMPAWS_BUILDING_LIBRARY)
target_include_directories(impaws_c PRIVATE "${CMAKE_CURRENT_LIST_DIR}/hpp")
target_link_libraries(impaws_c PUBLIC impaws)
set_target_properties(impaws_c PROPERTIES
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    CXX_SCAN_FOR_MODULES ON
)

# The C API as a shared library, with everything it needs inside. Programs of any C or C++ compiler can use it.
if(impaws_BUILD_SHARED_C)
    file(STRINGS "${impaws_ROOT}/include/impaws/impaws.h" impaws_VERSION_LINES
        REGEX "#define IMPAWS_VERSION_(MAJOR|MINOR|PATCH) [0-9]+")
    string(REGEX MATCHALL "[0-9]+" impaws_VERSION "${impaws_VERSION_LINES}")
    list(JOIN impaws_VERSION "." impaws_VERSION)

    auxid_add_c_library(impaws_shared
        NAME impaws
        PREFIX impaws_
        VERSION ${impaws_VERSION}
        SOURCES cpp/impaws_c.cpp
        INCLUDE_DIR "${impaws_ROOT}/include"
        HEADERS impaws/impaws.h impaws/impaws.hpp
        LINK impaws libauxid
    )
    target_include_directories(impaws_shared PRIVATE "${CMAKE_CURRENT_LIST_DIR}/hpp")
endif()
