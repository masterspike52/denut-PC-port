#pragma once

#include <string>

#include "install/shader_code.h"
#include "render/model_vertex.h"

namespace install
{
// Which of the shaders in src/render/shaders does what a model's vertex shader does, and with what. False with the
// reason when none does.
bool DescribeModelVertex(const ShaderCode& code, render::ModelVertexShader* shader, render::ModelVertexData* out,
                         std::string* why);
} // namespace install
