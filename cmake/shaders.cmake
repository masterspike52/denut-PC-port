# Compiles the shaders that the .list files in src/render/shaders name, for the exe to have as resources. A line is
#   <vertex, pixel or geometry> <file> <entry point> <what of the game's it stands for>
# The last is the ids of shader assets, or the hash of a model's shader (install/shader_code.h), or - for neither.

find_program(DENUT_FXC fxc
    HINTS "$ENV{WindowsSdkVerBinPath}x64"
          "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
          "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64"
    REQUIRED NO_DEFAULT_PATH)

set(SHADER_FOLDER ${CMAKE_SOURCE_DIR}/src/render/shaders)
set(SHADER_OUTPUT ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_OUTPUT})
file(GLOB SHADER_LISTS CONFIGURE_DEPENDS ${SHADER_FOLDER}/*.list)
file(GLOB SHADER_HEADERS CONFIGURE_DEPENDS ${SHADER_FOLDER}/*.hlsli)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SHADER_LISTS})

# Adds the command that makes <name>.cso, and the line that makes it a resource.
function(denut_compile_shader name number profile file entry defines)
    set(output ${SHADER_OUTPUT}/${name}.cso)
    file(TO_NATIVE_PATH ${output} native_output)
    file(TO_NATIVE_PATH ${SHADER_FOLDER}/${file} native_file)
    add_custom_command(OUTPUT ${output}
        COMMAND ${DENUT_FXC} /nologo /WX /O3 /T ${profile} /E ${entry} ${defines} /Fo ${native_output} ${native_file}
            > NUL
        DEPENDS ${SHADER_FOLDER}/${file} ${SHADER_HEADERS}
        COMMENT "Compiling the shader ${name}")
    set_property(GLOBAL APPEND PROPERTY DENUT_SHADER_OUTPUTS ${output})
    set_property(GLOBAL APPEND_STRING PROPERTY DENUT_SHADER_RESOURCES "${number} RCDATA \"${output}\"\n")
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
            set(profile vs_5_0)
            set(stage_name Vertex)
        elseif(stage STREQUAL "pixel")
            set(profile ps_5_0)
            set(stage_name Pixel)
        else()
            set(profile gs_5_0)
            set(stage_name Geometry)
        endif()
        string(APPEND shader_rows
            "    {\"${name}\", Stage::${stage_name}, ${resource}, ${asset_count}, ${assets}},\n")
        denut_compile_shader("${name}" ${resource} ${profile} ${file} ${entry} "")
        if(stage STREQUAL "pixel")
            math(EXPR tested "${resource} + 1")
            denut_compile_shader("${name}.tested" ${tested} ${profile} ${file} ${entry} "/DALPHA_TEST")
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
set_property(GLOBAL APPEND PROPERTY DENUT_SHADER_OUTPUTS ${MATERIAL_SHADERS})
set_property(GLOBAL APPEND_STRING PROPERTY DENUT_SHADER_RESOURCES "999 RCDATA \"${MATERIAL_SHADERS}\"\n")

get_property(SHADER_OUTPUTS GLOBAL PROPERTY DENUT_SHADER_OUTPUTS)
get_property(shader_resources GLOBAL PROPERTY DENUT_SHADER_RESOURCES)
file(CONFIGURE OUTPUT ${SHADER_OUTPUT}/shaders.rc @ONLY CONTENT "@shader_resources@")
set_source_files_properties(${SHADER_OUTPUT}/shaders.rc PROPERTIES OBJECT_DEPENDS "${SHADER_OUTPUTS}")
