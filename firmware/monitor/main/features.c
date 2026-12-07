#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* One 30-second, 128 Hz ECG window. Derivative energy is polarity independent.
 */
static int compare(const void *a, const void *b) {
  float x = *(const float *)a, y = *(const float *)b;
  return (x > y) - (x < y);
}
static float median(float *a, int n) {
  qsort(a, n, sizeof(float), compare);
  return (a[n / 2] + a[(n - 1) / 2]) * 0.5f;
}
static int find_peaks(const int16_t *x, int length, int *peaks) {
  float energy[3840], recent[10] = {0}, sum = 0, max = 0, avg = 0;
  for (int i = 3; i < length; ++i) {
    float d = x[i] - x[i - 3];
    sum += d * d - recent[i % 10];
    recent[i % 10] = d * d;
    energy[i] = sum;
    avg += sum / length;
    if (sum > max)
      max = sum;
  }
  float threshold = fmaxf(2 * avg, 0.04f * max);
  int count = 0;
  for (int i = 10; i < length - 1; ++i) {
    if (energy[i] <= threshold || energy[i] < energy[i - 1] ||
        energy[i] <= energy[i + 1])
      continue;
    if (count && i - peaks[count - 1] < 32) {
      if (energy[i] > energy[peaks[count - 1]])
        peaks[count - 1] = i;
    } else
      peaks[count++] = i;
  }
  return count;
}

int ecg_rate(const int16_t *x, int length) {
  int peaks[150];
  int count = find_peaks(x, length, peaks);
  if (count < 3 || peaks[0] > 256 || length - peaks[count - 1] > 256)
    return 0;
  float intervals[150];
  for (int i = 1; i < count; ++i) {
    intervals[i - 1] = peaks[i] - peaks[i - 1];
    if (intervals[i - 1] > 307)
      return 0;
  }
  return lroundf(60.f * 128 / median(intervals, count - 1));
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int rhythm_analyze(const int16_t *x, float *out, int *detected,
                   int *n_detected) {
  int peaks[150];
  int count = find_peaks(x, 3840, peaks);
  if (detected && n_detected) {
    memcpy(detected, peaks, count * sizeof(int));
    *n_detected = count;
  }
  if (count < 12 || peaks[0] > 320 || peaks[count - 1] < 3520)
    return 0;
  float rr[150], diff[150], mean = 0, variance = 0, squares = 0;
  int n = count - 1, large = 0;
  for (int i = 0; i < n; ++i) {
    rr[i] = (peaks[i + 1] - peaks[i]) * 1000.f / 128;
    if (rr[i] > 2400)
      return 0;
    mean += rr[i] / n;
    if (i) {
      diff[i - 1] = fabsf(rr[i] - rr[i - 1]);
      squares += diff[i - 1] * diff[i - 1];
      large += diff[i - 1] > 50;
    }
  }
  for (int i = 0; i < n; ++i)
    variance += (rr[i] - mean) * (rr[i] - mean);
  out[0] = median(rr, n);
  out[1] = sqrtf(variance / n);
  out[2] = sqrtf(squares / (n - 1));
  out[3] = (float)large / (n - 1);
  out[4] = median(diff, n - 1);
  for (int i = 0; i < n; ++i)
    rr[i] = fabsf(rr[i] - out[0]);
  out[5] = median(rr, n) / out[0];
  return 1;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int rhythm_features(const int16_t *x, float *out) {
  return rhythm_analyze(x, out, NULL, NULL);
}
