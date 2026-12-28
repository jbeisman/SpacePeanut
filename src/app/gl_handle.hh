#pragma once

#include <utility>

#include <GL/glew.h>

template <void (*Delete)(GLuint)>
class GLHandle {
public:
  GLHandle() = default;
  explicit GLHandle(GLuint id) : id(id) {}
  ~GLHandle() { reset(); }
  GLHandle(const GLHandle &) = delete;
  GLHandle &operator=(const GLHandle &) = delete;
  GLHandle(GLHandle &&other) noexcept : id(std::exchange(other.id, 0)) {}
  GLHandle &operator=(GLHandle &&other) noexcept {
    if (this != &other) {
      reset(std::exchange(other.id, 0));
    }
    return *this;
  }
  void reset(GLuint new_id = 0) {
    if (id != 0) {
      Delete(id);
    }
    id = new_id;
  }
  GLuint get() const { return id; }

private:
  GLuint id{0};
};

namespace gl_detail {
inline void delete_buffer(GLuint id) { glDeleteBuffers(1, &id); }
inline void delete_vertex_array(GLuint id) { glDeleteVertexArrays(1, &id); }
inline void delete_texture(GLuint id) { glDeleteTextures(1, &id); }
inline void delete_framebuffer(GLuint id) { glDeleteFramebuffers(1, &id); }
inline void delete_shader(GLuint id) { glDeleteShader(id); }
inline void delete_program(GLuint id) { glDeleteProgram(id); }
}

using GLBuffer = GLHandle<gl_detail::delete_buffer>;
using GLVertexArray = GLHandle<gl_detail::delete_vertex_array>;
using GLTexture = GLHandle<gl_detail::delete_texture>;
using GLFramebuffer = GLHandle<gl_detail::delete_framebuffer>;
using GLShader = GLHandle<gl_detail::delete_shader>;
using GLProgram = GLHandle<gl_detail::delete_program>;

inline GLBuffer make_gl_buffer() {
  GLuint id = 0;
  glGenBuffers(1, &id);
  return GLBuffer(id);
}

inline GLVertexArray make_gl_vertex_array() {
  GLuint id = 0;
  glGenVertexArrays(1, &id);
  return GLVertexArray(id);
}

inline GLTexture make_gl_texture() {
  GLuint id = 0;
  glGenTextures(1, &id);
  return GLTexture(id);
}

inline GLFramebuffer make_gl_framebuffer() {
  GLuint id = 0;
  glGenFramebuffers(1, &id);
  return GLFramebuffer(id);
}
