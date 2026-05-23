find_package(Threads REQUIRED)

# test_ecs_core — unit tests for Registry, EventBus, and SpatialGrid.
# No external dependencies beyond the standard library.
add_executable(test_ecs_core test_ecs_core.cpp)
target_link_libraries(test_ecs_core PRIVATE zenith_ecs)

add_test(NAME ECSCore COMMAND test_ecs_core)
