# Compiles the shaders that the .list files in src/render/shaders name, for the exe to have as resources. A line is
#   <vertex, pixel or geometry> <file> <entry point> <what of the game's it stands for>
# The last is the ids of shader assets, or the hash of a model's shader (install/shader_code.h), or - for neither.

find_program(DENUT_FXC fxc
    HINTS "$ENV{WindowsSdkVerBinPath}x64"
          "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
          "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64"
    REQUIRED NO_DEFAULT_PATH)

# The Windows SDK's dxc can't write SPIR-V, which Vulkan's shaders are.
if(NOT DEFINED ENV{VULKAN_SDK})
    message(FATAL_ERROR "The Vulkan SDK is missing: install it from https://vulkan.lunarg.com and open a new prompt.")
endif()
file(TO_CMAKE_PATH "$ENV{VULKAN_SDK}" VULKAN_SDK_FOLDER)
find_program(DENUT_DXC dxc HINTS "${VULKAN_SDK_FOLDER}/Bin" REQUIRED NO_DEFAULT_PATH)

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
set(geometry_flags ${vulkan_flags})
denut_bind_registers(geometry_flags b 0 2 0 5)
denut_bind_registers(geometry_flags b 4 4 0 4)
set(pixel_flags ${vulkan_flags})
denut_bind_registers(pixel_flags b 0 2 0 8)
denut_bind_registers(pixel_flags t 0 11 2 0)
denut_bind_registers(pixel_flags t 16 41 2 16)
denut_bind_registers(pixel_flags s 0 11 2 48)
denut_bind_registers(pixel_flags t 12 15 3 0)
denut_bind_registers(pixel_flags s 12 15 3 4)
string(REPLACE ";" "\n" pixel_flag_lines "${pixel_flags}")
file(CONFIGURE OUTPUT ${SHADER_OUTPUT}/vulkan_pixel.txt @ONLY CONTENT "${pixel_flag_lines}\n") # for denut_materials

# Adds the commands that make <name>.cso and <name>.spv, and the lines that make them resources.
function(denut_compile_shader name number stage file entry define)
    if(stage STREQUAL "vertex")
        set(profile vs)
    elseif(stage STREQUAL "pixel")
        set(profile ps)
    else()
        set(profile gs)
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
    add_custom_command(OUTPUT ${output}
        COMMAND ${DENUT_FXC} /nologo /WX /O3 /T ${profile}_5_0 /E ${entry} ${fxc_define} /Fo ${native_output}
            ${native_file} > NUL
        DEPENDS ${SHADER_FOLDER}/${file} ${SHADER_HEADERS}
        COMMENT "Compiling the shader ${name}")
    add_custom_command(OUTPUT ${vulkan_output}
        COMMAND ${DENUT_DXC} ${${stage}_flags} -T ${profile}_6_0 -E ${entry} ${dxc_define} -Fo ${vulkan_output}
            ${SHADER_FOLDER}/${file}
        DEPENDS ${SHADER_FOLDER}/${file} ${SHADER_HEADERS}
        COMMENT "Compiling the shader ${name} for Vulkan")
    math(EXPR vulkan_number "${number} + 10000") # render::kVulkanResources
    set_property(GLOBAL APPEND PROPERTY DENUT_SHADER_OUTPUTS ${output} ${vulkan_output})
    set_property(GLOBAL APPEND_STRING PROPERTY DENUT_SHADER_RESOURCES
        "${number} RCDATA \"${output}\"\n${vulkan_number} RCDATA \"${vulkan_output}\"\n")
endfunction()

set(resource 1000)
set(asset_count 0)
set(asset_rows "")
set(shader_rows "")
set(model_rows "")
foreach(list ${SHADER_LISTS})
    file(STRINGS ${list} lines REGEX "^(vertex|pixel|geometry) ")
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
        elseif(stage STREQUAL "pixel")
            set(stage_name Pixel)
        else()
            set(stage_name Geometry)
        endif()
        string(APPEND shader_rows
            "    {\"${name}\", Stage::${stage_name}, ${resource}, ${asset_count}, ${assets}},\n")
        denut_compile_shader("${name}" ${resource} ${stage} ${file} ${entry} "")
        if(stage STREQUAL "pixel")
            math(EXPR tested "${resource} + 1")
            denut_compile_shader("${name}.tested" ${tested} ${stage} ${file} ${entry} "ALPHA_TEST")
        endif()
        math(EXPR asset_count "${asset_count} + ${assets}")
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

# A version of model.hlsl for each material of the installed models, so building needs the content for the game to be fast.
add_executable(denut_materials
    ${CMAKE_SOURCE_DIR}/tools/materials/main.cpp
    ${CMAKE_SOURCE_DIR}/src/assets/json.cpp
    ${CMAKE_SOURCE_DIR}/src/render/material.cpp)
target_include_directories(denut_materials PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_include_directories(denut_materials SYSTEM PRIVATE ${VULKAN_SDK_FOLDER}/Include)
target_link_libraries(denut_materials PRIVATE d3dcompiler)
target_compile_options(denut_materials PRIVATE /W4 /permissive- /utf-8)
target_compile_definitions(denut_materials PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)

file(GLOB CONTENT_INDEX CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/content/index.csv)
set(MATERIAL_SHADERS ${SHADER_OUTPUT}/materials.bin)
set(MATERIAL_SOURCES model.hlsl material.hlsli model_lighting.hlsli model_constants.hlsli pixel.hlsli components.hlsli)
list(TRANSFORM MATERIAL_SOURCES PREPEND ${SHADER_FOLDER}/)
add_custom_command(OUTPUT ${MATERIAL_SHADERS}
    COMMAND denut_materials ${SHADER_FOLDER}/model.hlsl ${CMAKE_SOURCE_DIR}/content ${MATERIAL_SHADERS}
    DEPENDS denut_materials ${MATERIAL_SOURCES} ${CONTENT_INDEX}
    COMMENT "Compiling the models' materials, which takes some minutes")
set(MATERIAL_VULKAN_SHADERS ${SHADER_OUTPUT}/materials_vulkan.bin)
add_custom_command(OUTPUT ${MATERIAL_VULKAN_SHADERS}
    COMMAND denut_materials ${SHADER_FOLDER}/model.hlsl ${CMAKE_SOURCE_DIR}/content ${MATERIAL_VULKAN_SHADERS}
        ${VULKAN_SDK_FOLDER}/Bin/dxcompiler.dll ${SHADER_OUTPUT}/vulkan_pixel.txt
    DEPENDS denut_materials ${MATERIAL_SOURCES} ${CONTENT_INDEX} ${SHADER_OUTPUT}/vulkan_pixel.txt
    COMMENT "Compiling the models' materials for Vulkan, which takes some minutes")

# They're packed as the exe would otherwise be six times as large, all of which a cold start would wait for.
add_executable(denut_pack_file
    ${CMAKE_SOURCE_DIR}/tools/pack_file/main.cpp
    ${CMAKE_SOURCE_DIR}/src/core/packed_bytes.cpp)
target_include_directories(denut_pack_file PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_options(denut_pack_file PRIVATE /W4 /permissive- /utf-8)
target_compile_definitions(denut_pack_file PRIVATE NOMINMAX)
foreach(materials ${MATERIAL_SHADERS} ${MATERIAL_VULKAN_SHADERS})
    get_filename_component(name ${materials} NAME)
    add_custom_command(OUTPUT ${materials}.packed
        COMMAND denut_pack_file ${materials} ${materials}.packed
        DEPENDS denut_pack_file ${materials}
        COMMENT "Packing ${name}")
endforeach()
set_property(GLOBAL APPEND PROPERTY DENUT_SHADER_OUTPUTS ${MATERIAL_SHADERS}.packed ${MATERIAL_VULKAN_SHADERS}.packed)
set_property(GLOBAL APPEND_STRING PROPERTY DENUT_SHADER_RESOURCES
    "999 RCDATA \"${MATERIAL_SHADERS}.packed\"\n998 RCDATA \"${MATERIAL_VULKAN_SHADERS}.packed\"\n")

get_property(SHADER_OUTPUTS GLOBAL PROPERTY DENUT_SHADER_OUTPUTS)
get_property(shader_resources GLOBAL PROPERTY DENUT_SHADER_RESOURCES)
file(CONFIGURE OUTPUT ${SHADER_OUTPUT}/shaders.rc @ONLY CONTENT "@shader_resources@")
set_source_files_properties(${SHADER_OUTPUT}/shaders.rc PROPERTIES OBJECT_DEPENDS "${SHADER_OUTPUTS}")
