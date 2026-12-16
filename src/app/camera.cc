
#include "camera.hh"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

Camera::Camera()
    : Camera(glm::vec3(1.1f, 1.0f, -1.5f), glm::vec3(0.5f),
             glm::vec3(0.0f, 1.0f, 0.0f)) {}

Camera::Camera(glm::vec3 camera_position, glm::vec3 look_at, glm::vec3 up_vec)
    : cam_pos(std::move(camera_position)), look_at(std::move(look_at)),
      up_vector(std::move(up_vec)) {
  update_view_matrix();
}

void Camera::start_drag(const glm::vec2 &mouse_pos) {
  is_drag = true;
  prev_mouse_pos = mouse_pos;
}

void Camera::end_drag() { is_drag = false; }

void Camera::update_drag(const glm::vec2 &mouse_pos,
                         const glm::vec2 &view_size) {
  if (!is_drag) {
    return;
  }

  glm::vec2 delta;
  delta.x = (2 * M_PI / view_size.x);
  delta.y = (M_PI / view_size.y);

  glm::vec2 angle;
  angle.x = (prev_mouse_pos.x - mouse_pos.x) * delta.x;
  angle.y = (prev_mouse_pos.y - mouse_pos.y) * delta.y;

  const float elevation = std::asin(
      glm::clamp(glm::dot(get_view_direction(), up_vector), -1.0f, 1.0f));
  const float max_elevation = std::asin(0.99f);
  angle.y = glm::clamp(angle.y, std::min(-max_elevation - elevation, 0.0f),
                       std::max(max_elevation - elevation, 0.0f));

  glm::mat4x4 rotation_matrix_x(1.0f);
  glm::mat4x4 rotation_matrix_y(1.0f);

  rotation_matrix_x = glm::rotate(rotation_matrix_x, angle.x, up_vector);
  const glm::vec3 right_vec =
      glm::vec3(rotation_matrix_x * glm::vec4(get_right_vec(), 0.0f));
  rotation_matrix_y = glm::rotate(rotation_matrix_y, angle.y, right_vec);

  glm::vec4 position(get_cam_pos().x, get_cam_pos().y, get_cam_pos().z, 1);
  glm::vec4 pivot(get_LookAt().x, get_LookAt().y, get_LookAt().z, 1);

  position = (rotation_matrix_x * (position - pivot)) + pivot;
  glm::vec3 new_position = (rotation_matrix_y * (position - pivot)) + pivot;

  set_camera_view(new_position);

  prev_mouse_pos.x = mouse_pos.x;
  prev_mouse_pos.y = mouse_pos.y;
}

void Camera::update_zoom(float scroll_offset) {

  double current_time = SDL_GetTicks();
  double time_delta = current_time - last_zoom_time;

  if (time_delta > zoom_reset_threshold) {
    zoom_acceleration = 1.0f;
  }
  else {
    zoom_acceleration += zoom_acceleration_rate;
  }

  zoom_acceleration = std::min(zoom_acceleration, max_zoom_acceleration);

  glm::vec3 view_dir = get_view_direction();
  glm::vec3 current_pos = get_cam_pos();
  glm::vec3 look_at_pos = get_LookAt();
  float distance = glm::distance(current_pos, look_at_pos);

  float zoom_amount = scroll_offset * zoom_sensitivity * zoom_acceleration;
  float new_distance = distance - zoom_amount;

  const float min_zoom_distance = 3.0f;
  const float max_zoom_distance =
      std::max(10.0f * glm::length(look_at_pos), min_zoom_distance);
  new_distance =
      glm::clamp(new_distance, min_zoom_distance, max_zoom_distance);

  glm::vec3 new_position = look_at_pos - view_dir * new_distance;
  set_camera_view(new_position);

  last_zoom_time = current_time;
}

void Camera::set_camera_view(glm::vec3 eye) {
  cam_pos = std::move(eye);
  update_view_matrix();
}

void Camera::update_view_matrix() {
  view_matrix = glm::lookAt(cam_pos, look_at, up_vector);
}

glm::mat4x4 Camera::get_view_matrix() const { return view_matrix; }
glm::mat4x4 Camera::get_projection_matrix(float aspect_ratio) const {
  const float far_plane =
      glm::distance(cam_pos, look_at) + 2.0f * glm::length(look_at);
  return glm::perspective(glm::radians(45.0f), aspect_ratio, 0.1f, far_plane);
}
glm::mat4x4 Camera::get_model_matrix() const { return glm::mat4x4(1.0f); }
glm::vec3 Camera::get_cam_pos() const { return cam_pos; }
glm::vec3 Camera::get_up_vec() const { return up_vector; }
glm::vec3 Camera::get_LookAt() const { return look_at; }
glm::vec3 Camera::get_view_direction() const {
  return -glm::transpose(view_matrix)[2];
}
glm::vec3 Camera::get_right_vec() const {
  return glm::transpose(view_matrix)[0];
}
glm::mat4 Camera::get_rotation_matrix() const {
  glm::mat4 rotation = view_matrix; // rotation matrix is in top 3x3 of view matrix
  rotation[3] = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f); // replace translation column
  return rotation;
}

