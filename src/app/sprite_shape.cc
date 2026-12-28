#include "sprite_shape.hh"

#include <cmath>
#include <numbers>

namespace {
constexpr float SPRITE_FALLOFF = 4.0f;
constexpr float SPRITE_RADIUS_IN_SPACINGS = 0.35f;
}

SpriteShape sprite_shape(bool soft, float gridlen, int numbods, float max_point_size) {
  const float spacing = gridlen / std::cbrt(static_cast<float>(numbods));
  const float columns = static_cast<float>(numbods) / (gridlen * gridlen);
  const float radius = SPRITE_RADIUS_IN_SPACINGS * spacing;

  if (!soft) {
    const float mean_column = columns * 4.0f * radius * radius;
    return {radius, 0.0f, 1.0f, 1.0f, mean_column, mean_column};
  }

  const float area = std::numbers::pi_v<float> * radius * radius *
                     (1.0f - std::exp(-SPRITE_FALLOFF)) / SPRITE_FALLOFF;
  return {radius, SPRITE_FALLOFF, MIN_SPRITE_SIZE, max_point_size, 1.0f,
          columns * area};
}
