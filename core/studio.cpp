#include "studio.h"
#include "internal.h"
#include "cr3.h"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef small
#endif
#include <algorithm>
#include <array>
#include <cmath>
#ifndef __ANDROID__
#include <filesystem>
#endif
#include <libraw/libraw.h>
#include <memory>
#include <mutex>
#include <sstream>
#include <turbojpeg.h>
using namespace cv;
using namespace std;

static int openRaw(LibRaw &raw, const char *path) {
#ifdef _WIN32
  int count = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
  if (count <= 0)
    return LIBRAW_IO_ERROR;
  wstring wide(static_cast<size_t>(count), L'\0');
  if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wide.data(), count))
    return LIBRAW_IO_ERROR;
  return raw.open_file(wide.c_str());
#else
  return raw.open_file(path);
#endif
}
static void check(int code) {
  if (code)
    throw runtime_error(libraw_strerror(code));
}
static string metadata(const char *path) {
  LibRaw raw;
  check(openRaw(raw, path));
  auto &d = raw.imgdata;
  auto &s = d.sizes;
  ostringstream out;
  out << d.idata.model << '\t' << d.lens.Lens << '\t' << d.other.focal_len
      << '\t' << d.lens.FocalLengthIn35mmFormat << '\t'
      << (s.flip & 4 ? s.height : s.width) << '\t'
      << (s.flip & 4 ? s.width : s.height) << '\t' << d.other.aperture;
  return out.str();
}
// LibRaw has subtracted black and applied WB at this point, but has not
// interpolated the mosaic. Sparse highlights fall back to metadata.
class HighlightRaw : public LibRaw {
public:
  Vec3f white{1, 1, 1};
  Mat *chartMask = nullptr;
  static constexpr float clippedFraction = .995f;

private:
  static constexpr int bins = 1024;
  using Histogram = std::array<unsigned, bins + 2>;

  static float plateau(const Histogram &h) {
    // Accept a sharp pile-up above half the declared white only if the
    // upper tail is nearly empty. Never normalize to the brightest sample.
    unsigned above = h[bins + 1];
    for (int i = bins - 1; i >= bins / 2 + 4; --i) {
      unsigned peak = h[i - 1] + h[i] + h[i + 1];
      unsigned below = h[i - 4] + h[i - 3] + h[i - 2];
      if (peak >= 64 && peak > 5 * below && peak > 10 * above)
        return i >= bins - 4 ? 1.f : (i - .5f) / bins;
      above += h[i + 1];
    }
    return 1.f;
  }

  void scale_colors_loop(float gains[4]) override {
    LibRaw::scale_colors_loop(gains);
    const auto &d = imgdata;
    if (d.idata.filters <= 1000 || d.idata.colors != 3)
      return;
    Histogram hist[4]{};
    Vec4f limits = Vec4f::all(1);
    for (int c = 0; c < 4; ++c) {
      float nominal = d.color.pre_mul[c];
      if (nominal > 0 && nominal <= 1)
        limits[c] = nominal;
    }
    const size_t count = size_t(d.sizes.iwidth) * d.sizes.iheight;
    // Odd stride samples both Bayer phases also in full-size mode.
    for (size_t i = 0; i < count; i += 7)
      for (int c = 0; c < 4; ++c) {
        unsigned v = d.image[i][c];
        float limit = limits[c] * 65535.f;
        if (v >= .5f * limit)
          ++hist[c][int(min(float(bins + 1), v * bins / limit))];
      }
    for (int c = 0; c < 4; ++c)
      limits[c] *= plateau(hist[c]);
    white = Vec3f(limits[0], limits[1], limits[2]);
    // Some modes leave the fourth plane empty. Combine only observed
    // green peaks for the three-channel image.
    if (limits[3] < d.color.pre_mul[3])
      white[1] = min(white[1], limits[3]);
    if (chartMask && d.params.half_size) {
      // Each packed pixel still holds the four individual sensor sites.
      // Capture clipping here, before LibRaw averages the two greens.
      Mat packed(d.sizes.iheight, d.sizes.iwidth, CV_16UC4, d.image);
      Vec4f end = limits * (65535.f * clippedFraction);
      inRange(packed, Scalar::all(0), Scalar(end), *chartMask);
      bitwise_not(*chartMask, *chartMask);
    }
  }
};

static float smooth(float t) {
  t = clamp(t, 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

static void recoverHighlights(Mat &linear, Vec3f white, bool half) {
  const Vec3f invWhite(1 / white[0], 1 / white[1], 1 / white[2]);
  // A small immutable guide keeps the search radius consistent across
  // resolutions and avoids reading pixels being reconstructed in parallel.
  Mat guide;
  // Sample, rather than average, so clipped points cannot masquerade
  // as valid chromaticity when mixed with shadows at an edge.
  int step = half ? 3 : 6;
  resize(linear, guide,
         Size((linear.cols + step - 1) / step, (linear.rows + step - 1) / step),
         0, 0, INTER_NEAREST);
  parallel_for_(Range(0, linear.rows), [&](const Range &rows) {
    for (int y = rows.start; y < rows.end; ++y) {
      auto row = linear.ptr<Vec3w>(y);
      for (int x = 0; x < linear.cols; ++x) {
        auto &v = row[x];
        if (v[0] < .975f * white[0] && v[1] < .975f * white[1] &&
            v[2] < .975f * white[2])
          continue;
        // A warm light can saturate red before green despite its higher limit.
        Vec3f level = Vec3f(v).mul(invWhite);
        int first = 0, left = 1, right = 2;
        if (level[first] < level[left]) swap(first, left);
        if (level[left] < level[right]) swap(left, right);
        if (level[first] < level[left]) swap(first, left);
        const Vec3f original(v);
        float clipped = smooth((level[first] - .975f) / .02f);
        float multi = clipped * smooth((level[left] - .94f) / .055f);
        if (multi > 0) {
          // Keep the last measured channel. Its rise towards saturation
          // controls how quickly the clipped pair converges to white.
          float peak = max(original[first], original[left]);
          float rise = smooth((level[right] - .18f) / .62f);
          float whiteOut = smooth((level[right] - .80f) / .14f);
          float target = max(peak, original[right]);
          for (int c : {first, left})
            v[c] = saturate_cast<ushort>(original[c] + multi * rise * (target - original[c]));
          v[right] = saturate_cast<ushort>(original[right] + multi * whiteOut *
                                          (target - original[right]));
          if (multi == 1)
            continue;
        }
        float mean = .5f * (original[left] + original[right]);
        if (mean <= original[first])
          continue;
        float weight = (1 - multi) * clipped *
                       smooth((min(original[left], original[right]) / white[first] - .60f) * 5.f);
        if (weight == 0)
          continue;
        float neutral = smooth((mean / white[first] - 1.f) * 2.f);
        float recovered = mean;
        {
          // Estimate the missing channel from nearby unclipped samples
          // with similar chromaticity. Avoid borrowing across colour edges.
          float fraction = original[left] / (2 * mean);
          float total = 0, sum = 0;
          float gx = float(x) * guide.cols / linear.cols;
          float gy = float(y) * guide.rows / linear.rows;
          for (int j = max(0, cvRound(gy) - 2);
               j <= min(guide.rows - 1, cvRound(gy) + 2); ++j) {
            for (int i = max(0, cvRound(gx) - 2);
                 i <= min(guide.cols - 1, cvRound(gx) + 2); ++i) {
              auto n = guide.at<Vec3w>(j, i);
              if (n[first] < .45f * white[first] || n[first] > .94f * white[first] ||
                  n[left] > .95f * white[left] || n[right] > .95f * white[right])
                continue;
              float pairSum = n[left] + n[right];
              if (pairSum < white[first] * .6f)
                continue;
              float match = smooth(1 - abs(n[left] / pairSum - fraction) * 20);
              float w = match / (1 + (gx - i) * (gx - i) + (gy - j) * (gy - j));
              total += w;
              sum += w * 2 * n[first] / pairSum;
            }
          }
          // Fade the estimate as a second channel clips. A noisy
          // neighbourhood must not reintroduce a large channel deficit.
          float confidence =
              smooth(total * .5f) * (1 - multi) * (1 - .75f * neutral);
          float ratio = clamp(sum / max(total, .001f), .975f, 1.12f);
          recovered += confidence * (max(original[first], mean * ratio) - mean);
          neutral *= 1 - confidence;
        }
        v[first] = saturate_cast<ushort>(v[first] + weight * (recovered - original[first]));
        for (int c : {left, right})
          v[c] = saturate_cast<ushort>(v[c] + weight * neutral * (mean - original[c]));
      }
    }
  });
}

static Frame decode(const char *path, int maxSide, int options, bool chart) {
  Frame f;
  HighlightRaw raw;
  struct Metadata {
    dng::Profile &dngProfile;
    cr3::Profile canon;
  } meta{f.profile, {}};
  raw.set_exifparser_handler([](void *ctx, int tag, int type, int len, unsigned order,
                                void *input, INT64 base) {
    auto &m = *static_cast<Metadata *>(ctx);
    if (tag == cr3::Profile::ctmdLensTag && type == 7)
      m.canon.read(static_cast<LibRaw_abstract_datastream *>(input), base, len);
    else
      dng::Profile::read(&m.dngProfile, tag, type, len, order, input, base);
  }, &meta);
  check(openRaw(raw, path));
  auto &d = raw.imgdata;
  auto &p = d.params;
  p.use_camera_wb = 1;
  p.no_auto_bright = 1;
  p.output_bps = 16;
  p.gamm[0] = p.gamm[1] = 1;
  p.output_color = 0;
  bool ahd = options & dng::AHD;
  p.half_size = maxSide == 1600 && !ahd;
  p.user_qual = ahd ? 3 : 0;
  int flip = d.sizes.flip;
  bool warp = (options & dng::Lens) && !f.profile.warps.empty();
  bool canon = (options & dng::Lens) && !warp &&
               meta.canon.matches(d.sizes.width, d.sizes.height);
  int sensorWidth = d.sizes.width, sensorHeight = d.sizes.height;
  if (warp || canon) p.user_flip = 0;
  p.highlight = 1;
  check(raw.unpack());
  // Half-size processing clears filters during interpolation.
  const bool bayer = d.idata.filters > 1000 && d.idata.colors == 3;
  if (canon && bayer) cr3::alignChannels(raw);
  if (chart) raw.chartMask = &f.clipped;
  check(raw.dcraw_process());
  const float ev = d.color.dng_levels.baseline_exposure;
  if (std::isfinite(ev) && std::abs(ev) < 10)
    f.baseline = ev;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++)
      f.rgb(i, j) = d.color.rgb_cam[i][j];
  for (int i = 0; i < 3; ++i) {
    f.wb[i] = d.color.pre_mul[i];
    for (int j = 0; j < 3; ++j)
      for (int k = 0; k < 2; ++k)
        f.cm[k](i, j) = d.color.dng_color[k].colormatrix[i][j];
  }
  int w, h, c, b;
  raw.get_mem_image_format(&w, &h, &c, &b);
  if (c != 3 || b != 16 || w < 2 || h < 2)
    throw runtime_error("不支持的 RAW 通道或尺寸");
  Mat linear(h, w, CV_16UC3);
  check(raw.copy_mem_image(linear.data, linear.step, 0));
  const bool half = p.half_size;
  f.white = raw.white;
  raw.recycle();
  if (bayer)
    f.wbWhite = min({f.wb[0], f.wb[1], f.wb[2]});
  auto orient = [flip](Mat &image) {
    if (flip & 2) cv::flip(image, image, 0);
    if (flip & 1) cv::flip(image, image, 1);
    if (flip & 4) transpose(image, image);
  };
  if (!f.clipped.empty())
    orient(f.clipped);
  if (chart && f.clipped.size() != linear.size()) {
    // Linear RAW or a decoder that changed geometry after unpacking.
    Vec3f limit = f.white * (65535.f * HighlightRaw::clippedFraction);
    inRange(linear, Scalar::all(0), Scalar(limit[0], limit[1], limit[2]), f.clipped);
    bitwise_not(f.clipped, f.clipped);
  } else if (!chart && bayer && f.wbWhite > 0) {
    recoverHighlights(linear, f.white * 65535.f, half);
  }
  cr3::Profile::Table lut;
  if (canon) {
    lut = meta.canon.table(sensorWidth, sensorHeight);
    cr3::correct(linear, lut);
    orient(linear);
  } else if (warp) {
    f.profile.correct(linear);
    orient(linear);
  }
  if (maxSide && max(w, h) > maxSide) {
    double scale = double(maxSide) / max(w, h);
    resize(linear, linear, {}, scale, scale, INTER_AREA);
    if (chart)
      resize(f.clipped, f.clipped, linear.size(), 0, 0, INTER_AREA);
  }
  linear.convertTo(f.pixels, CV_32F, 1. / 65535);
  if (canon) cr3::shade(f.pixels, lut);
  return f;
}
static vector<uchar> jpeg(const Mat &m, int quality,
                          int subsampling = TJSAMP_444) {
  unique_ptr<void, decltype(&tjDestroy)> h(tjInitCompress(), tjDestroy);
  unsigned char *data = nullptr;
  unsigned long len = 0;
  if (!h)
    throw runtime_error("JPEG 初始化失败");
  int err = tjCompress2(h.get(), m.data, m.cols, m.step, m.rows, TJPF_RGB,
                        &data, &len, subsampling, quality, 0);
  unique_ptr<uchar, decltype(&tjFree)> bytes(data, tjFree);
  if (err)
    throw runtime_error(tjGetErrorStr2(h.get()));
  return {data, data + len};
}
static void limitSide(Mat &image, int side) {
  int longest = max(image.rows, image.cols);
  if (longest > side) {
    double scale = double(side) / longest;
    resize(image, image, Size(max(1, cvRound(image.cols * scale)),
                              max(1, cvRound(image.rows * scale))), 0, 0, INTER_AREA);
  }
}
// Gallery thumbnails come from the camera's embedded JPEG preview whenever it
// exists. Decode it at the largest TurboJPEG reduction that fits maxSide instead
// of rendering RAW, then only encode the small preview for the webview.
static vector<uchar> embeddedThumbnail(const char *path, int maxSide) {
  LibRaw raw;
  if (openRaw(raw, path))
    return {};
  auto &t = raw.imgdata.thumbnail;
  int orient = raw.imgdata.sizes.flip;
  if (raw.unpack_thumb() || t.tformat != LIBRAW_THUMBNAIL_JPEG ||
      !t.thumb || t.tlength < 4)
    return {};
  auto data = reinterpret_cast<unsigned char *>(t.thumb);
  unique_ptr<void, decltype(&tj3Destroy)> h(tj3Init(TJINIT_DECOMPRESS),
                                             tj3Destroy);
  if (!h || tj3DecompressHeader(h.get(), data, t.tlength))
    return {};
  int jw = tj3Get(h.get(), TJPARAM_JPEGWIDTH),
      jh = tj3Get(h.get(), TJPARAM_JPEGHEIGHT);
  if (jw <= 0 || jh <= 0)
    return {};
  if (!orient && max(jw, jh) <= maxSide)
    return vector<uchar>(data, data + t.tlength);
  int count = 0;
  auto factors = tj3GetScalingFactors(&count);
  if (!factors || count <= 0)
    return {};
  tjscalingfactor pick = factors[0], smallestPick = factors[0];
  double smallest = 1e9;
  long best = -1;
  for (int i = 0; i < count; i++) {
    int sw = TJSCALED(jw, factors[i]), sh = TJSCALED(jh, factors[i]);
    double ratio = double(factors[i].num) / factors[i].denom;
    if (ratio < smallest) {
      smallest = ratio;
      smallestPick = factors[i];
    }
    if (max(sw, sh) > maxSide)
      continue;
    long area = (long)sw * sh;
    if (area > best) {
      best = area;
      pick = factors[i];
    }
  }
  if (best < 0)
    pick = smallestPick;
  if (tj3SetScalingFactor(h.get(), pick))
    return {};
  int sw = TJSCALED(jw, pick), sh = TJSCALED(jh, pick);
  Mat image(sh, sw, CV_8UC3);
  if (tj3Decompress8(h.get(), data, t.tlength, image.data, sw * 3, TJPF_RGB))
    return {};
  // JPEG scaling stops at 1/8, still 1024 px for an 8K preview.
  limitSide(image, maxSide);
  if (orient & 4)
    transpose(image, image);
  if (orient & 2)
    flip(image, image, (orient & 4) ? 1 : 0);
  if (orient & 1)
    flip(image, image, (orient & 4) ? 0 : 1);
  return jpeg(image, 82, TJSAMP_420);
}
static Mat geometry(Mat m, const float *a) {
  int turns = (int(a[8]) % 4 + 4) % 4;
  if (turns)
    rotate(m, m, turns - 1);
  if (a[9] != 0) {
    double angle = abs(a[9]) * CV_PI / 180;
    double zoom =
        cos(angle) + sin(angle) * max(m.rows, m.cols) / min(m.rows, m.cols);
    auto x = getRotationMatrix2D(Point2f((m.cols - 1) * .5, (m.rows - 1) * .5),
                                 -a[9], zoom);
    warpAffine(m, m, x, m.size(), INTER_LINEAR, BORDER_REPLICATE);
  }
  int x = cvRound(m.cols * a[10]), y = cvRound(m.rows * a[11]);
  int w = min(m.cols - x, cvRound(m.cols * a[12])),
      h = min(m.rows - y, cvRound(m.rows * a[13]));
  if (x < 0 || y < 0 || w < 1 || h < 1)
    throw runtime_error("裁剪区域无效");
  return m(Rect(x, y, w, h));
}
color::Correction::Correction(const Matx33f &rgb, const float *a,
                              size_t count) {
  scale =
      Vec3f(exp2f(a[1] * .008f), exp2f(a[2] * .006f), exp2f(-a[1] * .008f)) *
      exp2f(a[0]);
  if (count == color::args) {
    for (int c = 0; c < 3; c++) {
      float gain = a[color::baseArgs + c];
      if (!(gain > 0) || !isfinite(gain))
        throw runtime_error("无效的灰阶增益");
      scale[c] *= gain;
    }
  }
  // Args 14..22 carry the fitted 3x3 correction matrix; neutral gains scale
  // the white-balanced camera channels before the camera matrix.
  linear = Matx33f(a + 14) * rgb * Matx33f::diag(scale);
}
// One preview and one zoom frame. Exports may reuse the zoom frame but
// never pin a large buffer solely for a one-off export.
static shared_ptr<const Frame> cachedFrame(const char *path, int options, int op) {
  const bool preview = op != 3 && op != 7 && op != 11;
  const int maxSide = preview ? 1600 : op == 11 ? 3200 : 0;
  struct Cache {
    mutex lock;
    string path;
    int mode = 0, maxSide = 0;
    bool chart = false;
    shared_ptr<const Frame> frame;
#ifndef __ANDROID__
    filesystem::file_time_type modified{};
#endif
  };
  static Cache frames[2];
  auto &cache = frames[preview];
  lock_guard<mutex> guard(cache.lock);
  const bool chart = op == 4 || op == 5;
  int mode = chart ? 0 : options & (dng::AHD | dng::Lens);
  bool stale = cache.path != path || cache.mode != mode || cache.chart != chart ||
               cache.maxSide != maxSide || !cache.frame;
#ifndef __ANDROID__
  error_code ec;
  auto modified = filesystem::last_write_time(filesystem::u8path(path), ec);
  stale |= bool(ec) || cache.modified != modified;
#endif
  if (!stale) return cache.frame;
  cache.frame.reset(); // Release the previous large buffer before decoding.
  auto fresh = make_shared<Frame>(decode(path, maxSide, mode, chart));
  fresh->tone = make_shared<GuideCache>();
  if (op != 3 && fresh->pixels.total() * fresh->pixels.elemSize() <= 768ull * 1024 * 1024) {
    cache.path = path;
    cache.mode = mode;
    cache.chart = chart;
    cache.maxSide = maxSide;
#ifndef __ANDROID__
    cache.modified = modified;
#endif
    cache.frame = fresh;
  }
  return fresh;
}
// 经曝光与曲线映射后的线性 RGB。饱和度均匀缩放色度，自然饱和度主要作用于
// 低饱和区域，避免已鲜艳的颜色进一步溢出；亮度保持不变。
static void adjustColor(float *c, float saturation, float vibrance) {
  if (saturation == 0 && vibrance == 0)
    return;
  float luma = c[0] * .2126f + c[1] * .7152f + c[2] * .0722f;
  float hi = max(c[0], max(c[1], c[2])), lo = min(c[0], min(c[1], c[2]));
  float s = hi > 1e-6f ? std::clamp((hi - lo) / hi, 0.f, 1.f) : 0.f;
  float factor = (1 + saturation) * (1 + vibrance * (1 - s));
  for (int k = 0; k < 3; k++)
    c[k] = luma + (c[k] - luma) * factor;
}
// Roll off the peak before reducing chroma. A luminance-only shoulder
// can leave saturated channels above white, especially after calibration.
static void fitGamut(float *c, float y) {
  float peak = std::max({c[0], c[1], c[2]});
  // A negative component after camera calibration also shifts hue when
  // clipped. Bring the whole colour toward the neutral axis together.
  float low = std::min({c[0], c[1], c[2]});
  if (low < 0) {
    float scale = y / (y - low);
    for (int k = 0; k < 3; ++k)
      c[k] = y + (c[k] - y) * scale;
    peak = y + (peak - y) * scale;
  }
  if (peak <= .75f)
    return;
  float over = peak - .75f;
  float limit = 1.f - .25f / (1.f + over / .25f);
  float dim = 1.f - .40f * (1.f - limit / peak);
  for (int k = 0; k < 3; ++k)
    c[k] *= dim;
  y *= dim;
  float span = peak * dim - y;
  float headroom = 1.f - y;
  if (span <= .75f * headroom)
    return;
  float excess = span - .75f * headroom;
  float scale = (headroom - .25f * headroom /
                 (1.f + excess / (.25f * headroom))) / span;
  for (int k = 0; k < 3; ++k)
    c[k] = y + (c[k] - y) * scale;
}

// Blend towards independent channel shoulders for bright colours.
// Undo the luminance shoulder first so a hot red channel can roll
// off while green still rises. Keep the midtone mapping.
static void mapHighlights(float *c, float t) {
  float peak = max({c[0], c[1], c[2]});
  float blend = max(smooth((t - color::shoulderStart) / .18f),
                    smooth((peak - .85f) / .45f) * smooth((t - .35f) / .4f));
  Vec3f channels(c);
  fitGamut(c, t);
  if (blend > 0) {
    float scale = color::inverseShoulder(t) / t;
    float inset = .18f * smooth((t - .52f) / .4f);
    for (int k = 0; k < 3; ++k) {
      float channel = channels[k] + inset * (t - channels[k]);
      float mapped = color::shoulder(max(0.f, channel * scale));
      c[k] += blend * (mapped - c[k]);
    }
  }
}

static Mat render(const Frame &f, const float *a, size_t count, int options,
                  float compression, float contrast, int samplesPerUnit = 8192) {
  color::Correction matrix(f.rgb, a, count);
  // A V5 neutral already encodes both chart white balance and exposure.
  // Never stack the camera's exposure defaults on top of that measurement.
  bool chart = count == color::args && Vec3f(a + color::baseArgs) != Vec3f::all(1);
  float base = color::legacyExposure();
  if (!chart) {
    if ((options & dng::Normalize) && f.wbWhite > 0)
      base = 1.f / f.wbWhite;
    if (options & dng::Baseline)
      base *= exp2f(f.baseline);
  }
  matrix.linear *= base;
  Vec<float, 5> controls(a[23] / 100, a[24] / 100, a[25] / 100,
                         compression, contrast);
  auto compute = [&] {
    return toneGuide(f, matrix, controls[0], controls[1], controls[2],
                     compression, contrast);
  };
  Mat guide;
  if (auto cache = f.tone) {
    lock_guard<mutex> guard(cache->lock);
    if (cache->guide.empty() || cache->matrix != matrix.linear ||
        cache->controls != controls) {
      cache->guide = compute();
      cache->matrix = matrix.linear;
      cache->controls = controls;
    }
    guide = cache->guide;
  } else {
    guide = compute();
  }
  bool profileCurve = (options & dng::Curve) && !f.profile.curve.empty();
  float hdr = a[23] * .01f * std::min(1.f, log2f(compression) * .5f);
  float saturation = a[26] * .01f, vibrance = a[27] * .01f;
  Mat out(f.pixels.size(), CV_8UC3);
  // Sample the same luminance curve for interactive and full-resolution output.
  const int steps = samplesPerUnit * 8;
  vector<float> curve(steps + 1);
  for (int i = 0; i <= steps; i++) {
    float x = float(i) / samplesPerUnit;
    float s = 1 / (1 + 8 * x), h = x / (x + .35f);
    float y = x * exp2f(.018f * (a[3] * h * h + a[4] * s) + .012f * a[5] * h);
    y += a[6] * .00055f * s * s;
    y = color::shoulder(y);
    y = max(0.f, y);
    float mapped = profileCurve ? f.profile.map(y) : y;
    // Fade out excess profile lift as we approach the shoulder. Keep
    // contrast between diffuse highlights and specular reflections.
    float lift = max(0.f, mapped - y);
    float u = std::clamp((y - .025f) / .22f, 0.f, 1.f);
    float result = mapped - hdr * u * u * (3 - 2 * u) * lift;
    curve[i] = i ? max(curve[i - 1], result) : result;
  }
  static const auto lut = [] {
    vector<uchar> t(65536);
    for (int i = 0; i < 65536; i++)
      t[i] = saturate_cast<uchar>(255 * color::srgb(i / 65535.f));
    return t;
  }();
  parallel_for_(Range(0, out.rows), [&](const Range &r) {
    for (int y = r.start; y < r.end; y++) {
      float gy = std::max(0.f, (y + .5f) * guide.rows / out.rows - .5f);
      int row = int(gy);
      const Vec2f *top = guide.empty() ? nullptr : guide.ptr<Vec2f>(row);
      const Vec2f *bottom =
          guide.empty() ? nullptr
                        : guide.ptr<Vec2f>(std::min(row + 1, guide.rows - 1));
      auto src = f.pixels.ptr<Vec3f>(y);
      auto dst = out.ptr<Vec3b>(y);
      for (int x = 0; x < out.cols; x++) {
        auto v = matrix * src[x];
        if (top) {
          auto adjustment = top[x] + (bottom[x] - top[x]) * (gy - row);
          float veil = adjustment[1];
          // Limit subtraction at dark edges and protect the black point.
          if (veil > 0)
            veil = std::min(veil,
                            .88f * std::max(0.f, std::min({v[0], v[1], v[2]})));
          v = (v - Vec3f::all(veil)) * (adjustment[0] / (1 - veil));
        }
        float l = max(0.f, v.dot(Vec3f(.2126f, .7152f, .0722f)));
        float u = min(float(steps - 1), l * samplesPerUnit);
        int j = int(u);
        float t = curve[j] + (u - j) * (curve[j + 1] - curve[j]);
        float gain = (t - curve[0]) / max(l, 1e-7f);
        float c[3];
        for (int k = 0; k < 3; k++)
          c[k] = v[k] * gain + curve[0];
        if (hdr > 0) {
          // Separate cool and warm tones without moving neutral greys
          // or changing luminance. Bound the shift in saturated colours.
          float shift = hdr * .32f *
                        std::clamp(c[2] - c[1], -.56f * t, .56f * t);
          c[0] -= shift;
          c[1] += shift * (.2126f / .7152f);
        }
        // Avoid amplifying small white-balance offsets in bright neutrals.
        // Leave explicit saturation and vibrance controls independent.
        float boost = hdr * .58f * (1.f - abs(vibrance));
        if (hdr > 0 && t > .28f) {
          float span = max({c[0], c[1], c[2]}) - min({c[0], c[1], c[2]});
          float neutral = clamp(1.f - span / (.35f * t), 0.f, 1.f);
          boost *= 1.f - neutral * clamp((t - .28f) * 3.f, 0.f, 1.f);
        }
        adjustColor(c, saturation, vibrance + boost);
        mapHighlights(c, t);
        for (int k = 0; k < 3; k++)
          dst[x][k] = lut[saturate_cast<ushort>(c[k] * 65535)];
      }
    }
  });
  if (a[7] > 0) {
    Mat clean;
    bilateralFilter(out, clean, 5, 1 + a[7] * .85, 1 + a[7] * .025);
    out = clean;
  }
  out = geometry(out, a);
  return out;
}
static string level(const Mat &image) {
  Mat gray;
  cvtColor(image, gray, COLOR_RGB2GRAY);
  Canny(gray, gray, 60, 145);
  vector<Vec4i> lines;
  HoughLinesP(gray, lines, 1, CV_PI / 720, 65, min(gray.cols, gray.rows) * .12,
              15);
  vector<double> scores(61);
  for (auto l : lines) {
    double x = l[2] - l[0], y = l[3] - l[1];
    int bin = cvRound(remainder(atan2(y, x) * 180 / CV_PI, 90.) * 2) + 30;
    if (bin >= 0 && bin <= 60)
      scores[bin] += hypot(x, y);
  }
  int best = max_element(scores.begin(), scores.end()) - scores.begin();
  if (scores[best] < min(gray.cols, gray.rows) * .45)
    throw runtime_error("没有可靠的水平或垂直线，请手动微调");
  return to_string((30 - best) * .5);
}
// Estimate a residual in the slider basis, since LibRaw already applied
// as-shot WB. Near-neutral surfaces and neutral edges vote independently.
static Vec2f residualWhite(const Frame &frame, const Vec3f &neutral) {
  const Mat &pixels = frame.pixels;
  // Evaluate signal strength relative to WB headroom, not the brightest
  // possible 16-bit code. Exclude both ends of clipped edges.
  float scale = 1.f / max(frame.wbWhite, 1.e-6f);
  Vec2f sums[2] = {};
  float weights[2] = {};
  auto vote = [&](Vec3f c, int group) {
    float lo = min({c[0], c[1], c[2]}), hi = max({c[0], c[1], c[2]});
    if (lo < .008f || hi > 2 * lo)
      return;
    float r = log2f(c[0] / c[1]), b = log2f(c[2] / c[1]);
    float w = expf(-6 * (r * r + b * b)) * min(1.f, lo * 12);
    sums[group] += Vec2f((b - r) / .016f, (r + b) / .012f) * w;
    weights[group] += w;
  };
  for (int y = 1; y < pixels.rows; y++)
    for (int x = 1; x < pixels.cols; x++) {
      Vec3f p = pixels.at<Vec3f>(y, x);
      if (nearClip(p, frame.white))
        continue;
      vote(p.mul(neutral) * scale, 0);
      for (auto q : {pixels.at<Vec3f>(y - 1, x), pixels.at<Vec3f>(y, x - 1)}) {
        if (nearClip(q, frame.white))
          continue;
        Vec3f d = (p - q).mul(neutral) * scale;
        vote(d[1] < 0 ? -d : d, 1);
      }
    }
  // Shrink to the camera prior on monochromatic or low-detail scenes.
  float n = float(pixels.total());
  Vec2f surface = sums[0] / (weights[0] + .08f * n);
  Vec2f edge = sums[1] / (weights[1] + .025f * n);
  // A uniform coloured wall supplies many surface votes but very little
  // independent evidence from edges. Prefer the camera WB in that case.
  float support = min(weights[0] / (.08f * n), weights[1] / (.025f * n));
  float agreement = 1.f / (1.f + float(norm(surface - edge)) / 18.f);
  Vec2f wb = (surface + edge) * (.5f * smooth(support) * agreement);
  return {roundf(clamp(wb[0], -16.f, 16.f)), roundf(clamp(wb[1], -12.f, 12.f))};
}

static string autoAdjust(const Frame &f, const float *input, int options,
                         float compression, float contrast) {
  Frame proxy = f;
  proxy.tone.reset(); // The analysis proxy has different pixels.
  double scale = min(1., 192. / max(f.pixels.cols, f.pixels.rows));
  Size size(max(1, cvRound(f.pixels.cols * scale)),
            max(1, cvRound(f.pixels.rows * scale)));
  resize(f.pixels, proxy.pixels, size, 0, 0, INTER_AREA);
  float a[color::args];
  copy_n(input, color::args, a);
  Vec3f neutral(a + color::baseArgs);
  Vec2f wb;
  bool neural = false;
#ifdef STUDIO_CCMNET
  if (neutral == Vec3f::all(1))
    neural = ccmWhite(f, wb);
#endif
  if (neural) {
    // Temper large departures from the camera prior in mixed lighting.
    wb *= .85f / std::max(1.f, float(norm(wb)) / 36.f);
    wb[0] = roundf(clamp(wb[0], -100.f, 100.f));
    wb[1] = roundf(clamp(wb[1], -100.f, 100.f));
  } else {
    wb = residualWhite(proxy, neutral);
  }
  a[0] = 0;
  a[1] = wb[0];
  a[2] = wb[1];
  // Meter the full scene before crop and denoise. Use the real display
  // pipeline so the camera curve, neutral gains and HDR tone mapping are included.
  fill(a + 7, a + 12, 0.f);
  a[12] = a[13] = 1;
  auto simulate = [&](float ev) {
    a[0] = ev;
    return render(proxy, a, color::args, options, compression, contrast, 512);
  };
  auto meter = [](const Mat &preview) {
    int hist[256] = {};
    for (int y = 0; y < preview.rows; y++)
      for (int x = 0; x < preview.cols; x++) {
        Vec3b p = preview.at<Vec3b>(y, x);
        ++hist[(54 * p[0] + 183 * p[1] + 19 * p[2]) >> 8];
      }
    auto percentile = [&](float q) {
      int rank = int(q * (preview.total() - 1));
      int i = 0;
      while (i < 255 && (rank -= hist[i]) >= 0)
        ++i;
      return float(i);
    };
    return Vec4f(percentile(.10f), percentile(.50f), percentile(.90f),
                 percentile(.98f));
  };
  Mat preview = simulate(0);
  Vec4f base = meter(preview);
  float bright = base[3];
  // A low median with a bright upper tail is typical of night lights or
  // silhouettes. A high lower decile indicates a genuinely high-key scene.
  const float grey = 255 * color::srgb(.18f);
  float key = base[1] / max(bright, 1.f);
  // Also allow some lift when even the upper decile is dim. Reserve
  // headroom for clipped textures even if the display curve has flattened.
  float lowKey = smooth(1 - base[2] / (2 * grey));
  float headroom = smooth((255 - bright) / (255 - grey) * 2);
  float liftConfidence = max(smooth(key * 2), lowKey) *
                         smooth(bright / grey) * headroom;
  float dimConfidence = 1 - smooth(base[0] / grey);
  bool learnedExposure = false;
  float ev = 0;
#ifdef STUDIO_CCMNET
  Mat target = exposureTarget(preview);
  learnedExposure = !target.empty();
  if (learnedExposure && bright >= 8) {
    // Fit the neural local correction to one global RAW exposure using
    // the actual HDR+ response. Ignore colour changes and limit leverage
    // of extreme local changes that a single slider cannot reproduce.
    auto luma = [](Vec3b p) {
      return .2126f * p[0] + .7152f * p[1] + .0722f * p[2];
    };
    Mat delta(preview.size(), CV_32F);
    for (int y = 0; y < preview.rows; ++y)
      for (int x = 0; x < preview.cols; ++x)
        delta.at<float>(y, x) = clamp(target.at<float>(y, x) -
            luma(preview.at<Vec3b>(y, x)), -65.f, 65.f);
    float step = mean(delta)[0] < 0 ? -.8f : .8f;
    Mat trial = simulate(step);
    double numerator = 0, denominator = 0, lift = 0, dim = 0;
    for (int y = 0; y < preview.rows; ++y)
      for (int x = 0; x < preview.cols; ++x) {
        float start = luma(preview.at<Vec3b>(y, x));
        float slope = (luma(trial.at<Vec3b>(y, x)) - start) / step;
        if (start < 6 || start > 249 || slope <= 0)
          continue;
        // Local contrast changes often darken a bright sky while lifting
        // the foreground. Weight the midtones and measure sign agreement.
        float weight = clamp((245 - start) / 75.f, .15f, 1.f);
        float change = delta.at<float>(y, x);
        lift += weight * max(change, 0.f);
        dim += weight * max(-change, 0.f);
        numerator += weight * slope * change;
        denominator += weight * (slope * slope + 225);
      }
    if (denominator > 0)
      ev = float(numerator / denominator);
    if (lift + dim > 0)
      ev *= float(std::abs(lift - dim) / (lift + dim));
  }
#endif
  if (!learnedExposure && bright >= 8) {
    // Use the centre of the central 80% alongside the median. Move only
    // partway to middle grey so the scene keeps its original tonal key.
    auto centre = [](Vec4f q) { return (q[0] + 2 * q[1] + q[2]) / 4; };
    float mid = centre(base);
    float target = .5f * (mid + grey);
    float step = target > mid ? 1.f : -1.f;
    float slope = (centre(meter(simulate(step))) - mid) / step;
    if (slope > 0)
      ev = (target - mid) / max(slope, grey / 8);
  }
  ev = clamp(ev, -1.5f, 1.5f);
  ev *= ev > 0 ? liftConfidence : dimConfidence;
  if (ev > .025f) {
    // Spend at most half of the highlight headroom remaining at P98.
    float rise = meter(simulate(ev))[3] - bright;
    if (rise > 0)
      ev *= min(1.f, .5f * (255 - bright) / rise);
  }
  ev = roundf(clamp(ev, -1.5f, 1.5f) * 20) / 20;
  return string(R"({"ccmnet":)") + (neural ? "true" : "false") +
         R"(,"zeroec":)" + (learnedExposure ? "true" : "false") +
         R"(,"values":[)" + to_string(ev) + "," + to_string(int(wb[0])) + "," +
         to_string(int(wb[1])) + "]}";
}

static int processImage(int op, const char *path, const float *a, size_t n,
                        void (*send)(void *, const void *, size_t), void *ctx,
                        int percent, int longest, StudioPixels encode) {
  auto text = [&](const string &s) { send(ctx, s.data(), s.size()); };
  try {
    if (op == 0) {
      text(metadata(path));
      return 0;
    }
    const bool tile = op == 10;
    constexpr int tileSide = 512;
    if (tile) op = n ? 2 : 1;
    Mat image;
    if (op == 1 || op == 9) {
      auto bytes = embeddedThumbnail(path, tile ? tileSide : 1024);
      if (op == 9 && bytes.empty()) return 0;
      if (!bytes.empty()) {
        send(ctx, bytes.data(), bytes.size());
        return 0;
      }
    }
    if (image.empty()) {
      int options = 0;
      float compression = 4, contrast = 50;
      if (n == color::args + 3) {
        compression = a[n - 2];
        contrast = a[n - 1];
        if (!(compression >= 1 && compression <= 16 &&
              contrast >= 0 && contrast <= 100))
          throw runtime_error("无效的 HDR+ 参数");
        n -= 2;
      }
      if ((op == 2 || op == 3 || op == 6 || op == 7 || op == 8 || op == 11) && n == color::args + 1) {
        float mask = a[color::args];
        if (!(mask >= 0 && mask <= 31) || mask != int(mask))
          throw runtime_error("无效的 RAW 选项");
        options = int(mask);
        --n;
      }
      auto frame = cachedFrame(path, options, op);
      const Frame &f = *frame;
      if (op == 4) {
        text(detect(f));
        return 0;
      }
      if (op == 5 && n == 8) {
        text(fit(f, a));
        return 0;
      }
      float base[color::baseArgs] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                     1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1,
                                     0, 0, 0, 0, 0};
      float normalized[color::args];
      std::copy_n(base, color::baseArgs, normalized);
      std::fill_n(normalized + color::baseArgs, 3, 1.f);
      if (op == 1 || op == 6)
        a = normalized;
      else if (n == 23 || n == 26) {
        std::copy_n(a, n, normalized);
        a = normalized;
      } else if (n == 28) {
        std::copy_n(a, n, normalized);
        a = normalized;
      } else if (n == 29) {
        // Legacy V5 layout: 26 base controls followed by three neutral gains.
        std::copy_n(a, 26, normalized);
        std::copy_n(a + 26, 3, normalized + color::baseArgs);
        a = normalized;
      } else if (n != color::args)
        throw runtime_error("参数错误");
      if (op == 8) {
        text(autoAdjust(f, a, options, compression, contrast));
        return 0;
      }
      image = render(f, a, color::args, options, compression, contrast);
      if (op == 6) {
        text(level(image));
        return 0;
      }
    }
    if (encode) {
      double scale = clamp(percent, 1, 100) / 100.;
      if (longest > 0)
        scale = min(scale, double(longest) / max(image.rows, image.cols));
      if (scale < 1)
        resize(image, image, Size(max(1, cvRound(image.cols * scale)),
                                  max(1, cvRound(image.rows * scale))), 0, 0, INTER_AREA);
      encode(ctx, image.data, image.cols, image.rows, image.step);
      return 0;
    }
    if (tile) limitSide(image, tileSide);
    auto bytes = jpeg(image, op == 3 ? 97 : op == 1 ? 82 : 93,
                      op == 1 ? TJSAMP_420 : TJSAMP_444);
    send(ctx, bytes.data(), bytes.size());
    return 0;
  } catch (const exception &e) {
    text(e.what());
    return -1;
  } catch (...) {
    text("RAW 处理失败");
    return -1;
  }
}

int studio(int op, const char *path, const float *a, size_t n,
           void (*send)(void *, const void *, size_t), void *ctx) {
  return processImage(op, path, a, n, send, ctx, 100, 0, nullptr);
}

int studio_export(const char *path, const float *a, size_t n, int percent,
                  int longest, StudioPixels encode,
                  void (*error)(void *, const void *, size_t), void *ctx) {
  return processImage(3, path, a, n, error, ctx, percent, longest, encode);
}
