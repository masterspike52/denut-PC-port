# Compiles the shaders that the .list files in src/render/shaders name, for the exe to have as resources. A line is
#   <vertex or pixel> <file> <entry point> <ids of assets, hash of a model's shader, or - for neither>
# or, for Direct3D 12 alone, <compute, rays or ray_vertex> <file> <entry point>

# Windows has them for Direct3D and Vulkan, a Mac for Metal and other systems for Vulkan. Elsewhere than on a Mac,
# DENUT_METAL is for trying Metal's side with stand-ins for what Apple has.
if(APPLE)
    set(DENUT_VULKAN OFF)
    option(DENUT_METAL "Build the Metal backend" ON)
else()
    set(DENUT_VULKAN ON)
    option(DENUT_METAL "Build the Metal backend" OFF)
endif()
set(DENUT_METAL_COMPILER "xcrun;-sdk;macosx;metal" CACHE STRING "Apple's shader compiler")

if(WIN32)
    find_program(DENUT_FXC fxc
        HINTS "$ENV{WindowsSdkVerBinPath}x64"
              "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
              "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64"
        REQUIRED NO_DEFAULT_PATH)
    # It signs what it makes with the dxil.dll next to it, which Direct3D asks for. Shaders that trace rays need it.
    get_filename_component(fxc_folder ${DENUT_FXC} DIRECTORY)
    find_program(DENUT_WINDOWS_DXC dxc HINTS ${fxc_folder} REQUIRED NO_DEFAULT_PATH)
endif()

# The Windows SDK's dxc can't write SPIR-V, which Vulkan's shaders are.
if(NOT DEFINED ENV{VULKAN_SDK})
    message(FATAL_ERROR "The Vulkan SDK is missing: install it from https://vulkan.lunarg.com and open a new prompt.")
endif()
file(TO_CMAKE_PATH "$ENV{VULKAN_SDK}" VULKAN_SDK_FOLDER)
if(WIN32)
    set(VULKAN_PROGRAMS ${VULKAN_SDK_FOLDER}/Bin)
    set(VULKAN_HEADERS ${VULKAN_SDK_FOLDER}/Include)
    set(DXC_LIBRARY ${VULKAN_PROGRAMS}/dxcompiler.dll)
else()
    set(VULKAN_PROGRAMS ${VULKAN_SDK_FOLDER}/bin)
    set(VULKAN_HEADERS ${VULKAN_SDK_FOLDER}/include)
    set(DXC_LIBRARY ${VULKAN_SDK_FOLDER}/lib/libdxcompiler${CMAKE_SHARED_LIBRARY_SUFFIX})
endif()
find_program(DENUT_DXC dxc HINTS "${VULKAN_PROGRAMS}" REQUIRED NO_DEFAULT_PATH)

set(SHADER_FOLDER ${CMAKE_SOURCE_DIR}/src/render/shaders)
set(SHADER_OUTPUT ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_OUTPUT})
file(GLOB SHADER_LISTS CONFIGURE_DEPENDS ${SHADER_FOLDER}/*.list)
file(GLOB SHADER_HEADERS CONFIGURE_DEPENDS ${SHADER_FOLDER}/*.hlsli)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SHADER_LISTS})

# Has the registers from first to last of a type be the bindings from binding on in one of Vulkan's descriptor sets.
function(denut_bind_registers list type first last set binding)
    set(flags ${${list}})
    foreach(register RANGE ${first} ${last})
        math(EXPR place "${binding} + ${register} - ${first}")
        list(APPEND flags -fvk-bind-register ${type}${register} 0 ${place} ${set})
    endforeach()
    set(${list} ${flags} PARENT_SCOPE)
endfunction()

# What dxc is told for each stage; src/render/vulkan_bindings.h has the same places.
set(vulkan_flags -spirv -fspv-target-env=vulkan1.3 -fspv-flatten-resource-arrays -HV 2018 -O3 -WX -fvk-use-dx-layout
    -fvk-use-dx-position-w -fvk-support-nonzero-base-vertex)
set(vertex_flags ${vulkan_flags})
denut_bind_registers(vertex_flags b 0 4 0 0)
denut_bind_registers(vertex_flags t 120 121 0 11)
denut_bind_registers(vertex_flags t 64 75 0 13)
denut_bind_registers(vertex_flags t 96 99 0 25)
denut_bind_registers(vertex_flags u 4 5 0 29)
denut_bind_registers(vertex_flags t 0 31 1 0)
denut_bind_registers(vertex_flags s 0 15 1 32)
set(pixel_flags ${vulkan_flags})
denut_bind_registers(pixel_flags b 0 2 0 8)
denut_bind_registers(pixel_flags t 0 11 2 0)
denut_bind_registers(pixel_flags t 16 41 2 16)
denut_bind_registers(pixel_flags s 0 11 2 48)
denut_bind_registers(pixel_flags t 12 15 3 0)
denut_bind_registers(pixel_flags s 12 15 3 4)
string(REPLACE ";" "\n" pixel_flag_lines "${pixel_flags}")
file(CONFIGURE OUTPUT ${SHADER_OUTPUT}/vulkan_pixel.txt @ONLY CONTENT "${pixel_flag_lines}\n") # for denut_materials

# Metal's are made of Vulkan's by SPIRV-Cross, which the Vulkan SDK has too, and then compiled by Apple's own compiler.
if(DENUT_METAL)
    set(SPIRV_CROSS_LIBRARIES "")
    foreach(name c hlsl msl cpp reflect glsl core) # in the order they need each other
        find_library(SPIRV_CROSS_${name} spirv-cross-${name} HINTS ${VULKAN_SDK_FOLDER}/Lib ${VULKAN_SDK_FOLDER}/lib
            REQUIRED NO_DEFAULT_PATH)
        list(APPEND SPIRV_CROSS_LIBRARIES ${SPIRV_CROSS_${name}})
    endforeach()
    add_executable(denut_metal
        ${CMAKE_SOURCE_DIR}/tools/metal/main.cpp
        ${CMAKE_SOURCE_DIR}/src/render/vulkan_shader.cpp)
    target_include_directories(denut_metal PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_include_directories(denut_metal SYSTEM PRIVATE ${VULKAN_HEADERS})
    target_link_libraries(denut_metal PRIVATE ${SPIRV_CROSS_LIBRARIES} Threads::Threads)
    denut_set_options(denut_metal)
    set(metal_compiler ${DENUT_METAL_COMPILER} -std=metal3.0 -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}
        -fno-fast-math -fpreserve-invariance -w)
endif()

# Has the program get a file that the build makes, under a number.
function(denut_add_resource number file)
    set_property(GLOBAL APPEND PROPERTY DENUT_SHADER_OUTPUTS ${file})
    set_property(GLOBAL APPEND PROPERTY DENUT_SHADER_EMBEDDED ${number} ${file})
    set_property(GLOBAL APPEND_STRING PROPERTY DENUT_SHADER_RESOURCES "${number} RCDATA \"${file}\"\n")
endfunction()

# Adds the commands that make <name>.cso and <name>.spv, and makes them resources.
function(denut_compile_shader name number stage file entry define)
    if(stage STREQUAL "vertex")
        set(profile vs)
    else()
        set(profile ps)
    endif()
    set(output ${SHADER_OUTPUT}/${name}.cso)
    set(vulkan_output ${SHADER_OUTPUT}/${name}.spv)
    file(TO_NATIVE_PATH ${output} native_output)
    file(TO_NATIVE_PATH ${SHADER_FOLDER}/${file} native_file)
    set(fxc_define "")
    set(dxc_define "")
    if(define)
        set(fxc_define /D${define})
        set(dxc_define -D ${define}=1)
    endif()
    if(WIN32)
        add_custom_command(OUTPUT ${output}
            COMMAND ${DENUT_FXC} /nologo /WX /O3 /T ${profile}_5_0 /E ${entry} ${fxc_define} /Fo ${native_output}
                ${native_file} > NUL
            DEPENDS ${SHADER_FOLDER}/${file} ${SHADER_HEADERS}
            COMMENT "Compiling the shader ${name}")
        denut_add_resource(${number} ${output})
    endif()
    if(DENUT_VULKAN)
        add_custom_command(OUTPUT ${vulkan_output}
            COMMAND ${DENUT_DXC} ${${stage}_flags} -T ${profile}_6_0 -E ${entry} ${dxc_define} -Fo ${vulkan_output}
                ${SHADER_FOLDER}/${file}
            DEPENDS ${SHADER_FOLDER}/${file} ${SHADER_HEADERS}
            COMMENT "Compiling the shader ${name} for Vulkan")
        math(EXPR vulkan_number "${number} + 10000") # render::kCodeResources
        denut_add_resource(${vulkan_number} ${vulkan_output})
    endif()
    if(DENUT_METAL)
        # Without Vulkan's the program still has the SPIR-V this is made of, as it says what a shader reads by which name.
        set(spirv ${SHADER_OUTPUT}/${name}.metal.spv)
        set(metal_output ${SHADER_OUTPUT}/${name}.metalshader)
        add_custom_command(OUTPUT ${metal_output} ${spirv}
            COMMAND ${DENUT_DXC} ${${stage}_flags} -T ${profile}_6_0 -E ${entry} -D METAL=1 ${dxc_define} -Fo ${spirv}
                ${SHADER_FOLDER}/${file}
            COMMAND denut_metal shader ${spirv} ${metal_output} ${metal_compiler}
            DEPENDS denut_metal ${SHADER_FOLDER}/${file} ${SHADER_HEADERS}
            COMMENT "Compiling the shader ${name} for Metal")
        math(EXPR metal_number "${number} + 20000") # 2 * render::kCodeResources
        denut_add_resource(${metal_number} ${metal_output})
        if(NOT DENUT_VULKAN)
            math(EXPR described_number "${number} + 10000")
            denut_add_resource(${described_number} ${spirv})
        endif()
    endif()
endfunction()

# The same for what only Direct3D 12 has: a compute shader, or one of the kinds of rays.list.
function(denut_compile_ray_shader name number kind file entry)
    set(output ${SHADER_OUTPUT}/${name}.cso)
    file(TO_NATIVE_PATH ${output} native_output)
    file(TO_NATIVE_PATH ${SHADER_FOLDER}/${file} native_file)
    if(kind STREQUAL "compute")
        set(compiler ${DENUT_FXC} /nologo /WX /O3 /T cs_5_0)
    elseif(kind STREQUAL "ray_vertex")
        set(compiler ${DENUT_WINDOWS_DXC} /nologo /WX /O3 /HV 2018 /T vs_6_0)
    else()
        set(compiler ${DENUT_WINDOWS_DXC} /nologo /WX /O3 /HV 2018 /T ps_6_5)
    endif()
    add_custom_command(OUTPUT ${output}
        COMMAND ${compiler} /E ${entry} /Fo ${native_output} ${native_file} > NUL
        DEPENDS ${SHADER_FOLDER}/${file} ${SHADER_HEADERS}
        COMMENT "Compiling the shader ${name}")
    denut_add_resource(${number} ${output})
endfunction()

set(resource 1000)
set(asset_count 0)
set(asset_rows "")
set(shader_rows "")
set(model_rows "")
foreach(list ${SHADER_LISTS})
    file(STRINGS ${list} lines REGEX "^(vertex|pixel) ")
    foreach(line ${lines})
        string(REGEX REPLACE " +" ";" parts "${line}")
        list(GET parts 0 stage)
        list(GET parts 1 file)
        list(GET parts 2 entry)
        list(GET parts 3 originals)
        get_filename_component(name ${file} NAME_WE)
        if(NOT entry STREQUAL "main")
            string(APPEND name ".${entry}")
        endif()

        set(assets 0)
        if(originals MATCHES "^[0-9a-f]+$" AND originals MATCHES "^................$")
            string(APPEND model_rows "    {0x${originals}, \"${name}\"},\n")
        elseif(NOT originals STREQUAL "-")
            string(REPLACE "," ";" ids "${originals}")
            foreach(id ${ids})
                string(APPEND asset_rows "    0x${id},\n")
                math(EXPR assets "${assets} + 1")
            endforeach()
        endif()

        if(stage STREQUAL "vertex")
            set(stage_name Vertex)
        else()
            set(stage_name Pixel)
        endif()
        string(APPEND shader_rows
            "    {\"${name}\", Stage::${stage_name}, ${resource}, ${asset_count}, ${assets}, false},\n")
        denut_compile_shader("${name}" ${resource} ${stage} ${file} ${entry} "")
        if(stage STREQUAL "pixel")
            math(EXPR tested "${resource} + 1")
            denut_compile_shader("${name}.tested" ${tested} ${stage} ${file} ${entry} "ALPHA_TEST")
        endif()
        math(EXPR asset_count "${asset_count} + ${assets}")
        math(EXPR resource "${resource} + 2")
    endforeach()

    if(NOT WIN32)
        continue()
    endif()
    file(STRINGS ${list} lines REGEX "^(compute|rays|ray_vertex) ")
    foreach(line ${lines})
        string(REGEX REPLACE " +" ";" parts "${line}")
        list(GET parts 0 kind)
        list(GET parts 1 file)
        list(GET parts 2 entry)
        get_filename_component(name ${file} NAME_WE)
        string(APPEND name ".${entry}")
        if(kind STREQUAL "rays")
            set(stage_name Pixel)
        else()
            set(stage_name Vertex)
        endif()
        string(APPEND shader_rows
            "    {\"${name}\", Stage::${stage_name}, ${resource}, ${asset_count}, 0, true},\n")
        denut_compile_ray_shader("${name}" ${resource} ${kind} ${file} ${entry})
        math(EXPR resource "${resource} + 2")
    endforeach()
endforeach()

file(CONFIGURE OUTPUT ${SHADER_OUTPUT}/shader_table.cpp @ONLY CONTENT [[
#include "render/shader_table.h"

namespace render
{
namespace
{
constexpr CompiledShader kShaders[] = {
@shader_rows@};

constexpr uint32_t kAssets[] = {
@asset_rows@};
} // namespace

std::span<const CompiledShader> CompiledShaders()
{
    return kShaders;
}

std::span<const uint32_t> CompiledShaderAssets()
{
    return kAssets;
}
} // namespace render
]])

file(CONFIGURE OUTPUT ${SHADER_OUTPUT}/model_shaders.cpp @ONLY CONTENT [[
#include "install/model_shaders.h"

namespace install
{
namespace
{
constexpr SpecialModelShader kShaders[] = {
@model_rows@};
} // namespace

std::span<const SpecialModelShader> SpecialModelShaders()
{
    return kShaders;
}
} // namespace install
]])

# A version of model.hlsl for each material of the installed models, or of the ones on a list where nothing is installed.
set(DENUT_MATERIALS "" CACHE STRING "none leaves them out, and a folder has finished ones that are used as they are")
file(GLOB MATERIALS_TOOL CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/tools/materials/*.cpp)
list(FILTER MATERIALS_TOOL EXCLUDE REGEX "${OTHERS_FILES}")
add_executable(denut_materials ${MATERIALS_TOOL}
    ${CMAKE_SOURCE_DIR}/src/assets/json.cpp
    ${CMAKE_SOURCE_DIR}/src/render/material.cpp)
target_include_directories(denut_materials PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/tools/materials)
target_include_directories(denut_materials SYSTEM PRIVATE ${VULKAN_HEADERS})
if(WIN32)
    target_link_libraries(denut_materials PRIVATE d3dcompiler)
else()
    target_link_libraries(denut_materials PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()
denut_set_options(denut_materials)

file(GLOB CONTENT_INDEX CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/content/index.csv)
set(MATERIAL_SOURCES model.hlsl material.hlsli model_lighting.hlsli model_constants.hlsli pixel.hlsli components.hlsli
    natural_light.hlsli)
list(TRANSFORM MATERIAL_SOURCES PREPEND ${SHADER_FOLDER}/)
if(DENUT_MATERIALS STREQUAL "none")
    set(MATERIAL_CONTENT none)
elseif(CONTENT_INDEX)
    set(MATERIAL_CONTENT ${CMAKE_SOURCE_DIR}/content)
    list(APPEND MATERIAL_SOURCES ${CONTENT_INDEX})
else()
    set(MATERIAL_CONTENT ${CMAKE_SOURCE_DIR}/data/materials.bin)
    list(APPEND MATERIAL_SOURCES ${MATERIAL_CONTENT})
endif()

# denut_make_materials(<file> <comment> <command> DEPENDS <files>), where a finished file saves the command.
function(denut_make_materials file comment)
    get_filename_component(name ${file} NAME)
    if(DENUT_MATERIALS AND EXISTS ${DENUT_MATERIALS}/${name})
        add_custom_command(OUTPUT ${file}
            COMMAND ${CMAKE_COMMAND} -E copy ${DENUT_MATERIALS}/${name} ${file}
            DEPENDS ${DENUT_MATERIALS}/${name}
            COMMENT "Taking the finished ${name}")
    else()
        add_custom_command(OUTPUT ${file} COMMAND ${ARGN} COMMENT "${comment}, which takes some minutes")
    endif()
endfunction()

if(WIN32)
    set(MATERIAL_SHADERS ${SHADER_OUTPUT}/materials.bin)
    denut_make_materials(${MATERIAL_SHADERS} "Compiling the models' materials"
        denut_materials ${SHADER_FOLDER}/model.hlsl ${MATERIAL_CONTENT} ${MATERIAL_SHADERS}
        DEPENDS denut_materials ${MATERIAL_SOURCES})
endif()
set(MATERIAL_VULKAN_SHADERS ${SHADER_OUTPUT}/materials_vulkan.bin)
denut_make_materials(${MATERIAL_VULKAN_SHADERS} "Compiling the models' materials for Vulkan"
    denut_materials ${SHADER_FOLDER}/model.hlsl ${MATERIAL_CONTENT} ${MATERIAL_VULKAN_SHADERS}
        ${DXC_LIBRARY} ${SHADER_OUTPUT}/vulkan_pixel.txt
    DEPENDS denut_materials ${MATERIAL_SOURCES} ${SHADER_OUTPUT}/vulkan_pixel.txt)
if(DENUT_METAL)
    set(MATERIAL_METAL_SHADERS ${SHADER_OUTPUT}/materials_metal.bin)
    denut_make_materials(${MATERIAL_METAL_SHADERS} "Compiling the models' materials for Metal"
        denut_metal materials ${MATERIAL_VULKAN_SHADERS} ${MATERIAL_METAL_SHADERS} ${metal_compiler}
        DEPENDS denut_metal ${MATERIAL_VULKAN_SHADERS})
endif()

# They're packed as the exe would otherwise be six times as large, all of which a cold start would wait for.
add_executable(denut_pack_file
    ${CMAKE_SOURCE_DIR}/tools/pack_file/main.cpp
    ${CMAKE_SOURCE_DIR}/src/core/packed_bytes.cpp)
target_include_directories(denut_pack_file PRIVATE ${CMAKE_SOURCE_DIR}/src)
denut_set_options(denut_pack_file)
foreach(materials ${MATERIAL_SHADERS} ${MATERIAL_VULKAN_SHADERS} ${MATERIAL_METAL_SHADERS})
    get_filename_component(name ${materials} NAME)
    add_custom_command(OUTPUT ${materials}.packed
        COMMAND denut_pack_file ${materials} ${materials}.packed
        DEPENDS denut_pack_file ${materials}
        COMMENT "Packing ${name}")
endforeach()
if(WIN32)
    denut_add_resource(999 ${MATERIAL_SHADERS}.packed)
endif()
if(DENUT_VULKAN)
    denut_add_resource(998 ${MATERIAL_VULKAN_SHADERS}.packed)
endif()
if(DENUT_METAL)
    denut_add_resource(997 ${MATERIAL_METAL_SHADERS}.packed)
endif()
denut_add_resource(996 ${CMAKE_SOURCE_DIR}/src/game/pictures/mods.png) # for src/game/mods_menu.cpp

if(WIN32)
    get_property(SHADER_OUTPUTS GLOBAL PROPERTY DENUT_SHADER_OUTPUTS)
    get_property(shader_resources GLOBAL PROPERTY DENUT_SHADER_RESOURCES)
    file(CONFIGURE OUTPUT ${SHADER_OUTPUT}/shaders.rc @ONLY CONTENT "@shader_resources@")
    set_source_files_properties(${SHADER_OUTPUT}/shaders.rc PROPERTIES OBJECT_DEPENDS "${SHADER_OUTPUTS}")
else()
    get_property(SHADER_EMBEDDED GLOBAL PROPERTY DENUT_SHADER_EMBEDDED) # for denut_embed
endif()
