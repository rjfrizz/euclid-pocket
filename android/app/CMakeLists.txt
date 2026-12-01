cmake_minimum_required(VERSION 3.18)
project(euclidpocket C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# SDL2, as a shared library (libSDL2.so, loaded by SDLActivity).
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
add_subdirectory(${SDL2_SRC} sdl2)

set(POCKET ${CMAKE_CURRENT_SOURCE_DIR}/../..)

# The app: libmain.so, its SDL_main called from SDLActivity.
add_library(main SHARED
    ${POCKET}/src/main_sdl.cpp
    ${POCKET}/src/sdl_canvas.cpp
    ${POCKET}/src/ui.cpp
    ${POCKET}/src/player.cpp
    ${POCKET}/src/sound.cpp
    ${POCKET}/src/fx.cpp
    ${POCKET}/src/samples.cpp
    ${POCKET}/src/midi.cpp
    ${POCKET}/src/synth.cpp
    ${POCKET}/src/library.cpp
    ${POCKET}/src/tsf_impl.cpp
    ${ENGINE_DIR}/euclid/euclidEngine.cpp
    ${ENGINE_DIR}/euclid/euclidSets.cpp)
target_include_directories(main PRIVATE ${POCKET}/src ${POCKET}/external ${ENGINE_DIR} ${SDL2_SRC}/include)
target_compile_options(main PRIVATE -O2 -Wall -Wno-unused-function)
target_link_libraries(main SDL2 log android amidi)
