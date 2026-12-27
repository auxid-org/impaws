cmake_minimum_required(VERSION 3.28)

# The library for the Python package. pip runs this through scikit-build-core.
set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT CMAKE_TOOLCHAIN_FILE)
    cmake_host_system_information(RESULT system QUERY OS_NAME)
    cmake_host_system_information(RESULT machine QUERY OS_PLATFORM)
    string(TOLOWER "${system}-${machine}" host)
    if(host MATCHES "^(macos|darwin).*-arm64$")
        set(toolchain arm64-darwin-clang)
    elseif(host MATCHES "^(macos|darwin)")
        set(toolchain x64-darwin-clang)
    elseif(host MATCHES "^windows.*-(amd64|x86_64)$")
        set(toolchain x64-windows-clang)
    elseif(host MATCHES "^linux-x86_64$")
        set(toolchain x64-linux-clang)
    elseif(host MATCHES "^linux-(aarch64|arm64)$")
        set(toolchain arm64-linux-native-clang)
    else()
        message(FATAL_ERROR "There is no build of impaws for ${host}")
    endif()
    set(CMAKE_TOOLCHAIN_FILE "${root}/libauxid/cmake/toolchains/${toolchain}.cmake")
endif()

# Python names the compiler of Apple, which cannot build this.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" OR toolchain MATCHES "darwin")
    set(llvm "$ENV{AUXID_LLVM_ROOT}")
    if(NOT llvm)
        set(llvm /opt/homebrew/opt/llvm)
    endif()
    set(CMAKE_C_COMPILER "${llvm}/bin/clang" CACHE FILEPATH "" FORCE)
    set(CMAKE_CXX_COMPILER "${llvm}/bin/clang++" CACHE FILEPATH "" FORCE)
endif()

project(impaws-python C CXX)

add_subdirectory("${root}/libauxid" libauxid)
auxid_setup_project()
set(impaws_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(impaws_BUILD_SHARED_C ON CACHE BOOL "" FORCE)
add_subdirectory("${root}" impaws)

# A package has no links, so there is only the file itself.
install(FILES "$<TARGET_FILE:impaws_shared>" DESTINATION impaws COMPONENT impaws_python)
