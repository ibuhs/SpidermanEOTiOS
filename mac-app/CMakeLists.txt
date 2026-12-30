# Windowed macOS build of the translated game. stage.py copies this file and main.cpp into the
# staging directory, next to the manifest and generated code, and that directory is the source tree.

cmake_minimum_required(VERSION 3.25)
project(spidermaneot LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(rexglue 0.13.1 REQUIRED CONFIG)
rexglue_project(spidermaneot OUTPUT_DIR generated/default)

add_executable(spidermaneot src/main.cpp src/input_script.cpp src/test_commands.cpp src/game_fixes.cpp src/cheats.cpp)
rexglue_setup_target(spidermaneot)
# Hooks replacing functions in the game module's generated code (game-fixes/).
target_sources(spidermaneot_gamelogic PRIVATE src/gamelogic_fixes.cpp)
# input_script.cpp drives a virtual SDL gamepad; SDL3 comes with the SDK.
target_link_libraries(spidermaneot PRIVATE "${rexglue_DIR}/../../libSDL3.dylib" objc "-framework Foundation")
target_compile_definitions(spidermaneot PRIVATE SPIDERMANEOT_TEST_COMMANDS)
