
#include <cmath>
#include "lambdaCDM.hh"

float compute_H(const float a) {
  return CDM::H0 * sqrtf(CDM::omega_lambda + CDM::omega_m / (a * a * a) + CDM::omega_k / (a * a));
}

float compute_dlnH_dlna(const float a) {
  const float matter = CDM::omega_m / (a * a * a);
  const float curvature = CDM::omega_k / (a * a);
  return -(3.0f * matter + 2.0f * curvature) /
         (2.0f * (CDM::omega_lambda + matter + curvature));
}

float G() {
  return 3.0f * CDM::H0 * CDM::H0 * CDM::omega_m / 2.0f;
}

