#
# Nations Revenge — engine configuration and game target.
#
# rbfx is consumed as a source subdirectory, so no prebuilt SDK is required:
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
#   cmake --build build
#
cmake_minimum_required (VERSION 3.25)

project (NationsRevenge C CXX)

set (CMAKE_CXX_STANDARD 17)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

set (CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set (CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set (CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# Location of the rbfx checkout. Override with -DRBFX_DIR=/path/to/rbfx.
set (RBFX_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../rbfx" CACHE PATH "Path to the rbfx source checkout")
if (NOT EXISTS "${RBFX_DIR}/CMakeLists.txt")
    message (FATAL_ERROR "rbfx was not found in '${RBFX_DIR}'. Pass -DRBFX_DIR=<path to rbfx checkout>.")
endif ()
message (STATUS "Using rbfx from ${RBFX_DIR}")

# ---------------------------------------------------------------------------------------
# Engine configuration. Must be set before add_subdirectory(rbfx).
# Only the subsystems this game uses are enabled; every one of them is build time and
# binary size we do not get back.
# ---------------------------------------------------------------------------------------
set (URHO3D_ENABLE_ALL            OFF CACHE BOOL "" FORCE)

set (URHO3D_PHYSICS               ON  CACHE BOOL "" FORCE)    # bodies, shapes, raycasts
set (URHO3D_NAVIGATION            ON  CACHE BOOL "" FORCE)    # pathfinding for ground AI
set (URHO3D_LOGGING               ON  CACHE BOOL "" FORCE)
set (URHO3D_THREADING             ON  CACHE BOOL "" FORCE)

set (URHO3D_NETWORK               OFF CACHE BOOL "" FORCE)    # single player, by design
set (URHO3D_IK                    OFF CACHE BOOL "" FORCE)
set (URHO3D_GLOW                  OFF CACHE BOOL "" FORCE)
set (URHO3D_URHO2D                OFF CACHE BOOL "" FORCE)
set (URHO3D_PHYSICS2D             OFF CACHE BOOL "" FORCE)
set (URHO3D_RMLUI                 OFF CACHE BOOL "" FORCE)
set (URHO3D_PARTICLE_GRAPH        OFF CACHE BOOL "" FORCE)
set (URHO3D_ACTIONS               OFF CACHE BOOL "" FORCE)
set (URHO3D_PROFILING             OFF CACHE BOOL "" FORCE)
set (URHO3D_FILEWATCHER           OFF CACHE BOOL "" FORCE)
set (URHO3D_WEBP                  OFF CACHE BOOL "" FORCE)
set (URHO3D_XR                    OFF CACHE BOOL "" FORCE)
set (URHO3D_CSHARP                OFF CACHE BOOL "" FORCE)
set (URHO3D_PLUGINS               OFF CACHE BOOL "" FORCE)
set (URHO3D_TESTING               OFF CACHE BOOL "" FORCE)
set (URHO3D_PACKAGING             OFF CACHE BOOL "" FORCE)

# OpenGL backend only: the shader translator's dependencies are heavy and unused here.
set (URHO3D_SHADER_TRANSLATOR     OFF CACHE BOOL "" FORCE)
set (URHO3D_SHADER_OPTIMIZER      OFF CACHE BOOL "" FORCE)

# The game provides its own main(); no editor, player, tools or samples.
set (URHO3D_EDITOR                OFF CACHE BOOL "" FORCE)
set (URHO3D_PLAYER                OFF CACHE BOOL "" FORCE)
set (URHO3D_EXTRAS                OFF CACHE BOOL "" FORCE)
set (URHO3D_TOOLS                 OFF CACHE BOOL "" FORCE)
set (URHO3D_SAMPLES               OFF CACHE BOOL "" FORCE)
set (URHO3D_NO_EDITOR_PLAYER_EXE  ON  CACHE BOOL "" FORCE)

set (CMAKE_SKIP_INSTALL_RULES ON)

# ccache, when present, is what makes a private build directory affordable — which is what a
# subagent needs. Without it every isolated build recompiles the whole engine.
find_program (CCACHE_PROGRAM ccache)
# Always normalises the launcher to the wrapper below, so a stale cached value (a bare
# /usr/bin/ccache from an earlier configure) cannot survive a change here.
if (CCACHE_PROGRAM)
    # Launched through a wrapper that keeps the cache inside the project: ccache's default
    # location under HOME is not writable in every environment, and that fails the build
    # rather than merely missing the cache.
    set (NR_CCACHE_LAUNCHER "${CMAKE_CURRENT_SOURCE_DIR}/Script/ccache.sh")
    if (EXISTS "${NR_CCACHE_LAUNCHER}")
        set (CMAKE_C_COMPILER_LAUNCHER   "${NR_CCACHE_LAUNCHER}" CACHE STRING "" FORCE)
        set (CMAKE_CXX_COMPILER_LAUNCHER "${NR_CCACHE_LAUNCHER}" CACHE STRING "" FORCE)
    else ()
        set (CMAKE_C_COMPILER_LAUNCHER   "${CCACHE_PROGRAM}" CACHE STRING "" FORCE)
        set (CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}" CACHE STRING "" FORCE)
    endif ()
    message (STATUS "Using ccache: ${CCACHE_PROGRAM}")
endif ()

add_subdirectory (${RBFX_DIR} ${CMAKE_BINARY_DIR}/rbfx)

# ---------------------------------------------------------------------------------------
# The game.
# ---------------------------------------------------------------------------------------
file (GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h)

add_executable (${PROJECT_NAME} ${GAME_SOURCES})
target_include_directories (${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_compile_definitions (${PROJECT_NAME} PRIVATE NR_PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries (${PROJECT_NAME} PRIVATE Urho3D)

# ---------------------------------------------------------------------------------------
# tools/assetcook — headless .glb -> .mdl/.ani converter, used by the asset pipeline.
# Sources are globbed so the tool can grow without touching this file.
# ---------------------------------------------------------------------------------------
file (GLOB ASSETCOOK_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/assetcook/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/assetcook/*.h)
if (ASSETCOOK_SOURCES)
    add_executable (assetcook ${ASSETCOOK_SOURCES})
    target_include_directories (assetcook PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
    target_compile_definitions (assetcook PRIVATE NR_PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries (assetcook PRIVATE Urho3D)
endif ()
