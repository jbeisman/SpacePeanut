#pragma once

struct SpriteShape {
  float radius;
  float falloff;
  float min_point_size;
  float max_point_size;
  float max_weight;
  float mean_column;
};

inline constexpr float MIN_SPRITE_SIZE = 3.0f;
inline constexpr float POINT_SIZE_LIMIT = 48.0f;

float sprite_area(float radius, float falloff);
SpriteShape sprite_shape(bool soft, float gridlen, int numbods, float max_point_size);
