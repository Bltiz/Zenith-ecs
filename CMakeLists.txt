cmake_minimum_required(VERSION 3.20)
project(ZenithECS VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Core — header-only interface target
# Other CMake projects can do:  add_subdirectory(zenith-ecs)
#                                target_link_libraries(myapp PRIVATE zenith_ecs)
# ---------------------------------------------------------------------------
add_library(zenith_ecs INTERFACE)
target_include_directories(zenith_ecs INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_compile_features(zenith_ecs INTERFACE cxx_std_20)

find_package(Threads REQUIRED)
target_link_libraries(zenith_ecs INTERFACE Threads::Threads)

# ---------------------------------------------------------------------------
# Optional sub-projects
# ---------------------------------------------------------------------------
option(ZENITH_BUILD_TESTS     "Build unit tests"             ON)
option(ZENITH_BUILD_EXAMPLES  "Build example programs"       ON)
option(ZENITH_BUILD_TOOLS     "Build asset pipeline tools"   OFF)

if(ZENITH_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(ZENITH_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(ZENITH_BUILD_TOOLS)
    add_subdirectory(tools)
endif()

# ---------------------------------------------------------------------------
# Install rules (optional — for cmake --install)
# ---------------------------------------------------------------------------
include(GNUInstallDirs)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(TARGETS zenith_ecs EXPORT ZenithECSTargets)
install(EXPORT ZenithECSTargets
    FILE ZenithECSConfig.cmake
    NAMESPACE ZenithECS::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ZenithECS
)
