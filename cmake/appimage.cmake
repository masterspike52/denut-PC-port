# The target denut_appimage: the game and its installer as one file, for every Linux that's as new as the one it's made on.
# It's the AppImage project's runtime with a file system behind it, which mksquashfs of squashfs-tools makes.

find_program(MKSQUASHFS mksquashfs)
if(NOT MKSQUASHFS OR NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
    message(STATUS "denut_appimage is left out: it needs squashfs-tools and a 64-bit Intel or AMD system.")
    return()
endif()

set(APPIMAGE_RUNTIME ${CMAKE_BINARY_DIR}/appimage/runtime)
file(DOWNLOAD https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 ${APPIMAGE_RUNTIME}
    EXPECTED_HASH SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d)

set(APPIMAGE_FOLDER ${CMAKE_BINARY_DIR}/appimage/AppDir)
set(APPIMAGE_LICENSES ${APPIMAGE_FOLDER}/usr/share/licenses/denut)
set(APPIMAGE_FILES ${CMAKE_SOURCE_DIR}/packaging/linux)
set(APPIMAGE ${CMAKE_SOURCE_DIR}/denut-x86_64.AppImage)
add_custom_target(denut_appimage
    COMMAND ${CMAKE_COMMAND} -E rm -rf ${APPIMAGE_FOLDER}
    COMMAND install -D -m 755 -s $<TARGET_FILE:denut> ${APPIMAGE_FOLDER}/usr/bin/denut
    COMMAND install -D -m 755 -s $<TARGET_FILE:denut_install> ${APPIMAGE_FOLDER}/usr/bin/denut_install
    COMMAND install -D -m 755 ${APPIMAGE_FILES}/AppRun ${APPIMAGE_FOLDER}/AppRun
    COMMAND install -D -m 644 ${APPIMAGE_FILES}/denut.desktop ${APPIMAGE_FOLDER}/denut.desktop
    COMMAND install -D -m 644 ${APPIMAGE_FILES}/denut.svg ${APPIMAGE_FOLDER}/denut.svg
    COMMAND install -D -m 644 ${SDL3_SOURCE_DIR}/LICENSE.txt ${APPIMAGE_LICENSES}/SDL3.txt
    COMMAND install -D -m 644 ${CMAKE_BINARY_DIR}/ffmpeg_build/src/ffmpeg_build/COPYING.LGPLv2.1
        ${APPIMAGE_LICENSES}/FFmpeg.txt
    COMMAND install -D -m 644 ${CMAKE_SOURCE_DIR}/thirdparty/comic_neue/OFL.txt ${APPIMAGE_LICENSES}/ComicNeue.txt
    COMMAND install -D -m 644 ${CMAKE_SOURCE_DIR}/thirdparty/lua-5.4.7/LICENSE ${APPIMAGE_LICENSES}/Lua.txt
    COMMAND ${CMAKE_COMMAND} -E create_symlink denut.svg ${APPIMAGE_FOLDER}/.DirIcon
    COMMAND ${MKSQUASHFS} ${APPIMAGE_FOLDER} ${APPIMAGE}.files -root-owned -noappend -no-progress -quiet
        -comp zstd -Xcompression-level 19 -b 131072
    COMMAND ${CMAKE_COMMAND} -E cat ${APPIMAGE_RUNTIME} ${APPIMAGE}.files > ${APPIMAGE}
    COMMAND ${CMAKE_COMMAND} -E rm ${APPIMAGE}.files
    COMMAND chmod 755 ${APPIMAGE}
    DEPENDS denut denut_install
    COMMENT "Making ${APPIMAGE}"
    VERBATIM)
