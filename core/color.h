#pragma once
#include <algorithm>
#include <cmath>
#include <opencv2/core.hpp>

namespace color {
constexpr int baseArgs = 28;
constexpr int args = baseArgs + 3; // base controls + camera-space neutral gains
// V5 stores absolute chart gains divided by the original renderer's base
// exposure. Keep this conversion at the compatibility boundary.
inline float legacyExposure() { return exp2f(1.25f); }
inline float srgb(float x) {
  return x <= .0031308f ? 12.92f * x : 1.055f * powf(x, 1 / 2.4f) - .055f;
}
// Smooth highlight shoulder shared by the tone curve and calibration preview.
constexpr float shoulderStart = .72f;
constexpr float shoulderRange = .28f;
inline float shoulder(float y) {
  return y > shoulderStart
             ? 1 - shoulderRange / (1 + (y - shoulderStart) / shoulderRange)
             : y;
}
inline float inverseShoulder(float y) {
  return y > shoulderStart
             ? shoulderStart + shoulderRange * (shoulderRange / std::max(.001f, 1 - y) - 1)
             : y;
}
struct Correction {
  cv::Matx33f linear;
  cv::Vec3f scale;
  Correction(const cv::Matx33f &rgb, const float *a, size_t count);
  cv::Vec3f operator*(cv::Vec3f input) const { return linear * input; }
};
} // namespace color
