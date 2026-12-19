#include "internal.h"
#include <algorithm>
#include <cmath>
using namespace cv;

// Self-guided filter in EV. A local linear fit keeps strong edges out of
// the detail layer, limiting halos at the sky/foreground boundary.
static Mat baseLayer(const Mat &ev, int radius, float regularization) {
  Size win(2 * radius + 1, 2 * radius + 1);
  Mat mean, second;
  blur(ev, mean, win);
  blur(ev.mul(ev), second, win);
  Mat variance = second - mean.mul(mean);
  cv::max(variance, 0, variance);
  Mat slope = variance / (variance + regularization);
  Mat offset = mean - mean.mul(slope);
  blur(slope, slope, win);
  blur(offset, offset, win);
  return slope.mul(ev) + offset;
}

// One low-resolution guide for both preview and full-size output. Each pixel
// stores a linear gain and an achromatic atmospheric veil in scene RGB.
Mat toneGuide(const Frame &f, const color::Correction &matrix, float mapping,
              float clarity, float haze, bool legacyLift) {
  if (mapping == 0 && clarity == 0 && haze == 0)
    return {};
  double scale = std::min(1., 960. / std::max(f.pixels.rows, f.pixels.cols));
  Mat small;
  resize(f.pixels, small, {}, scale, scale, INTER_AREA);
  Mat ev(small.size(), CV_32F), dark(small.size(), CV_32F);
  for (int y = 0; y < ev.rows; y++)
    for (int x = 0; x < ev.cols; x++) {
      Vec3f v = matrix * small.at<Vec3f>(y, x);
      float l = v.dot(Vec3f(.2126f, .7152f, .0722f));
      ev.at<float>(y, x) = log2f((std::max(0.f, l) + .0005f) / .18f);
      dark.at<float>(y, x) = std::max(0.f, std::min({v[0], v[1], v[2]}));
    }
  Mat broad, medium;
  if (mapping)
    broad = baseLayer(ev, 55, 1.2f);
  if (clarity)
    medium = baseLayer(ev, 10, .50f);
  if (haze) {
    erode(dark, dark, getStructuringElement(MORPH_RECT, Size(17, 17)));
    blur(dark, dark, Size(21, 21));
  }
  Mat guide(ev.size(), CV_32FC2);
  for (int y = 0; y < ev.rows; y++)
    for (int x = 0; x < ev.cols; x++) {
      float gainEV = 0;
      if (mapping) {
        float base = broad.at<float>(y, x);
        // Positive BaselineExposure recovers intentionally dark captures.
        // Compress the base around middle grey while keeping local detail.
        float lift = legacyLift ? std::clamp(f.baseline, 0.f, 3.f) : 0.f;
        float stops = base + lift;
        float compression = stops < 0 ? .33f : .40f;
        gainEV =
            mapping * (lift - std::clamp(stops * compression, -2.6f, 2.3f));
      }
      if (clarity) {
        float detail = ev.at<float>(y, x) - medium.at<float>(y, x);
        gainEV += clarity * .85f * std::tanh(detail * 1.6f);
      }
      float veil = 0;
      if (haze > 0)
        veil = haze * std::min(.65f, .85f * dark.at<float>(y, x));
      if (haze < 0)
        veil = haze * .22f;
      guide.at<Vec2f>(y, x) = {exp2f(gainEV), veil};
    }
  // Upsample horizontally only. Vertical interpolation happens per scanline.
  resize(guide, guide, Size(f.pixels.cols, guide.rows), 0, 0, INTER_LINEAR);
  return guide;
}
