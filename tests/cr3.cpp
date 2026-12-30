#include "../core/cr3.h"

#include <cstdio>
#include <vector>

static void put16(std::vector<unsigned char> &v, size_t idx, unsigned val) {
  v[idx * 2] = static_cast<unsigned char>(val & 0xff);
  v[idx * 2 + 1] = static_cast<unsigned char>((val >> 8) & 0xff);
}

static std::vector<unsigned char> buildTiff() {
  static const unsigned kNodes[17] = {379, 757, 1136, 1514, 1893, 2271, 2650,
                                      3028, 3218, 3407, 3596, 3786, 3975, 4095,
                                      4164, 4353, 4543};
  std::vector<unsigned char> data(1334, 0);
  put16(data, 0, 0x3040);
  put16(data, 1, 1334);
  put16(data, 17, 6240);
  put16(data, 18, 4160);
  put16(data, 64, 18);
  put16(data, 65, 18);
  put16(data, 66, 18);
  for (int i = 0; i < 18; ++i) put16(data, 67 + i, 8191 - i);   // 照度
  for (int i = 0; i < 17; ++i) put16(data, 183 + i, kNodes[i]);  // 轴1
  for (int i = 0; i < 17; ++i) put16(data, 344 + i, kNodes[i]);  // 轴2
  for (int i = 0; i < 18; ++i) put16(data, 366 + i, 16384 - i);  // 畸变比例
  for (int i = 0; i < 17; ++i) put16(data, 390 + i, kNodes[i]);  // 轴3

  std::vector<unsigned char> tiff;
  tiff.insert(tiff.end(), {'I', 'I', 42, 0, 8, 0, 0, 0});  // II, 42, IFD@8
  tiff.insert(tiff.end(), {1, 0});                        // 一个 tag
  tiff.insert(tiff.end(), {0x15, 0x40, 7, 0, 0x36, 0x05, 0, 0, 26, 0, 0, 0});
  tiff.insert(tiff.end(), {0, 0, 0, 0});                  // 无后续 IFD
  tiff.insert(tiff.end(), data.begin(), data.end());
  return tiff;
}

static bool rejects(const std::vector<unsigned char> &t, const char *why) {
  cr3::Profile p;
  if (p.parse(t.data(), t.size())) {
    std::fprintf(stderr, "FAIL: %s was accepted\n", why);
    return false;
  }
  return true;
}

static bool checkAberration() {
  const int w = 2400, h = 1600;
  const double cx = (w - 1) * 0.5, cy = (h - 1) * 0.5;

  auto tex = [](double r, double c) {
    return static_cast<unsigned short>(
      32768 + 10000.0 * std::sin(r * 0.24) * std::cos(c * 0.24));
  };

  std::vector<unsigned short> bayer(static_cast<size_t>(w) * h, 0);
  if (cr3::channelScale(bayer.data(), w, w, h) != 1) return false;
  for (double scale : {1.0008, 1., .9992}) {
    for (int r = 0; r < h; ++r) {
      for (int c = 0; c < w; ++c) {
        bool red = !(r & 1) && !(c & 1);
        bayer[r * w + c] = red ? tex((r - cy) / scale + cy, (c - cx) / scale + cx)
                               : tex(r, c);
      }
    }
    double est = cr3::channelScale(bayer.data(), w, w, h);
    if (std::abs(est - scale) > .00025) return false;
  }
  return true;
}

int main() {
  if (!checkAberration()) {
    std::fprintf(stderr, "FAIL: lateral chromatic aberration estimate\n");
    return 1;
  }
  auto good = buildTiff();
  cr3::Profile ok;
  if (!ok.parse(good.data(), good.size())) {
    std::fprintf(stderr, "FAIL: valid TIFF rejected\n");
    return 1;
  }

  if (!ok.matches(6264, 4180) || ok.matches(3120, 2080)) return 1;
  auto lut = ok.table(6264, 4180);
  if (lut.front()[1] != 1 || lut.back()[1] <= 1 ||
      lut.back()[0] >= lut.front()[0] || lut.front()[0] > 1) return 1;

  auto trunc = good;
  trunc.resize(trunc.size() - 10);
  if (!rejects(trunc, "truncated TIFF")) return 1;

  auto badType = good;
  badType[12] = 3;  // tag 类型改为 SHORT
  if (!rejects(badType, "wrong tag type")) return 1;

  auto badOff = good;
  badOff[18] = 0xff;
  badOff[19] = 0xff;  // 数据偏移越界
  if (!rejects(badOff, "out-of-range offset")) return 1;

  auto badAxis = good;
  put16(badAxis, 13 + 184, 379);
  put16(badAxis, 13 + 391, 379);
  if (!rejects(badAxis, "non-ascending axis")) return 1;

  auto zeroLux = good;
  put16(zeroLux, 13 + 70, 0);  // 照度为 0
  if (!rejects(zeroLux, "zero illuminance")) return 1;

  std::printf("all cr3 tests passed\n");
  return 0;
}
