#pragma once

struct SpriteShape {
  float radius;
  float falloff;
  float min_point_size;
  float max_point_size;
  float max_weight;
  float mean_column;
};

float sprite_area(float radius, float falloff);
SpriteShape sprite_shape(bool soft, float gridlen, int numbods);
