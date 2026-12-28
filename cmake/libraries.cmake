# What systems other than Windows need beside the code here: SDL for windows and controllers, and a part of FFmpeg for the
# movies. Both are downloaded once, and become part of the programs.

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW) # downloaded files get the time they were unpacked at
endif()
include(ExternalProject)
include(FetchContent)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
    URL_HASH SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427)
FetchContent_MakeAvailable(SDL3)

# Only what the movies are made of. It has no assembly for x86 without nasm, and they don't need it.
set(FFMPEG_FOLDER ${CMAKE_BINARY_DIR}/ffmpeg)
set(FFMPEG_LIBRARIES "")
foreach(name avformat avcodec avutil) # in the order they need each other
    list(APPEND FFMPEG_LIBRARIES ${FFMPEG_FOLDER}/lib/lib${name}.a)
endforeach()
set(FFMPEG_SYSTEM "")
if(APPLE)
    set(FFMPEG_SYSTEM --extra-cflags=-mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}
        --extra-ldflags=-mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET})
    if(CMAKE_OSX_ARCHITECTURES) # else it's for the Mac that builds it
        list(APPEND FFMPEG_SYSTEM --enable-cross-compile --target-os=darwin --arch=${CMAKE_OSX_ARCHITECTURES}
            "--extra-cflags=-arch ${CMAKE_OSX_ARCHITECTURES}" "--extra-ldflags=-arch ${CMAKE_OSX_ARCHITECTURES}")
    endif()
endif()
find_program(MAKE_PROGRAM NAMES gmake make REQUIRED)
ExternalProject_Add(ffmpeg_build
    URL https://ffmpeg.org/releases/ffmpeg-9.0.3.tar.xz
    URL_HASH SHA256=ca9648b3add91f598ae8fecdddc18d8e58adc210efff22fd14a3ed39664aa7da
    PREFIX ${CMAKE_BINARY_DIR}/ffmpeg_build
    CONFIGURE_COMMAND <SOURCE_DIR>/configure --prefix=${FFMPEG_FOLDER} --cc=${CMAKE_C_COMPILER} ${FFMPEG_SYSTEM}
        --disable-everything --disable-autodetect --disable-programs --disable-doc --disable-debug --disable-network
        --disable-avdevice --disable-avfilter --disable-swscale --disable-swresample --disable-x86asm --enable-pic
        --enable-demuxer=asf --enable-decoder=wmv3,wmav2,wmapro --enable-protocol=file
    BUILD_COMMAND ${MAKE_PROGRAM} -j4
    INSTALL_COMMAND ${MAKE_PROGRAM} install
    BUILD_BYPRODUCTS ${FFMPEG_LIBRARIES}
    LOG_CONFIGURE ON LOG_BUILD ON LOG_INSTALL ON)
file(MAKE_DIRECTORY ${FFMPEG_FOLDER}/include) # or the folder can't be named before the build has made it
add_library(ffmpeg INTERFACE)
add_dependencies(ffmpeg ffmpeg_build)
target_include_directories(ffmpeg SYSTEM INTERFACE ${FFMPEG_FOLDER}/include)
target_link_libraries(ffmpeg INTERFACE ${FFMPEG_LIBRARIES} Threads::Threads m)

# Reads and writes pictures, and draws the letters of the font that comes along.
add_library(stb STATIC ${CMAKE_SOURCE_DIR}/thirdparty/stb/stb_impl.c)
target_include_directories(stb SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/thirdparty/stb)
target_compile_options(stb PRIVATE -w)

set(FONTS
    901 ${CMAKE_SOURCE_DIR}/thirdparty/comic_neue/ComicNeue-Regular.ttf
    902 ${CMAKE_SOURCE_DIR}/thirdparty/comic_neue/ComicNeue-Bold.ttf) # by the numbers in src/platform/embedded.h
