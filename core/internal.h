#pragma once
#include "color.h"
#include "dng.h"
#include <opencv2/imgproc.hpp>
#include <string>
struct Frame {
  cv::Mat pixels; // linear white-balanced camera RGB
  cv::Matx33f rgb;
  dng::Profile profile;
  cv::Vec3f wb{};
  cv::Matx33f cm[2]{};
  float wbWhite = 1;
  float baseline = 0;
};
cv::Mat exposureTarget(const cv::Mat &);
bool ccmWhite(const Frame &, cv::Vec2f &);
std::string detect(const Frame &);
std::string fit(const Frame &, const float *);

cv::Mat toneGuide(const Frame &, const color::Correction &, float, float,
                  float, float, float);
