cmake_minimum_required(VERSION 3.28)

# The examples: programs of their own that show a model with different graphics APIs. They are a project of their own,
# because the library needs nothing of what is fetched here.
project(impaws-examples C CXX)
enable_testing()

# The library's own build adds it too, but only the part that reads models, so that its checks see that.
if(PROJECT_IS_TOP_LEVEL)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../libauxid" "${CMAKE_CURRENT_BINARY_DIR}/libauxid")
    auxid_setup_project()
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_BINARY_DIR}/impaws")
endif()

add_library(example-model STATIC common/example-model.cpp)
target_sources(example-model
    PUBLIC FILE_SET project_modules TYPE CXX_MODULES
        BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/common"
        FILES common/example-model.cppm
)
target_link_libraries(example-model PUBLIC libauxid iamath impaws)
set_target_properties(example-model PROPERTIES CXX_SCAN_FOR_MODULES ON)

add_subdirectory(tests)

if(NOT PROJECT_IS_TOP_LEVEL)
    return()
endif()

include(FetchContent)
FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        21866938dc8288aec83f31bb02e655a0d3847cd7
)
FetchContent_MakeAvailable(stb)
add_library(example-image STATIC common/stb_image.c)
target_include_directories(example-image SYSTEM PUBLIC "${stb_SOURCE_DIR}")

if(EMSCRIPTEN)
    # Emscripten has its own GLFW.
    add_library(glfw INTERFACE)
    target_link_options(glfw INTERFACE -sUSE_GLFW=3)
else()
    set(GLFW_BUILD_DOCS OFF)
    set(GLFW_BUILD_EXAMPLES OFF)
    set(GLFW_BUILD_TESTS OFF)
    set(GLFW_INSTALL OFF)
    FetchContent_Declare(
        glfw
        GIT_REPOSITORY https://github.com/glfw/glfw.git
        GIT_TAG        d9d6f0f1f967807ffade6598ea9a631ebaf37a56 # 3.5.1
    )
    FetchContent_MakeAvailable(glfw)
endif()

# Each example is a folder with a main.cpp and shaders. The program goes into a folder of its own too, together with the
# shaders and the model.
function(add_example name)
    cmake_parse_arguments(ARG "" "" "SHADERS;LIBRARIES" ${ARGN})
    set(folder "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/${name}")
    # The target needs another name than the library d3d11.
    set(target example-${name})
    add_executable(${target} ${name}/main.cpp)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME ${name} CXX_SCAN_FOR_MODULES ON
        RUNTIME_OUTPUT_DIRECTORY "${folder}")
    target_link_libraries(${target} PRIVATE example-model example-image glfw ${ARG_LIBRARIES})
    set(shaders)
    foreach(shader IN LISTS ARG_SHADERS)
        set(source "${CMAKE_CURRENT_SOURCE_DIR}/${name}/shaders/${shader}")
        if("Vulkan::Vulkan" IN_LIST ARG_LIBRARIES)
            set(output "${CMAKE_CURRENT_BINARY_DIR}/spirv/${name}/${shader}.spv")
            add_custom_command(OUTPUT "${output}" DEPENDS "${source}" VERBATIM
                COMMAND Vulkan::glslc --target-env=vulkan1.3 -o "${output}" "${source}")
            file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/spirv/${name}")
            set(source "${output}")
        endif()
        list(APPEND shaders "${source}")
    endforeach()
    # A target of its own, so that a change of a shader is seen without a new link.
    add_custom_target(${target}-files ALL DEPENDS ${shaders} VERBATIM
        COMMAND ${CMAKE_COMMAND} -E make_directory "${folder}/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${shaders} "${folder}/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/models/character.glb" "${folder}")
endfunction()

if(EMSCRIPTEN)
    add_example(webgpu SHADERS mesh.wgsl)
    set_target_properties(example-webgpu PROPERTIES OUTPUT_NAME index SUFFIX .html)
    # The search for modules does not know the option of the port, so it gets the folders themselves.
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" --use-port=emdawnwebgpu --cflags
        OUTPUT_VARIABLE webgpu_flags OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "/[^ ]*emdawnwebgpu[^ ]*/include" webgpu_folders "${webgpu_flags}")
    target_include_directories(example-webgpu SYSTEM PRIVATE ${webgpu_folders})
    target_compile_options(example-webgpu PRIVATE --use-port=emdawnwebgpu)
    # The page has the model and the shader in it. ASYNCIFY lets the program wait for the browser.
    set(page "${CMAKE_CURRENT_SOURCE_DIR}/webgpu/page.html")
    target_link_options(example-webgpu PRIVATE --use-port=emdawnwebgpu -sASYNCIFY -sALLOW_MEMORY_GROWTH -sSTACK_SIZE=1MB
        "SHELL:--shell-file '${page}'"
        "SHELL:--embed-file '${CMAKE_CURRENT_SOURCE_DIR}/models/character.glb@/character.glb'"
        "SHELL:--embed-file '${CMAKE_CURRENT_SOURCE_DIR}/webgpu/shaders@/shaders'")
    set_property(TARGET example-webgpu PROPERTY LINK_DEPENDS "${page}" "${CMAKE_CURRENT_SOURCE_DIR}/webgpu/shaders/mesh.wgsl")
    return()
endif()

find_package(OpenGL REQUIRED)
add_example(opengl SHADERS mesh.vert mesh.frag LIBRARIES OpenGL::GL)
add_example(opengl-skeletal-animation SHADERS mesh.vert mesh.frag LIBRARIES OpenGL::GL)

find_package(Vulkan COMPONENTS glslc)
if(Vulkan_FOUND AND TARGET Vulkan::glslc)
    FetchContent_Declare(
        VulkanMemoryAllocator
        GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
        GIT_TAG        0f1a757da579831283413295cc7f3b47eb521c77 # v3.5.0
    )
    FetchContent_MakeAvailable(VulkanMemoryAllocator)
    add_library(example-vma STATIC vulkan/vma.cpp)
    target_include_directories(example-vma SYSTEM PUBLIC "${vulkanmemoryallocator_SOURCE_DIR}/include")
    target_link_libraries(example-vma PUBLIC Vulkan::Vulkan)

    add_example(vulkan SHADERS mesh.vert mesh.frag LIBRARIES example-vma Vulkan::Vulkan)
    add_example(vulkan-skeletal-animation SHADERS mesh.vert mesh.frag LIBRARIES example-vma Vulkan::Vulkan)
else()
    message(STATUS "There is no Vulkan SDK with glslc, so the Vulkan examples are left out")
endif()

if(WIN32)
    add_example(d3d11 SHADERS mesh.hlsl LIBRARIES d3d11 dxgi d3dcompiler)
    add_example(d3d12 SHADERS mesh.hlsl LIBRARIES d3d12 dxgi d3dcompiler)
endif()
