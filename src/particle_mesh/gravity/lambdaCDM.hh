
#pragma once

namespace CDM {
inline constexpr float H0 = 70.0f;
inline constexpr float omega_lambda = 0.6842f;
inline constexpr float omega_m = 0.3158f;
inline constexpr float omega_k = 1.0f - omega_m - omega_lambda;
}

float compute_H(const float a);
float compute_dlnH_dlna(const float a);
float G();
