#include "internal.h"
#include <algorithm>
#include <cmath>
using namespace cv;

template <class F>
static void parallelRows(int height, F process) {
  parallel_for_(Range(0, height), [&](const Range &rows) {
    for (int y = rows.start; y < rows.end; ++y)
      process(y);
  });
}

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

// Fuse virtual exposures in stops. Gaussian exposure scores in log
// luminance give a weighted mean of EV offsets. Use the large-scale
// layer for exposure selection so fine reflections keep their contrast.
static Mat exposureGain(const Mat &ev, float ratio, float contrast) {
  Mat base = baseLayer(ev, 36, .65f);
  Mat fine = baseLayer(ev, 5, .22f);
  Mat gain(ev.size(), CV_32F);
  float range = .5f * log2f(ratio);
  float amount = std::min(1.f, range);
  // Avoid steepening shadows on already dark frames.
  float key = std::clamp(float(mean(base)[0]) + 2.f, 0.f, 1.f);
  parallelRows(ev.rows, [&](int y) {
    for (int x = 0; x < ev.cols; ++x) {
      float b = base.at<float>(y, x);
      float e = ev.at<float>(y, x);
      auto score = [](float stops) { return expf(-.125f * stops * stops); };
      float bright = score(b + range);
      float dim = score(b - range);
      float fusion = range * (bright - dim) / (bright + dim + 2 * score(b));
      float detail = .6f * (e - b) + .4f * (e - fine.at<float>(y, x));
      float local = (contrast - 18.f) * .020f * tanhf(detail * 1.4f);
      float mid = .73f * tanhf((b + .65f) * 1.35f) - .24f;
      mid = std::min(mid, .49f - .28f * tanhf(std::max(0.f, b - .55f)));
      // Reserve room before the SDR shoulder in broad, bright regions.
      float over = std::max(0.f, b - 1.7f);
      mid -= .65f * over * over / (1.f + over * over);
      if (mid < 0 && b < 0)
        mid *= key;
      gain.at<float>(y, x) = fusion + amount * (mid + local);
    }
  });
  return gain;
}

// One low-resolution guide for both preview and full-size output. Each pixel
// stores a linear gain and an achromatic atmospheric veil in scene RGB.
Mat toneGuide(const Frame &f, const color::Correction &matrix, float mapping,
              float clarity, float haze, float compression, float contrast) {
  if (mapping == 0 && clarity == 0 && haze == 0)
    return {};
  bool fuse = mapping > 0 && compression > 1;
  double scale = std::min(1., 960. / std::max(f.pixels.rows, f.pixels.cols));
  Mat small;
  resize(f.pixels, small, {}, scale, scale, INTER_AREA);
  Mat ev(small.size(), CV_32F), dark(small.size(), CV_32F);
  parallelRows(ev.rows, [&](int y) {
    for (int x = 0; x < ev.cols; x++) {
      Vec3f v = matrix * small.at<Vec3f>(y, x);
      float l = v.dot(Vec3f(.2126f, .7152f, .0722f));
      ev.at<float>(y, x) = log2f((std::max(0.f, l) + .0005f) / .18f);
      dark.at<float>(y, x) = std::max(0.f, std::min({v[0], v[1], v[2]}));
    }
  });
  Mat hdr, medium;
  if (fuse)
    hdr = exposureGain(ev, compression, contrast);
  if (clarity)
    medium = baseLayer(ev, 10, .50f);
  if (haze) {
    erode(dark, dark, getStructuringElement(MORPH_RECT, Size(17, 17)));
    blur(dark, dark, Size(21, 21));
  }
  Mat guide(ev.size(), CV_32FC2);
  parallelRows(ev.rows, [&](int y) {
    for (int x = 0; x < ev.cols; x++) {
      float gainEV = fuse ? mapping * hdr.at<float>(y, x) : 0.f;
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
  });
  // Upsample horizontally only. Vertical interpolation happens per scanline.
  resize(guide, guide, Size(f.pixels.cols, guide.rows), 0, 0, INTER_LINEAR);
  return guide;
}
