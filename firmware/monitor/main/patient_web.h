#pragma once
#include "condition.h"
#include <stdbool.h>
#include <stdint.h>

void start_patient_dashboard(void);
bool select_patient_input(unsigned source);
void patient_web_assessment(condition_t assessment, unsigned source);
void patient_web_ecg(int sample, unsigned source, bool valid);
void patient_web_optical(uint32_t red, uint32_t ir, bool valid);
void patient_web_temperature(int centi_c, bool valid);
