cmake_minimum_required(VERSION 3.20)

set(CMAKE_OSX_DEPLOYMENT_TARGET 13.3 CACHE STRING "") # for Macs only
project(denut LANGUAGES C CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "denut builds for 64-bit processors only.")
endif()

if(NOT MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang") # see Vec4 in src/core/math.h
    message(FATAL_ERROR "denut builds with Clang here: add -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# What a system does its own way is in files whose names say so; those of the others are left out.
if(WIN32)
    enable_language(RC)
    set(OTHERS_FILES "_(posix|sdl|ffmpeg|stb|spirv)\\.(cpp|h)$")
else()
    set(OTHERS_FILES "_(win32|d3d12)\\.(cpp|h)$")
endif()

# RelWithDebInfo only inlines what's marked inline by default, which costs a lot of speed.
string(REPLACE "/Ob1" "/Ob2" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")

# How the port's own code is compiled. The game reads the same memory as several types and lets numbers run over, which
# Visual C++ allows and the other compilers have to be told to.
function(denut_set_options target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        # The last is about the C library's own functions, which are all that there is on every system.
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target} PRIVATE -fno-strict-aliasing -fwrapv -fsigned-char -ffp-contract=off
            -fno-delete-null-pointer-checks -fno-finite-loops -fmax-type-align=8
            $<$<COMPILE_LANGUAGE:CXX>:-Wno-invalid-offsetof>)
    endif()
endfunction()

find_package(Threads REQUIRED)
if(NOT WIN32)
    enable_language(ASM)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    include(cmake/embed.cmake)
    include(cmake/libraries.cmake)
endif()
if(APPLE)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include \"${CMAKE_SOURCE_DIR}/src/platform/thread_stack_mac.h\">")
endif()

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
else()
    target_compile_options(jolt PRIVATE -w)
    target_link_libraries(jolt PUBLIC Threads::Threads)
endif()

# The sound output, and the decoder of the game's XMA sounds (part of FFmpeg, LGPL 2.1 or later).
add_library(sound_libraries STATIC
    ${CMAKE_SOURCE_DIR}/thirdparty/miniaudio/miniaudio_impl.c
    ${CMAKE_SOURCE_DIR}/thirdparty/wmapro/wmapro.cpp)
if(MSVC)
    target_compile_options(sound_libraries PRIVATE /W0 /utf-8)
else()
    target_compile_options(sound_libraries PRIVATE -w)
    target_link_libraries(sound_libraries PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

# Lua, for the mods' scripts, as C++ so that its errors are exceptions and clean up after themselves. Left out is what
# reaches files, other programs and Lua's own insides, as mods come from anyone.
file(GLOB LUA_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/thirdparty/lua-5.4.7/src/*.c)
list(FILTER LUA_SOURCES EXCLUDE REGEX "/(lua|luac|linit|liolib|loslib|loadlib|ldblib)\\.c$")
set_source_files_properties(${LUA_SOURCES} PROPERTIES LANGUAGE CXX)
add_library(lua STATIC ${LUA_SOURCES})
target_include_directories(lua SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/thirdparty/lua-5.4.7/src)
if(MSVC)
    target_compile_options(lua PRIVATE /W0 /utf-8)
else()
    target_compile_options(lua PRIVATE -w)
endif()

# RexLiveless: the guide, its accounts and the online service, with Dear ImGui to draw it. The guide has its pictures and
# fonts in it, as lists of bytes that are made here.
set(REXLIVELESS ${CMAKE_SOURCE_DIR}/thirdparty/rexliveless)
set(REXLIVELESS_BYTES ${CMAKE_BINARY_DIR}/rexliveless)
file(GLOB_RECURSE REXLIVELESS_ASSETS CONFIGURE_DEPENDS ${REXLIVELESS}/assets/*.png ${REXLIVELESS}/assets/*.ttf)
foreach(asset ${REXLIVELESS_ASSETS})
    file(RELATIVE_PATH name ${REXLIVELESS}/assets ${asset})
    set(bytes ${REXLIVELESS_BYTES}/${name}.inc)
    if(NOT EXISTS ${bytes} OR ${asset} IS_NEWER_THAN ${bytes})
        file(READ ${asset} hex HEX)
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
        file(WRITE ${bytes} "${hex}\n")
    endif()
endforeach()
file(GLOB REXLIVELESS_SOURCES CONFIGURE_DEPENDS
    ${REXLIVELESS}/src/*.cpp ${REXLIVELESS}/src/*.h ${CMAKE_SOURCE_DIR}/thirdparty/imgui/*.cpp)
add_library(rexliveless STATIC ${REXLIVELESS_SOURCES})
target_include_directories(rexliveless SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/thirdparty/imgui ${REXLIVELESS}/src)
target_include_directories(rexliveless SYSTEM PRIVATE
    ${REXLIVELESS} ${CMAKE_SOURCE_DIR}/thirdparty ${REXLIVELESS_BYTES})
if(MSVC)
    target_compile_options(rexliveless PRIVATE /W0 /utf-8 /bigobj)
    target_compile_definitions(rexliveless PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(rexliveless PUBLIC comdlg32 ole32 winhttp)
else()
    target_compile_options(rexliveless PRIVATE -w)
    target_link_libraries(rexliveless PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
endif()

include(cmake/shaders.cmake)

file(GLOB_RECURSE DENUT_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/src/*.cpp
    ${CMAKE_SOURCE_DIR}/src/*.h)
list(FILTER DENUT_SOURCES EXCLUDE REGEX "${OTHERS_FILES}")
list(FILTER DENUT_SOURCES EXCLUDE REGEX "/platform/letters") # the installer's
if(NOT DENUT_VULKAN) # Metal's shaders are still described by the SPIR-V that they're made of, so what reads that stays
    list(FILTER DENUT_SOURCES EXCLUDE REGEX "/render/([a-z_]+_vulkan|vulkan_(api|objects|recording|states|window)[a-z0-9_]*)\\.(cpp|h)$")
endif()
if(NOT DENUT_METAL)
    list(FILTER DENUT_SOURCES EXCLUDE REGEX "_metal\\.(cpp|h)$")
endif()

add_executable(denut ${DENUT_SOURCES}
    ${SHADER_OUTPUT}/shader_table.cpp)
denut_set_options(denut)
target_include_directories(denut PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_include_directories(denut SYSTEM PRIVATE ${VULKAN_HEADERS})
target_link_libraries(denut PRIVATE jolt sound_libraries lua rexliveless)
if(DENUT_METAL)
    set(DENUT_METAL_CPP ${CMAKE_SOURCE_DIR}/thirdparty/metal-cpp CACHE PATH "Apple's C++ headers for Metal")
    target_compile_definitions(denut PRIVATE DENUT_METAL)
    target_include_directories(denut SYSTEM PRIVATE ${DENUT_METAL_CPP})
endif()
if(APPLE)
    target_link_libraries(denut PRIVATE
        "-framework Metal" "-framework QuartzCore" "-framework Foundation" "-framework CoreGraphics")
endif()
if(WIN32)
    target_sources(denut PRIVATE ${SHADER_OUTPUT}/shaders.rc)
    target_link_libraries(denut PRIVATE
        xinput d3d12 dxgi dxguid d3dcompiler windowscodecs mfplat mfreadwrite mfuuid shlwapi
        ws2_32 iphlpapi ole32 user32 gdi32 shell32 winmm hid cfgmgr32)
else()
    denut_embed(denut ${SHADER_EMBEDDED})
    target_link_libraries(denut PRIVATE SDL3::SDL3-static ffmpeg stb)
endif()
# The game looks for the content folder next to its exe, and denut_install fills the one in this folder.
set_target_properties(denut PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}
    PDB_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
if(MSVC)
    # A smaller exe is read faster at a cold start. Folding would give functions the same address, and the game compares them.
    target_link_options(denut PRIVATE /INCREMENTAL:NO /OPT:REF /OPT:NOICF)
    # Without a console window behind the game's, but still with a plain main.
    target_link_options(denut PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
endif()

# The installer: turns the game's own files into the content folder that denut loads.
file(GLOB_RECURSE INSTALL_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/install/*.cpp
    ${CMAKE_SOURCE_DIR}/install/*.h
    ${CMAKE_SOURCE_DIR}/src/assets/loaders/*.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/types/*.cpp)
list(FILTER INSTALL_SOURCES EXCLUDE REGEX "${OTHERS_FILES}")
set(INSTALL_PICTURES ${CMAKE_SOURCE_DIR}/install/gui/pictures)
if(WIN32)
    list(APPEND INSTALL_SOURCES
        ${CMAKE_SOURCE_DIR}/install/gui/resources.rc
        ${CMAKE_SOURCE_DIR}/install/gui/denut_install.manifest)
    file(GLOB INSTALL_PICTURE_FILES CONFIGURE_DEPENDS ${INSTALL_PICTURES}/*.png)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/install/gui/resources.rc PROPERTIES
        OBJECT_DEPENDS "${INSTALL_PICTURE_FILES}")
else()
    list(APPEND INSTALL_SOURCES
        ${CMAKE_SOURCE_DIR}/src/core/string_util.cpp
        ${CMAKE_SOURCE_DIR}/src/platform/embedded_posix.cpp
        ${CMAKE_SOURCE_DIR}/src/platform/letters_stb.cpp
        ${CMAKE_SOURCE_DIR}/src/platform/storage_posix.cpp)
endif()

add_executable(denut_install ${INSTALL_SOURCES}
    ${SHADER_OUTPUT}/model_shaders.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/codec.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/content_index.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/json.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/loader.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/model_codec.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/mods.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/pack.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/record_types.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/textures.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/wave_bank_layout.cpp
    ${CMAKE_SOURCE_DIR}/src/core/asset_id.cpp
    ${CMAKE_SOURCE_DIR}/src/core/packed_bytes.cpp
    ${CMAKE_SOURCE_DIR}/src/physics/mesh_store.cpp)
denut_set_options(denut_install)
target_include_directories(denut_install PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(denut_install PRIVATE jolt)
if(WIN32)
    target_link_libraries(denut_install PRIVATE d2d1 dwrite windowscodecs ole32 user32 shell32)
else()
    denut_embed(denut_install ${FONTS} # by the numbers in install/gui/resources.h
        101 ${INSTALL_PICTURES}/background.png
        102 ${INSTALL_PICTURES}/logo.png
        103 ${INSTALL_PICTURES}/gear_top.png
        104 ${INSTALL_PICTURES}/gear_middle.png
        105 ${INSTALL_PICTURES}/gear_corner.png)
    target_link_libraries(denut_install PRIVATE SDL3::SDL3-static stb)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(cmake/appimage.cmake)
endif()
