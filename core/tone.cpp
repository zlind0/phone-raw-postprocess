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

// Measure broad highlights, ignoring isolated light sources.
static float percentile(Mat &samples, float q) {
  float *begin = samples.ptr<float>();
  float *at = begin + int(q * samples.cols);
  std::nth_element(begin, at, begin + samples.cols);
  return *at;
}

static Mat exposureGain(const Mat &ev, float ratio, float contrast) {
  Mat base = baseLayer(ev, 76, .55f);
  Mat fine = baseLayer(ev, 6, .22f);
  Mat gain(ev.size(), CV_32F);
  float range = .5f * log2f(ratio);
  float amount = std::min(1.f, range);
  // A wide scene can afford deeper blacks. Keep low-key frames open,
  // and reserve headroom only when a significant area is bright.
  Mat samples = ev.clone().reshape(1, 1);
  float high = percentile(samples, .90f);
  float low = percentile(samples, .10f);
  float span = high - low;
  float wide = std::clamp((span - 4.f) / 1.5f, 0.f, 1.f);
  float pressure = std::clamp((high - 1.15f) * .55f, 0.f, 1.f);
  // Base the toe on available shadow signal. Bound its slope so raising
  // exposure still brightens the shadows, even at maximum strength.
  float black = (.55f + 1.05f * wide) * std::clamp((low + 5.8f) * .32f, 0.f, 1.f);
  float rolloff = range * (.24f + .30f * pressure + .36f * wide);
  // Estimate coverage in stops relative to the upper decile. Using a
  // relative threshold keeps the mask stable during exposure changes.
  Mat broad;
  cv::max(ev - (high - 1.45f), 0.f, broad);
  cv::min(broad, 1.f, broad);
  blur(broad, broad, Size(91, 91));
  blur(broad, broad, Size(91, 91));
  // Finish fading in before the pressure term starts changing. This
  // avoids stacking both exposure-dependent corrections in the same stops.
  float reserve = wide * std::clamp((high + .35f) / 1.5f, 0.f, 1.f);
  float recovery = .72f * amount - .36f * (range - amount);
  parallelRows(ev.rows, [&](int y) {
    for (int x = 0; x < ev.cols; ++x) {
      float b = base.at<float>(y, x);
      float e = ev.at<float>(y, x);
      float fineDetail = e - fine.at<float>(y, x);
      float detail = .83f * (e - b) + .17f * fineDetail;
      // Limit enhancement at silhouettes and in very noisy shadows.
      float visibility = std::clamp((e + 5.f) * .5f, 0.f, 1.f);
      float local = contrast * (.014f + .018f * wide) * visibility *
                    tanhf(detail * 1.9f) / (1.f + detail * detail);
      float shoulder = .5f + .5f * tanhf((b - .56f) * .81f);
      float toe = .5f - .5f * tanhf((b + 1.86f) * 1.2f);
      float balance = .30f - pressure * .59f - black * toe;
      // Reserve space for bright expanses, leaving small reflections
      // and dark silhouettes alone. Keep fine texture in the shoulder.
      float area = std::min(1.f, 1.8f * broad.at<float>(y, x));
      float diffuse = reserve * area *
                      (.5f + .5f * tanhf((b - high + 1.18f) * 1.6f));
      float texture = tanhf(fineDetail * 2.f);
      local += diffuse * (contrast * .015f * texture - .65f * local);
      gain.at<float>(y, x) = amount * (balance + local) - rolloff * shoulder
                           - recovery * diffuse;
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
  bool useHdr = mapping > 0 && compression > 1;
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
  if (useHdr)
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
      float gainEV = useHdr ? mapping * hdr.at<float>(y, x) : 0.f;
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
