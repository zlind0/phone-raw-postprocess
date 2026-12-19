#pragma once
#include <libraw/libraw.h>
#ifdef small
#undef small
#endif
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace dng {
enum Option { Baseline = 1, Curve = 2, Normalize = 4, AHD = 8, Lens = 16 };
struct Profile {
  std::vector<cv::Point2f> curve;
  std::vector<std::array<double, 8>> warps;

  float map(float x) const {
    auto it = std::lower_bound(curve.begin(), curve.end(), x,
                               [](auto p, float v) { return p.x < v; });
    if (it == curve.end()) return curve.back().y;
    if (it == curve.begin()) return it->y;
    auto prev = *(it - 1);
    return prev.y + (it->y - prev.y) * ((x - prev.x) / (it->x - prev.x));
  }

  template<class T> static T number(const unsigned char *p, bool little = false) {
    T value;
    unsigned char bytes[sizeof(T)];
    const unsigned short one = 1;
    if (little == (*reinterpret_cast<const unsigned char *>(&one) == 1))
      std::copy_n(p, sizeof(T), bytes);
    else
      std::reverse_copy(p, p + sizeof(T), bytes);
    std::memcpy(&value, bytes, sizeof(T));
    return value;
  }

  static void read(void *ctx, int tag, int type, int len, unsigned order,
                   void *input, INT64) {
    tag &= 0xffff;
    bool tone = tag == 50940 && type == 11 && len >= 4 && len <= 8192 && !(len % 2);
    bool lens = tag == 51022 && type == 7 && len >= 20 && len <= 65536;
    if (!tone && !lens) return;
    auto &self = *static_cast<Profile *>(ctx);
    auto stream = static_cast<LibRaw_abstract_datastream *>(input);
    std::vector<unsigned char> buf(tone ? len * 4 : len);
    if (stream->read(buf.data(), 1, buf.size()) != int(buf.size())) return;
    auto p = buf.data();
    if (tone) {
      std::vector<cv::Point2f> points;
      for (int i = 0; i < len; i += 2, p += 8) {
        float x = number<float>(p, order == 0x4949);
        float y = number<float>(p + 4, order == 0x4949);
        if (!(x >= 0 && x <= 1 && y >= 0 && y <= 1) ||
            (!points.empty() && x <= points.back().x)) return;
        points.emplace_back(x, y);
      }
      if (points.front().x == 0 && points.back().x == 1)
        self.curve = std::move(points);
      return;
    }
    // OpcodeList3 payloads are big-endian regardless of TIFF byte order.
    auto end = p + len;
    auto count = number<uint32_t>(p);
    p += 4;
    std::vector<std::array<double, 8>> list;
    for (uint32_t i = 0; i < count; ++i) {
      if (end - p < 16) return;
      auto id = number<uint32_t>(p), size = number<uint32_t>(p + 12);
      p += 16;
      if (size > end - p) return;
      if (id == 1 && size == 68 && number<uint32_t>(p) == 1) {
        std::array<double, 8> k;
        for (int j = 0; j < 8; ++j) {
          k[j] = number<double>(p + 4 + 8 * j);
          if (!std::isfinite(k[j]) || std::abs(k[j]) > 100) return;
        }
        if (k[6] < 0 || k[6] > 1 || k[7] < 0 || k[7] > 1) return;
        if (k[0] != 1 || k[1] || k[2] || k[3] || k[4] || k[5])
          list.push_back(k);
      }
      p += size;
    }
    self.warps = std::move(list);
  }

  // Single-plane WarpRectilinear in unrotated sensor coordinates.
  void correct(cv::Mat &image) const {
    for (const auto &k : warps) {
      double cx = image.cols * k[6], cy = image.rows * k[7];
      double radius = std::hypot(std::max(cx, image.cols - cx),
                                 std::max(cy, image.rows - cy));
      cv::Mat dst(image.size(), image.type());
      constexpr int stripHeight = 32;
      auto correctStrip = [&](int top) {
        cv::Mat mapXY(std::min(stripHeight, image.rows - top), image.cols, CV_32FC2);
        for (int y = 0; y < mapXY.rows; ++y) {
          auto row = mapXY.ptr<cv::Vec2f>(y);
          double v = (top + y + .5 - cy) / radius;
          for (int x = 0; x < image.cols; ++x) {
            double u = (x + .5 - cx) / radius, r = u*u + v*v;
            double a = k[0] + r * (k[1] + r * (k[2] + r * k[3]));
            double dx = u*a + k[5]*(r + 2*u*u) + 2*k[4]*u*v;
            double dy = v*a + k[4]*(r + 2*v*v) + 2*k[5]*u*v;
            row[x] = {float(cx + radius*dx - .5), float(cy + radius*dy - .5)};
          }
        }
        cv::remap(image, dst.rowRange(top, top + mapXY.rows), mapXY, {},
                  cv::INTER_LINEAR, cv::BORDER_REPLICATE);
      };
      int strips = (image.rows + stripHeight - 1) / stripHeight;
      cv::parallel_for_(cv::Range(0, strips), [&](const cv::Range &range) {
        for (int i = range.start; i < range.end; ++i)
          correctStrip(i * stripHeight);
      });
      image = dst;
    }
  }
};
} // namespace dng
