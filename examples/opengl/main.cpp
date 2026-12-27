// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// A model with OpenGL 3.3.

#include "device.hpp"
#include "../common/app.hpp"

#include <cstddef>

using namespace au;
using example::Model;
using example::Vertex;

AU_PROFILE(trusted, "OpenGL is a C library");

class Renderer
{
  public:
  static constexpr const char *TITLE = "Impaws: OpenGL";
  static constexpr int CLIENT_API = GLFW_OPENGL_API;
  static constexpr iamath::DepthRange DEPTH_RANGE = iamath::DepthRange::MinusOneToOne;

  auto create(const example::Window &window, const Model &model) -> Result<void>
  {
    AU_TRY_DISCARD(m_device.create(window));
    AU_TRY_DISCARD(create_pipeline());
    create_mesh(model);
    AU_TRY_DISCARD(create_textures(model));
    create_uniforms();
    return {};
  }

  auto render(const example::Window &window, const iamath::mat4 &camera) -> Result<void>
  {
    m_device.begin_frame(window);

    glBindBuffer(GL_UNIFORM_BUFFER, m_camera_buffer);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(camera), &camera);

    glUseProgram(m_program);
    glBindVertexArray(m_vertex_array);
    for (const example::Part &part : m_parts)
    {
      glBindTexture(GL_TEXTURE_2D, m_textures[part.material]);
      glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(part.index_count), GL_UNSIGNED_INT,
                     reinterpret_cast<const void *>(usize{part.first_index} * sizeof(u32)));
    }

    m_device.end_frame(window);
    return {};
  }

  private:
  auto create_pipeline() -> Result<void>
  {
    m_program = AU_TRY(
        example::create_program(AU_TRY(example::read_shader("mesh.vert")), AU_TRY(example::read_shader("mesh.frag"))));
    glEnable(GL_DEPTH_TEST);
    return {};
  }

  auto create_mesh(const Model &model) -> void
  {
    glGenVertexArrays(1, &m_vertex_array);
    glBindVertexArray(m_vertex_array);
    // The vertex array remembers both buffers.
    example::create_buffer(GL_ARRAY_BUFFER, model.vertices.data(), model.vertices.size() * sizeof(Vertex));
    example::create_buffer(GL_ELEMENT_ARRAY_BUFFER, model.indices.data(), model.indices.size() * sizeof(u32));

    const auto add_floats = [](GLuint location, GLint count, usize offset) {
      glEnableVertexAttribArray(location);
      glVertexAttribPointer(location, count, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                            reinterpret_cast<const void *>(offset));
    };
    add_floats(0, 3, offsetof(Vertex, position));
    add_floats(1, 3, offsetof(Vertex, normal));
    add_floats(2, 2, offsetof(Vertex, uv));
    add_floats(3, 3, offsetof(Vertex, color));

    for (const example::Part &part : model.parts)
      m_parts.push_back(part);
  }

  auto create_textures(const Model &model) -> Result<void>
  {
    for (const example::Material &material : model.materials)
      m_textures.push_back(example::create_texture(AU_TRY(example::decode_image(material.image))));
    return {};
  }

  auto create_uniforms() -> void
  {
    m_camera_buffer = example::create_buffer(GL_UNIFORM_BUFFER, nullptr, sizeof(iamath::mat4));
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, m_camera_buffer);
    glUniformBlockBinding(m_program, glGetUniformBlockIndex(m_program, "Camera"), 0);
  }

  example::Device m_device;
  GLuint m_program{0};
  GLuint m_vertex_array{0};
  Vec<example::Part> m_parts;
  Vec<GLuint> m_textures;
  GLuint m_camera_buffer{0};
};

auto main(int argc, char **argv) -> int
{
  return example::run(example::show_model<Renderer>, argc, argv);
}
