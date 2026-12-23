cmake_minimum_required(VERSION 3.20)
project(denut LANGUAGES C CXX RC)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "denut builds as x64 only.")
endif()

if(NOT WIN32)
    message(FATAL_ERROR "Only the Win32 platform layer exists so far.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# RelWithDebInfo only inlines what's marked inline by default, which costs a lot of speed.
string(REPLACE "/Ob1" "/Ob2" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")

# Jolt Physics; whoever includes its headers must build with the same JPH_ definitions, so they're public.
file(GLOB_RECURSE JOLT_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/thirdparty/jolt/Jolt/*.cpp)
list(FILTER JOLT_SOURCES EXCLUDE REGEX "/Jolt/Compute/(DX12|VK|MTL)/")

add_library(jolt STATIC ${JOLT_SOURCES})
target_include_directories(jolt SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/thirdparty/jolt)
target_compile_definitions(jolt PUBLIC JPH_OBJECT_LAYER_BITS=32)
if(MSVC)
    target_compile_options(jolt PRIVATE /W0 /utf-8)
    target_compile_definitions(jolt PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# The sound output, and the decoder of the game's XMA sounds (part of FFmpeg, LGPL 2.1 or later).
add_library(sound_libraries STATIC
    ${CMAKE_SOURCE_DIR}/thirdparty/miniaudio/miniaudio_impl.c
    ${CMAKE_SOURCE_DIR}/thirdparty/wmapro/wmapro.cpp)
if(MSVC)
    target_compile_options(sound_libraries PRIVATE /W0 /utf-8)
endif()

include(cmake/shaders.cmake)

file(GLOB_RECURSE DENUT_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/src/*.cpp
    ${CMAKE_SOURCE_DIR}/src/*.h)

add_executable(denut ${DENUT_SOURCES}
    ${SHADER_OUTPUT}/shader_table.cpp
    ${SHADER_OUTPUT}/shaders.rc)
target_include_directories(denut PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(denut PRIVATE
    xinput jolt sound_libraries d3d11 d3d12 dxgi dxguid d3dcompiler windowscodecs mfplat mfreadwrite mfuuid shlwapi
    ws2_32 iphlpapi ole32 user32 gdi32 shell32 winmm hid cfgmgr32)
# The game looks for the content folder next to its exe, and denut_install fills the one in this folder.
set_target_properties(denut PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}
    PDB_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
if(MSVC)
    target_link_options(denut PRIVATE /ILK:${CMAKE_BINARY_DIR}/denut.ilk)
endif()

# The installer: turns the game's own files into the content folder that denut loads.
file(GLOB_RECURSE INSTALL_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/install/*.cpp
    ${CMAKE_SOURCE_DIR}/install/*.h
    ${CMAKE_SOURCE_DIR}/src/assets/types/*.cpp)

add_executable(denut_install ${INSTALL_SOURCES}
    ${SHADER_OUTPUT}/model_shaders.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/codec.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/content_index.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/json.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/model_codec.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/record_types.cpp
    ${CMAKE_SOURCE_DIR}/src/core/asset_id.cpp)
target_include_directories(denut_install PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)

if(MSVC)
    target_compile_options(denut_install PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(denut_install PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(denut PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(denut PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
