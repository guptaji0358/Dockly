cmake_minimum_required(VERSION 3.25)
project(Dockly VERSION 1.0.0 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Concurrent Sql Svg Qml Quick QuickControls2 ShaderTools GuiPrivate Multimedia)
qt_standard_project_setup()

# Windows file properties (Company, Copyright, Trademark ...) for an executable target.
function(lh_add_version_info target description)
    set(RC_NAME ${target})
    set(RC_DESCRIPTION ${description})
    configure_file(${CMAKE_SOURCE_DIR}/scripts/CMake/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/${target}.rc @ONLY)
    target_sources(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/${target}.rc)
endfunction()

option(DOCKLY_NATIVE "Add the hardware bridge to the Rust layer (scripts/Rust itself is always built; needs cargo)" OFF)

enable_testing()
add_subdirectory(scripts/Cpp cpp)   # second argument: keep the build tree layout
add_subdirectory(scripts/Qml qml)
