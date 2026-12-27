cmake_minimum_required(VERSION 3.28)

# The desktop app: the web app of ../build-web.sh in a LaVista window.
project(impaws-viewer-desktop C CXX)
if(APPLE)
    enable_language(OBJC OBJCXX)
endif()

set(IMPAWS_VIEWER_WEB "${CMAKE_CURRENT_SOURCE_DIR}/../out/web" CACHE PATH "The web app that build-web.sh made")
if(NOT EXISTS "${IMPAWS_VIEWER_WEB}/index.html")
    message(FATAL_ERROR "There is no web app in ${IMPAWS_VIEWER_WEB}. Run build-web.sh first, or set IMPAWS_VIEWER_WEB")
endif()

include(FetchContent)
FetchContent_Declare(
    LaVista
    GIT_REPOSITORY https://github.com/auxid-org/lavista.git
    GIT_TAG        f60e386
)
FetchContent_MakeAvailable(LaVista)
auxid_setup_project()

add_executable(impaws-viewer main.cpp)
target_link_libraries(impaws-viewer PRIVATE LaVista)
set_target_properties(impaws-viewer PROPERTIES CXX_SCAN_FOR_MODULES ON)
if(WIN32)
    set_target_properties(impaws-viewer PROPERTIES WIN32_EXECUTABLE ON)
endif()

# Always, because a step after linking would miss changes of the web app.
add_custom_target(impaws-viewer-web ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${IMPAWS_VIEWER_WEB}" "$<TARGET_FILE_DIR:impaws-viewer>/impaws-viewer-web"
    COMMENT "Copying the web app"
)
