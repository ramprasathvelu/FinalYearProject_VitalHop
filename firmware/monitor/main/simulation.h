#pragma once
#include "condition.h"
#include <stdbool.h>

typedef struct {
  uint16_t pulse, spo2_x10, ecg_bpm;
  int16_t temp_x100;
} simulated_vitals_t;

bool simulation_vitals(unsigned source, simulated_vitals_t *out);
condition_t simulation_predict(simulated_vitals_t vitals);
const char *assessment_summary(unsigned condition, unsigned reason,
                               unsigned source);
