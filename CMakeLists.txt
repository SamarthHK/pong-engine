cmake_minimum_required(VERSION 4.3)
project(pong)
set(CMAKE_CXX_STANDARD 20)

add_subdirectory(pybind11)
pybind11_add_module(pong_module
        src/bindings/pong_module.cpp
        src/game.cpp
)
target_include_directories(pong_module PRIVATE src)
option(PONG_ENABLE_STEP_TEST_HOOKS "Enable the step latch for Python concurrency tests" OFF)
if(PONG_ENABLE_STEP_TEST_HOOKS)
    target_compile_definitions(pong_module PRIVATE PONG_ENABLE_STEP_TEST_HOOKS)
endif()

enable_testing()
add_executable(pong_physics_test tests/game_physics.cpp src/game.cpp)
target_include_directories(pong_physics_test PRIVATE src)
add_test(NAME pong_physics_test COMMAND pong_physics_test)

add_executable(pong src/main.cpp
        src/state_files/player_data.h
        src/state_files/ball_data.h
        src/state_files/umbrella_header.h
        src/state_files/field_data.h
        src/state_files/physics_data.h
        src/state_files/field_data.h
        src/game.cpp
        src/game.h
        src/move.h
		src/state_files/wall.h
)
find_package(SFML 3.0.2 REQUIRED COMPONENTS Graphics)
target_link_libraries(pong SFML::Graphics)
