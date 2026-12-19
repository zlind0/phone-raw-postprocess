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

// Single-frame exposure fusion inspired by Brooks & Reddy's HDR+ finish.
// Blend the difference pyramid: A + w*(B-A) needs only one Laplacian
// pyramid. Work in sqrt luminance for exposure weighting and reconstruction.
static Mat exposureGain(const Mat &luma, float ratio, float contrast) {
  Mat base, bright, weight;
  sqrt(luma, base);
  cv::min(base * std::sqrt(ratio), 1., bright);
  cv::max(bright, base, bright); // preserve scene highlights above white
  // Normalized Gaussian weights centered on 0.5, sigma 0.2.
  exp(((bright - .5).mul(bright - .5) -
       (base - .5).mul(base - .5)) / .08, weight);
  divide(1., weight + 1., weight);

  Mat delta = bright - base;
  std::vector<Mat> bands;
  while (bands.size() < 5 && std::min(delta.rows, delta.cols) >= 4) {
    Mat coarse, up, mask;
    pyrDown(delta, coarse);
    pyrUp(coarse, up, delta.size());
    bands.push_back((delta - up).mul(weight));
    pyrDown(weight, mask);
    weight = mask;
    delta = coarse;
  }
  Mat blend = delta.mul(weight);
  for (auto it = bands.rbegin(); it != bands.rend(); ++it) {
    Mat up;
    pyrUp(blend, up, it->size());
    blend = up + *it * (contrast / 50.f);
  }
  // Bound the result between the two exposures, including near black.
  cv::max(blend, 0., blend);
  cv::min(blend, bright - base, blend);
  Mat gain;
  divide(blend, base + .0001, gain);
  log(1. + gain, gain);
  return gain * (2.f / std::log(2.f));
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
  Mat luma(small.size(), CV_32F);
  Mat ev(small.size(), CV_32F), dark(small.size(), CV_32F);
  for (int y = 0; y < ev.rows; y++)
    for (int x = 0; x < ev.cols; x++) {
      Vec3f v = matrix * small.at<Vec3f>(y, x);
      float l = v.dot(Vec3f(.2126f, .7152f, .0722f));
      luma.at<float>(y, x) = std::max(0.f, l);
      ev.at<float>(y, x) = log2f((std::max(0.f, l) + .0005f) / .18f);
      dark.at<float>(y, x) = std::max(0.f, std::min({v[0], v[1], v[2]}));
    }
  Mat hdr, medium;
  if (fuse)
    hdr = exposureGain(luma, compression, contrast);
  if (clarity)
    medium = baseLayer(ev, 10, .50f);
  if (haze) {
    erode(dark, dark, getStructuringElement(MORPH_RECT, Size(17, 17)));
    blur(dark, dark, Size(21, 21));
  }
  Mat guide(ev.size(), CV_32FC2);
  for (int y = 0; y < ev.rows; y++)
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
  // Upsample horizontally only. Vertical interpolation happens per scanline.
  resize(guide, guide, Size(f.pixels.cols, guide.rows), 0, 0, INTER_LINEAR);
  return guide;
}
