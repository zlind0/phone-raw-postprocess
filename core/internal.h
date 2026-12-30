#pragma once
#include "color.h"
#include "dng.h"
#include <opencv2/imgproc.hpp>
#include <string>
#include <mutex>
#include <memory>

inline bool nearClip(cv::Vec3f p, cv::Vec3f white) {
  for (int c = 0; c < 3; ++c)
    if (p[c] >= .975f * white[c])
      return true;
  return false;
}

struct GuideCache {
  std::mutex lock;
  cv::Matx33f matrix{};
  cv::Vec<float, 5> controls{};
  cv::Mat guide;
};
struct Frame {
  cv::Mat pixels; // linear white-balanced camera RGB
  cv::Matx33f rgb;
  dng::Profile profile;
  cv::Vec3f wb{};
  cv::Matx33f cm[2]{};
  cv::Vec3f white{1, 1, 1}; // measured channel limits in camera RGB
  cv::Mat clipped; // pre-recovery coverage, only needed for chart sampling
  float wbWhite = 1;
  float baseline = 0;
  std::shared_ptr<GuideCache> tone;
};
cv::Mat exposureTarget(const cv::Mat &);
bool ccmWhite(const Frame &, cv::Vec2f &);
std::string detect(const Frame &);
std::string fit(const Frame &, const float *);

cv::Mat toneGuide(const Frame &, const color::Correction &, float, float,
                  float, float, float);
