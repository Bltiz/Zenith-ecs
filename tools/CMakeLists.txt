# Tools require Raylib 5.5 for image/audio decoding (no window needed).
# Enable with:  cmake -DZENITH_BUILD_TOOLS=ON ...

find_package(raylib 5.5 QUIET)

if(NOT raylib_FOUND)
    message(STATUS "Raylib not found — skipping tools. "
                   "Install raylib 5.5 and re-run cmake with -DZENITH_BUILD_TOOLS=ON")
    return()
endif()

add_executable(ztex_pack   ztex_pack.cpp)
add_executable(zsound_pack zsound_pack.cpp)

foreach(tool IN ITEMS ztex_pack zsound_pack)
    target_compile_features(${tool} PRIVATE cxx_std_20)
    target_link_libraries  (${tool} PRIVATE raylib)
endforeach()
