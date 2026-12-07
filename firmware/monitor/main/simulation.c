#include "simulation.h"
#include <stddef.h>

/* Labeled synthetic examples form a tiny nearest-neighbor model for the
   demonstrations. Its training examples and input units are explicit. */
static const struct {
  simulated_vitals_t vitals;
  condition_t label;
} examples[] = {
    {{38, 780, 38, 3670}, {EMERGENCY, DEMO_CRITICAL}},
    {{73, 890, 73, 3670}, {WARNING, LOW_SPO2}},
    {{73, 1000, 73, 3670}, {NORMAL, SCREEN_CLEAR}},
    {{48, 975, 72, 3670}, {WARNING, SLOW_PULSE}},
    {{126, 975, 72, 3670}, {WARNING, FAST_PULSE}},
    {{73, 975, 45, 3670}, {WARNING, SLOW_ECG}},
    {{73, 975, 140, 3670}, {WARNING, FAST_ECG}},
};

bool simulation_vitals(unsigned source, simulated_vitals_t *out) {
  if (source < SIMULATED_EMERGENCY || source > SIM_FAST_ECG)
    return false;
  *out = examples[source - SIMULATED_EMERGENCY].vitals;
  return true;
}

condition_t simulation_predict(simulated_vitals_t vitals) {
  size_t nearest = 0;
  float distance = 1e9f;
  for (size_t i = 0; i < sizeof(examples) / sizeof(examples[0]); ++i) {
    simulated_vitals_t x = examples[i].vitals;
    float p = ((int)vitals.pulse - x.pulse) / 30.f;
    float s = ((int)vitals.spo2_x10 - x.spo2_x10) / 50.f;
    float e = ((int)vitals.ecg_bpm - x.ecg_bpm) / 30.f;
    float d = p * p + s * s + e * e;
    if (d < distance) {
      distance = d;
      nearest = i;
    }
  }
  return examples[nearest].label;
}

const char *assessment_summary(unsigned condition, unsigned reason,
                               unsigned source) {
  if (condition != WARNING && condition != EMERGENCY)
    return "";
  switch (reason) {
  case POSSIBLE_AF:
    return source == REPLAY_AF
               ? "Recorded ECG: the TinyML screen flagged irregular beat "
                 "intervals consistent with possible atrial fibrillation."
               : "The ECG screen flagged irregular beat intervals consistent "
                 "with possible atrial fibrillation. The prototype does not "
                 "establish the underlying cause.";
  case DEMO_CRITICAL:
    return "Simulated input: the demo model detected an oxygen estimate of "
           "78.0% together with a pulse of 38 BPM and ECG rate of 38 BPM.";
  case LOW_SPO2:
    return "Simulated input: the demo model detected a reduced oxygen estimate "
           "of 89.0%. The example pulse and ECG rate are 73 BPM.";
  case SLOW_PULSE:
    return "Simulated input: the optical pulse slowed to 48 BPM while the ECG "
           "example stayed at 72 BPM. The demo model flagged the slow optical "
           "pulse.";
  case FAST_PULSE:
    return "Simulated input: the optical pulse rose to 126 BPM while the ECG "
           "example stayed at 72 BPM. The demo model flagged the fast optical "
           "pulse.";
  case SLOW_ECG:
    return "Simulated input: ECG peaks were spaced farther apart, producing an "
           "ECG-derived rate of 45 BPM. The demo model flagged the slow ECG "
           "rate.";
  case FAST_ECG:
    return "Simulated input: ECG peaks were spaced closer together, producing "
           "an ECG-derived rate of 140 BPM. The demo model flagged the fast "
           "ECG rate.";
  default:
    return "A condition was reported without a recognized reason.";
  }
}
