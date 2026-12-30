#include "internal.h"
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <windows.h>

using namespace cv;

namespace {
constexpr int bins = 64, area = bins * bins;

// CCMNet uses overlapping box bins with intensity weights followed by
// square-root normalization. Rows run from positive to negative log(G/B).
void vote(float *hist, Vec3f rgb) {
  float g = logf(rgb[1] + 1e-9f);
  float x = 31.5f + (g - logf(rgb[0] + 1e-9f)) * (63.f / 5.7f);
  float y = 31.5f - (g - logf(rgb[2] + 1e-9f)) * (63.f / 5.7f);
  float weight = sqrtf(rgb.dot(rgb));
  int left = int(floorf(x)), top = int(floorf(y));
  for (int j = top; j <= top + 1; ++j)
    for (int i = left; i <= left + 1; ++i)
      if (unsigned(i) < bins && unsigned(j) < bins)
        hist[j * bins + i] += weight;
}

struct Predictor {
  Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "RawStudio"};
  Ort::Session session{nullptr};

  explicit Predictor(const char *name) {
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(nullptr, path, 32768);
    if (!length || length >= 32768)
      throw std::runtime_error("Cannot locate model directory");
    auto model = std::filesystem::path(path).parent_path() / name;
    Ort::SessionOptions settings;
    settings.SetIntraOpNumThreads(4);
    settings.SetInterOpNumThreads(1);
    session = Ort::Session(env, model.c_str(), settings);
  }

  Vec2f predict(float *hist, float *cm) {
    auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const int64_t h[] = {1, 2, bins, bins}, c[] = {2, 3, 3};
    Ort::Value inputs[] = {
        Ort::Value::CreateTensor<float>(mem, hist, 2 * area, h, 4),
        Ort::Value::CreateTensor<float>(mem, cm, 18, c, 3)};
    const char *names[] = {"hist", "cm"}, *outputs[] = {"uv"};
    auto result = session.Run(Ort::RunOptions{nullptr}, names, inputs, 2, outputs, 1);
    return Vec2f(result[0].GetTensorData<float>());
  }
};
} // namespace

// A dominant surface can pull the learned illuminant away from a smaller
// diffuse white. Check for a coherent near-neutral highlight cluster before
// trusting a large departure from the camera prior.
static Vec2f anchorWhite(const Mat &balanced, Vec3f white, Vec2f prediction) {
  std::vector<Vec3f> votes;
  for (int y = 0; y < balanced.rows; ++y) {
    const auto *row = balanced.ptr<Vec3f>(y);
    for (int x = 0; x < balanced.cols; ++x) {
      Vec3f p = row[x];
      float lo = std::min({p[0], p[1], p[2]});
      float hi = std::max({p[0], p[1], p[2]});
      if (lo < .025f || hi > 1.45f * lo || nearClip(p, white))
        continue;
      votes.emplace_back(lo, log2f(p[2] / p[0]) / .016f,
                         log2f(p[0] * p[2] / (p[1] * p[1])) / .012f);
    }
  }
  const size_t count = balanced.total() / 500;
  if (votes.size() < count)
    return prediction;
  std::nth_element(votes.begin(), votes.begin() + count, votes.end(),
                   [](Vec3f a, Vec3f b) { return a[0] > b[0]; });
  Vec2f sum{};
  float square = 0;
  for (size_t i = 0; i < count; ++i) {
    Vec2f v(votes[i][1], votes[i][2]);
    sum += v;
    square += v.dot(v);
  }
  Vec2f center = sum / float(count);
  float variance = std::max(0.f, square / count - center.dot(center));
  float trust = 1.f / (1.f + variance / 36.f);
  float gap = float(norm(prediction - center));
  float weight = trust * std::clamp(gap / 32.f, .2f, .9f);
  return prediction + (center - prediction) * weight;
}

bool ccmWhite(const Frame &frame, Vec2f &wb) {
  Vec3f gains = frame.wb;
  for (float v : gains.val)
    if (!std::isfinite(v) || v < .001f)
      return false;
  Matx33f cm[2] = {frame.cm[0], frame.cm[1]};
  for (int i = 0; i < 2; ++i)
    if (!checkRange(Mat(cm[i])) || std::abs(determinant(cm[i])) < 1e-6)
      cm[i] = cm[1 - i];
  if (!checkRange(Mat(cm[0])) || std::abs(determinant(cm[0])) < 1e-6)
    return false;

  Mat raw, balanced;
  resize(frame.pixels, balanced, Size(384, 256), 0, 0, INTER_AREA);
  // Undo LibRaw's per-channel multiplier, preserving linear sensor ratios.
  multiply(balanced, Scalar(1 / gains[0], 1 / gains[1], 1 / gains[2]), raw);
  Mat border;
  copyMakeBorder(raw, border, 1, 1, 1, 1, BORDER_REFLECT);
  // Fixed stripes avoid atomic bin updates and keep the reduction order
  // identical across thread counts.
  constexpr int stripes = 8;
  using Histogram = std::array<float, area * 2>;
  std::vector<Histogram> local(stripes, Histogram{});
  parallel_for_(Range(0, stripes), [&](const Range &range) {
    for (int k = range.start; k < range.end; ++k) {
      auto &h = local[k];
      for (int y = k * raw.rows / stripes; y < (k+1) * raw.rows / stripes; ++y) {
        auto row = raw.ptr<Vec3f>(y);
        for (int x = 0; x < raw.cols; ++x) {
          Vec3f p = row[x], edge{};
          if (nearClip(balanced.at<Vec3f>(y, x), frame.white))
            continue;
          for (int dy = 0; dy < 3; ++dy) {
            auto neighbors = border.ptr<Vec3f>(y + dy) + x;
            for (int dx = 0; dx < 3; ++dx) {
              Vec3f diff = p - neighbors[dx];
              for (int c = 0; c < 3; ++c)
                edge[c] += std::abs(diff[c]);
            }
          }
          vote(h.data(), p);
          vote(h.data() + area, edge * .125f);
        }
      }
    }
  });
  auto &hist = local[0];
  for (int i = 1; i < stripes; ++i)
    for (int j = 0; j < 2 * area; ++j)
      hist[j] += local[i][j];
  for (int k : {0, area}) {
    Mat h(1, area, CV_32F, hist.data() + k);
    float total = float(sum(h)[0]);
    if (total < 1e-6f)
      return false;
    sqrt(h / total, h);
  }
  static Predictor predictor("ccmnet.onnx");
  std::array<float, 18> matrices;
  for (int i = 0; i < 2; ++i)
    std::copy_n(cm[i].val, 9, matrices.data() + 9 * i);
  Vec2f uv = predictor.predict(hist.data(), matrices.data());
  // Convert predicted absolute log gains to residual stops relative to
  // as-shot. The existing warmth and tint controls span the two ratios.
  float r = uv[0] / logf(2.f) - log2f(gains[0] / gains[1]);
  float b = uv[1] / logf(2.f) - log2f(gains[2] / gains[1]);
  if (!std::isfinite(r + b))
    return false;
  wb = anchorWhite(balanced, frame.white, Vec2f((r - b) / .016f, -(r + b) / .012f));
  return true;
}

// ZeroEC CoTF consumes RGB display values, unlike CCMNet's sensor-space
// histograms. Keep only the target luminance, never the generated pixels.
Mat exposureTarget(const Mat &preview) {
  static Predictor predictor("zeroec.onnx");
  constexpr int side = 256, plane = side * side;
  Mat rgb;
  resize(preview, rgb, Size(side, side), 0, 0, INTER_LINEAR);
  std::vector<float> input(3 * plane);
  for (int i = 0; i < plane; ++i)
    for (int c = 0; c < 3; ++c)
      input[c * plane + i] = rgb.data[3 * i + c] / 255.f;
  const int64_t shape[] = {1, 3, side, side};
  auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
  auto tensor = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
  const char *in = "image", *out = "corrected";
  auto result = predictor.session.Run(Ort::RunOptions{nullptr}, &in, &tensor, 1, &out, 1);
  const float *p = result[0].GetTensorData<float>();
  Mat target(side, side, CV_32F);
  for (int i = 0; i < plane; ++i) {
    auto channel = [&](int c) { return std::clamp(p[c * plane + i], 0.f, 1.f); };
    target.ptr<float>()[i] = 255 * (.2126f * channel(0) + .7152f * channel(1) +
                                    .0722f * channel(2));
  }
  if (!checkRange(target))
    throw std::runtime_error("ZeroEC returned non-finite luminance");
  resize(target, target, preview.size(), 0, 0, INTER_AREA);
  return target;
}
