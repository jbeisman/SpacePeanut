#include "sprite_shape.hh"

#include <cmath>
#include <numbers>

namespace {
constexpr float MIN_SPRITE_SIZE = 3.0f;
constexpr float MAX_SPRITE_SIZE = 48.0f;
constexpr float SPRITE_FALLOFF = 4.0f;
constexpr float SPRITE_RADIUS_IN_SPACINGS = 0.35f;
}

float sprite_area(float radius, float falloff) {
  const float disc = std::numbers::pi_v<float> * radius * radius;
  return falloff > 0.0f ? disc * (1.0f - std::exp(-falloff)) / falloff : disc;
}

SpriteShape sprite_shape(bool soft, float gridlen, int numbods) {
  const float spacing = gridlen / std::cbrt(static_cast<float>(numbods));
  const float columns = static_cast<float>(numbods) / (gridlen * gridlen);
  const float radius = SPRITE_RADIUS_IN_SPACINGS * spacing;

  if (!soft) {
    const float mean_column = columns * 4.0f * radius * radius;
    return {radius, 0.0f, 1.0f, 1.0f, mean_column, mean_column};
  }

  const float area = sprite_area(radius, SPRITE_FALLOFF);
  return {radius, SPRITE_FALLOFF, MIN_SPRITE_SIZE, MAX_SPRITE_SIZE, 1.0f,
          columns * area};
}
