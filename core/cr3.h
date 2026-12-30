#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include <libraw/libraw.h>
#ifdef small
#undef small
#endif
#include <opencv2/imgproc.hpp>

namespace cr3 {
// Estimate lateral CA directly on the Bayer mosaic. The first site of
// plane is red or blue. Adjacent green sites give a co-located reference.
// Compare gradients along the dominant radial axis in two-pixel CFA steps.
inline double channelScale(const unsigned short *plane, int stride, int w, int h) {
  struct Band {
    double green = 0, energy[5]{}, dot[5]{};
    int samples = 0;
  };
  std::array<Band, 10> bands{};
  int radius = std::max(w, h) / 2;
  if (radius < 64) return 1;
  for (int y = 12; y < h - 12; y += 12) {
    for (int x = 12; x < w - 12; x += 12) {
      int dx = x - w / 2, dy = y - h / 2;
      int distance = std::max(std::abs(dx), std::abs(dy));
      int bin = distance * 10 / radius;
      if (bin < 3) continue;
      int step = std::abs(dx) > std::abs(dy) ? (dx > 0 ? 2 : -2)
                                             : (dy > 0 ? 2 : -2) * stride;
      auto p = plane + size_t(y) * stride + x;
      auto green = [stride](const unsigned short *q) {
        return (q[-1] + q[1] + q[-stride] + q[stride]) * .25;
      };
      double g = green(p + step) - green(p - step);
      auto &band = bands[bin];
      band.green += g * g;
      ++band.samples;
      for (int i = 0; i < 5; ++i) {
        double c = p[(i - 1) * step] - p[(i - 3) * step];
        band.energy[i] += c * c;
        band.dot[i] += c * g;
      }
    }
  }

  // Subpixel peak of normalized gradient correlation. Require agreement
  // across multiple radii so a single colored edge cannot drive the warp.
  std::vector<double> estimates;
  for (int j = 3; j < 10; ++j) {
    auto &band = bands[j];
    if (band.samples < 128 || band.green == 0) continue;
    double scores[5]{};
    for (int i = 0; i < 5; ++i)
      if (band.energy[i] > 0)
        scores[i] = band.dot[i] / std::sqrt(band.green * band.energy[i]);
    int i = int(std::max_element(scores, scores + 5) - scores);
    if (i == 0 || i == 4 || scores[i] < .6) continue;
    double curvature = 2 * scores[i] - scores[i - 1] - scores[i + 1];
    if (curvature < .04) continue;
    double shift = 2 * (i - 2) + (scores[i + 1] - scores[i - 1]) / curvature;
    estimates.push_back(shift / (radius * (j + .5) / 10));
  }
  if (estimates.size() < 3) return 1;
  std::sort(estimates.begin(), estimates.end());
  double delta = estimates[estimates.size() / 2];
  if (std::abs(delta) * radius < .15 || std::abs(delta) * radius > 4) return 1;
  int agree = 0;
  for (double v : estimates)
    if (std::abs(v - delta) * radius < .55) ++agree;
  return agree >= 3 ? 1 + delta : 1;
}

inline void alignChannels(LibRaw &raw) {
  auto &d = raw.imgdata;
  auto &s = d.sizes;
  int stride = s.raw_pitch / sizeof(unsigned short);
  if (!d.rawdata.raw_image || stride < s.raw_width ||
      s.left_margin + s.width > s.raw_width || s.top_margin + s.height > s.raw_height)
    return;
  auto start = d.rawdata.raw_image + size_t(s.top_margin) * stride + s.left_margin;
  for (int y = 0; y < 2; ++y)
    for (int x = 0; x < 2; ++x) {
      int c = raw.COLOR(y, x);
      if (c == 0 || c == 2)
        d.params.aber[c] = channelScale(start + y * stride + x, stride,
                                        s.width - x, s.height - y);
    }
}

// Canon CTMD item 9, LensPacket 0x3040 (EOS RP). Other revisions have
// different offsets and sometimes multiple distortion curves.
class Profile {
  static constexpr int count = 18;
  using Curve = std::array<float, count>;
  Curve axis{}, light{}, distortion{};
  int width = 0, height = 0;

  float at(const Curve &curve, float r) const {
    auto next = std::upper_bound(axis.begin(), axis.end(), r);
    if (next == axis.end()) return curve.back();
    int i = int(next - axis.begin());
    float t = (r - axis[i - 1]) / (axis[i] - axis[i - 1]);
    return curve[i - 1] + t * (curve[i] - curve[i - 1]);
  }

public:
  static constexpr int ctmdLensTag = (9 << 20) | 0x80000 | 0x927c;

  bool parse(const unsigned char *data, size_t size) {
    width = height = 0;
    if (size < 10 || std::memcmp(data, "II*\0", 4)) return false;
    auto u16 = [&](size_t i) { return data[i] | (data[i + 1] << 8); };
    auto u32 = [&](size_t i) { return u16(i) | (uint32_t(u16(i + 2)) << 16); };
    size_t dir = u32(4);
    if (dir < 8 || dir > size - 2) return false;
    size_t entries = u16(dir);
    if (entries > (size - dir - 2) / 12) return false;
    for (size_t j = 0; j < entries; ++j) {
      size_t tag = dir + 2 + 12 * j;
      if (u16(tag) != 0x4015 || u16(tag + 2) != 7) continue;
      size_t offset = u32(tag + 8);
      if (u32(tag + 4) != 1334 || offset > size || size - offset < 1334)
        return false;
      auto word = [&](int i) { return u16(offset + 2 * i); };
      if (word(0) != 0x3040 || word(1) != 1334 || !word(17) || !word(18) ||
          word(64) != count || word(65) != count || word(66) != count ||
          word(67) != 8191 || word(366) != 16384)
        return false;
      // Shared radial knots, relative illumination (Q13) and inverse
      // distortion ratio (Q14). The center has no explicit radius knot.
      for (int i = 0; i < count; ++i) {
        axis[i] = i ? word(182 + i) : 0;
        light[i] = word(67 + i) / 8192.f;
        distortion[i] = word(366 + i) / 16384.f;
        if ((i && (axis[i] <= axis[i - 1] || axis[i] != word(389 + i) ||
                   axis[i] * distortion[i] <= axis[i - 1] * distortion[i - 1])) ||
            light[i] <= 0 || light[i] > 1.5f ||
            distortion[i] < .5f || distortion[i] > 1.5f)
          return false;
      }
      if (axis.back() < 4095 || axis.back() > 8192) return false;
      width = word(17);
      height = word(18);
      return true;
    }
    return false;
  }

  void read(LibRaw_abstract_datastream *stream, INT64 base, int length) {
    // LibRaw invokes the callback just after the TIFF header and restores
    // its own stream position on return.
    if (length < 1334 || length > 65536 || base < 0 ||
        base > stream->size() - length || stream->seek(base, SEEK_SET))
      return;
    std::vector<unsigned char> bytes(length);
    if (stream->read(bytes.data(), 1, length) == length)
      parse(bytes.data(), bytes.size());
  }

  bool matches(int w, int h) const {
    return width && std::abs(w - width) <= 64 && std::abs(h - height) <= 64;
  }

  // The RP JPEG frame is slightly smaller than LibRaw's active rectangle.
  // Build one inverse map for geometry and shading, indexed by output radius.
  static constexpr int radius = 4095;
  using Table = std::array<cv::Vec2f, radius + 1>;
  Table table(int w, int h) const {
    Table lut;
    float scale = std::min({1.f, float(width) / w, float(height) / h});
    float peak = 1;
    for (int i = 0; i < count && axis[i] <= radius; ++i)
      peak = std::max(peak, distortion[i]);
    peak = std::max(peak, at(distortion, radius));
    scale /= peak;
    // Estimate the usable corner radius for barrel distortion by solving
    // r = R * k(r). Pincushion correction instead needs the inset above.
    float corner = radius;
    for (int i = 0; i < 6; ++i)
      corner = std::min(float(radius), radius * at(distortion, corner));
    for (int i = 0; i <= radius; ++i) {
      float k = scale * at(distortion, i * scale * corner / radius);
      float gain = light[0] / at(light, i * k);
      lut[i] = {k, std::clamp(gain, .75f, 4.f)};
    }
    return lut;
  }

  static cv::Vec2f lookup(const Table &lut, float x, float y, float factor) {
    float r = std::min(float(radius), std::sqrt(x * x + y * y) * factor);
    int i = std::min(int(r), radius - 1);
    return lut[i] + (lut[i + 1] - lut[i]) * (r - i);
  }
};
// Both passes use normalized radial coordinates, so shading can run after
// orientation and preview reduction without an extra full-size float frame.
inline void correct(cv::Mat &image, const Profile::Table &lut) {
  cv::Mat dst(image.size(), image.type());
  float cx = (image.cols - 1) * .5f, cy = (image.rows - 1) * .5f;
  constexpr int strip = 32;
  int strips = (image.rows + strip - 1) / strip;
  float factor = 2.f * Profile::radius / std::hypot(float(image.cols), float(image.rows));
  cv::parallel_for_(cv::Range(0, strips), [&](const cv::Range &range) {
    for (int i = range.start; i < range.end; ++i) {
      int top = i * strip;
      cv::Mat map(std::min(strip, image.rows - top), image.cols, CV_32FC2);
      for (int y = 0; y < map.rows; ++y) {
        auto row = map.ptr<cv::Vec2f>(y);
        float dy = top + y - cy;
        for (int x = 0; x < map.cols; ++x) {
          float dx = x - cx;
          float k = Profile::lookup(lut, dx, dy, factor)[0];
          row[x] = {cx + dx * k, cy + dy * k};
        }
      }
      cv::remap(image, dst.rowRange(top, top + map.rows), map, {},
                cv::INTER_LINEAR, cv::BORDER_REPLICATE);
    }
  });
  image = dst;
}

inline void shade(cv::Mat &image, const Profile::Table &lut) {
  float cx = (image.cols - 1) * .5f, cy = (image.rows - 1) * .5f;
  float factor = 2.f * Profile::radius / std::hypot(float(image.cols), float(image.rows));
  cv::parallel_for_(cv::Range(0, image.rows), [&](const cv::Range &range) {
    for (int y = range.start; y < range.end; ++y) {
      auto row = image.ptr<cv::Vec3f>(y);
      for (int x = 0; x < image.cols; ++x)
        row[x] *= Profile::lookup(lut, x - cx, y - cy, factor)[1];
    }
  });
}
} // namespace cr3
