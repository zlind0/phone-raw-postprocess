#pragma once
#include "color.h"
#include "dng.h"
#include <opencv2/imgproc.hpp>
#include <string>
struct Frame {
  cv::Mat pixels; // linear white-balanced camera RGB
  cv::Matx33f rgb;
  dng::Profile profile;
  float wbWhite = 1;
  float baseline = 0;
};
std::string detect(const Frame &);
std::string fit(const Frame &, const float *);

cv::Mat toneGuide(const Frame &, const color::Correction &, float, float,
                  float, float, float);
