#pragma once
#include "af_model.h"
#include <math.h>
static inline float af_predict(const float *f) {
  float z = b2[0];
  for (int j = 0; j < 8; j++) {
    float a = b1[j];
    for (int i = 0; i < 6; i++)
      a += (f[i] - center[i]) / spread[i] * w1[i * 8 + j];
    z += fmaxf(0, a) * w2[j];
  }
  return 1.f / (1.f + expf(-z));
}
