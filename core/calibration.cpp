#include "color.h"
#include "internal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>
using namespace cv;
using namespace std;
using Quad = array<Point2f, 4>;
using Patches = array<Vec3f, 24>;

// Classic 24 sRGB reference (approximate; replace with measured patches if available).
static const int chart[24][3] = {
    {115, 82, 68},   {194, 150, 130}, {98, 122, 157},  {87, 108, 67},
    {133, 128, 177}, {103, 189, 170}, {214, 126, 44},  {80, 91, 166},
    {193, 90, 99},   {94, 60, 108},   {157, 188, 64},  {224, 163, 46},
    {56, 61, 150},   {70, 148, 73},   {175, 54, 60},   {231, 199, 31},
    {187, 86, 149},  {8, 133, 161},   {243, 243, 242}, {200, 200, 200},
    {160, 160, 160}, {122, 122, 121}, {85, 85, 85},    {52, 52, 52}};

static Vec3f reference(int i) {
  Vec3f v;
  for (int k = 0; k < 3; k++) {
    float x = chart[i][k] / 255.f;
    v[k] = x > .04045f ? powf((x + .055f) / 1.055f, 2.4f) : x / 12.92f;
  }
  return v;
}

static Vec3f lab(Vec3f v) {
  for (float &c : v.val)
    c = max(0.f, c);
  v = Matx33f(.4124564, .3575761, .1804375, .2126729, .7151522, .072175,
              .0193339, .119192, .9503041) *
      v;
  v[0] /= .95047f;
  v[2] /= 1.08883f;
  for (float &x : v.val)
    x = x > .008856f ? cbrtf(x) : 7.787f * x + 16.f / 116;
  return {116 * v[1] - 16, 500 * (v[0] - v[1]), 200 * (v[1] - v[2])};
}

// CIEDE2000 on CIELAB triples.
static double deltaE00(Vec3f x, Vec3f y) {
  const double pi = 3.14159265358979323846;
  double L1 = x[0], a1 = x[1], b1 = x[2];
  double L2 = y[0], a2 = y[1], b2 = y[2];
  double C1 = hypot(a1, b1), C2 = hypot(a2, b2);
  double Cb = (C1 + C2) / 2;
  double Cb7 = pow(Cb, 7);
  double G = .5 * (1 - sqrt(Cb7 / (Cb7 + pow(25., 7))));
  double a1p = (1 + G) * a1, a2p = (1 + G) * a2;
  double C1p = hypot(a1p, b1), C2p = hypot(a2p, b2);
  double h1p = C1p == 0 ? 0 : atan2(b1, a1p) * 180 / pi;
  double h2p = C2p == 0 ? 0 : atan2(b2, a2p) * 180 / pi;
  if (h1p < 0)
    h1p += 360;
  if (h2p < 0)
    h2p += 360;
  double dLp = L2 - L1, dCp = C2p - C1p, dhp = 0;
  if (C1p * C2p != 0) {
    dhp = h2p - h1p;
    if (dhp > 180)
      dhp -= 360;
    else if (dhp < -180)
      dhp += 360;
  }
  double dHp = 2 * sqrt(C1p * C2p) * sin(dhp * pi / 360);
  double Lbar = (L1 + L2) / 2, Cbarp = (C1p + C2p) / 2, hbarp;
  if (C1p * C2p == 0) {
    hbarp = h1p + h2p;
  } else if (fabs(h1p - h2p) <= 180) {
    hbarp = (h1p + h2p) / 2;
  } else if (h1p + h2p < 360) {
    hbarp = (h1p + h2p + 360) / 2;
  } else {
    hbarp = (h1p + h2p - 360) / 2;
  }
  double T = 1 - .17 * cos((hbarp - 30) * pi / 180) +
             .24 * cos(2 * hbarp * pi / 180) +
             .32 * cos((3 * hbarp + 6) * pi / 180) -
             .20 * cos((4 * hbarp - 63) * pi / 180);
  double dtheta = 30 * exp(-pow((hbarp - 275) / 25, 2));
  double Cbarp7 = pow(Cbarp, 7);
  double Rc = 2 * sqrt(Cbarp7 / (Cbarp7 + pow(25., 7)));
  double Sl =
      1 + .015 * pow(Lbar - 50, 2) / sqrt(20 + pow(Lbar - 50, 2));
  double Sc = 1 + .045 * Cbarp;
  double Sh = 1 + .015 * Cbarp * T;
  double Rt = -sin(2 * dtheta * pi / 180) * Rc;
  return sqrt(pow(dLp / Sl, 2) + pow(dCp / Sc, 2) + pow(dHp / Sh, 2) +
              Rt * (dCp / Sc) * (dHp / Sh));
}

// Linear scene RGB after the renderer's luminance shoulder, before sRGB encoding.
static Vec3f response(Vec3f v) {
  float l = max(0.f, v.dot(Vec3f(.2126f, .7152f, .0722f)));
  float y = color::shoulder(l);
  v *= y / max(l, 1.e-7f);
  for (float &c : v.val)
    c = clamp(c, 0.f, 1.f);
  return v;
}

static double patchError(Vec3f linear, int i) {
  return deltaE00(lab(response(linear)), lab(reference(i)));
}

static const Quad targetQuad = {Point2f(0, 0), {600, 0}, {600, 400}, {0, 400}};

static Patches sample(const Frame &f, const Quad &q) {
  Mat patches, clipped;
  auto transform = getPerspectiveTransform(q.data(), targetQuad.data());
  warpPerspective(f.pixels, patches, transform, Size(600, 400));
  if (!f.clipped.empty())
    warpPerspective(f.clipped, clipped, transform, patches.size());
  Patches out;
  for (int i = 0; i < 24; i++) {
    // Central fifth of each square avoids borders, print texture and seams.
    Rect center((i % 6) * 100 + 40, (i / 6) * 100 + 40, 20, 20);
    Mat area = patches(center);
    Mat mask = clipped.empty() ? Mat() : clipped(center);
    vector<float> values[3];
    values[0].reserve(area.total());
    values[1].reserve(area.total());
    values[2].reserve(area.total());
    for (int y = 0; y < area.rows; y++) {
      auto row = area.ptr<Vec3f>(y);
      for (int x = 0; x < area.cols; x++) {
        if (!mask.empty() && mask.at<uchar>(y, x))
          continue;
        for (int k = 0; k < 3; k++)
          values[k].push_back(row[x][k]);
      }
    }
    // Do not extrapolate a patch once clipping exceeds the trimmed tail.
    if (values[0].size() < .85 * area.total())
      throw runtime_error("第 " + to_string(i + 1) + " 个色块存在通道过曝，请降低曝光或避开反光");
    Vec3f avg(0, 0, 0), sd(0, 0, 0);
    for (int k = 0; k < 3; k++) {
      auto &v = values[k];
      sort(v.begin(), v.end());
      int lo = int(v.size() * .15), hi = int(v.size() * .85);
      double sum = 0, sq = 0;
      for (int j = lo; j < hi; j++) {
        sum += v[j];
        sq += double(v[j]) * v[j];
      }
      int n = max(1, hi - lo);
      avg[k] = float(sum / n);
      sd[k] = float(sqrt(max(0.0, sq / n - double(avg[k]) * avg[k])));
    }
    if ((avg[0] + avg[1] + avg[2]) / 3 < .002 ||
        norm(sd) > .25 * norm(avg) + .004)
      throw runtime_error("色块过曝或取样不均，请检查四角与反光");
    out[i] = avg;
  }
  return out;
}

static float intensity(Vec3f v) { return v[0] + v[1] + v[2]; }

static double score(const Frame &f, const Quad &q) {
  vector<Point2f> pts;
  for (int i = 0; i < 24; i++)
    pts.emplace_back(i % 6 * 100 + 50, i / 6 * 100 + 50);
  perspectiveTransform(pts, pts,
                       getPerspectiveTransform(targetQuad.data(), q.data()));
  double error = 0;
  Vec3f gray = f.pixels.at<Vec3f>(pts[18]);
  if (intensity(gray) < .03)
    return 1e6;
  for (int i = 0; i < 24; i++) {
    auto v = f.pixels.at<Vec3f>(pts[i]);
    for (int k = 0; k < 3; k++)
      v[k] *= .89f / max(gray[k], .001f);
    error += norm(lab(f.rgb * v) - lab(reference(i)));
  }
  return error / 24;
}

string detect(const Frame &f) {
  Mat g;
  cvtColor(f.pixels, g, COLOR_RGB2GRAY);
  double peak;
  minMaxLoc(g, nullptr, &peak);
  g.convertTo(g, CV_8U, 255 / max(peak, 1.e-6));
  GaussianBlur(g, g, Size(7, 7), 1.6);
  double best = 50;
  Quad result;
  for (int t = 2; t < 135; t += 1 + t / 10) {
    vector<vector<Point>> contours;
    Mat mask;
    morphologyEx(g < t, mask, MORPH_CLOSE,
                 getStructuringElement(MORPH_RECT, Size(13, 13)));
    findContours(mask, contours, RETR_LIST, CHAIN_APPROX_SIMPLE);
    for (auto &contour : contours) {
      if (contourArea(contour) < g.total() * .018)
        continue;
      vector<Point> p;
      vector<Point> hull;
      convexHull(contour, hull);
      approxPolyDP(hull, p, arcLength(hull, true) * .022, true);
      if (p.size() != 4 || !isContourConvex(p))
        continue;
      if (contourArea(p, true) < 0)
        reverse(p.begin(), p.end());
      for (int j = 0; j < 4; j++) {
        Quad q;
        for (int i = 0; i < 4; i++)
          q[i] = p[(i + j) % 4];
        auto err = score(f, q);
        if (err < best) {
          best = err;
          result = q;
        }
      }
    }
  }
  if (best >= 50)
    throw runtime_error("未识别色卡，请手动定位");
  ostringstream o;
  o << "[";
  for (int i = 0; i < 4; i++)
    o << (i ? "," : "") << result[i].x / g.cols << "," << result[i].y / g.rows;
  return o.str() + "]";
}

// Fit C = I + U with every row summing to one, so neutral samples stay neutral.
// The two free parameters per row come from subtracting the third column.
static Matx33f fitMatrix(const Patches &q, int skip) {
  Matx33f C = Matx33f::eye();
  for (int k = 0; k < 3; k++) {
    double a00 = 0, a01 = 0, a11 = 0, b0 = 0, b1 = 0;
    for (int i = 0; i < 18; i++) {
      if (i == skip)
        continue;
      const Vec3f &v = q[i];
      double x0 = v[0] - v[2], x1 = v[1] - v[2];
      double y = reference(i)[k] - v[k];
      a00 += x0 * x0;
      a01 += x0 * x1;
      a11 += x1 * x1;
      b0 += x0 * y;
      b1 += x1 * y;
    }
    double det = a00 * a11 - a01 * a01;
    if (abs(det) < 1e-14)
      throw runtime_error("色卡样本不足，无法拟合色彩矩阵");
    double u0 = (a11 * b0 - a01 * b1) / det;
    double u1 = (a00 * b1 - a01 * b0) / det;
    double e[3] = {k == 0 ? 1.0 : 0.0, k == 1 ? 1.0 : 0.0,
                   k == 2 ? 1.0 : 0.0};
    C(k, 0) = float(e[0] + u0);
    C(k, 1) = float(e[1] + u1);
    C(k, 2) = float(e[2] - u0 - u1);
  }
  return C;
}

string fit(const Frame &f, const float *a) {
  Quad q;
  for (int j = 0; j < 4; j++)
    q[j] = {a[j * 2] * f.pixels.cols, a[j * 2 + 1] * f.pixels.rows};
  vector<Point2f> polygon(q.begin(), q.end());
  if (!isContourConvex(polygon) ||
      contourArea(polygon, true) < f.pixels.total() * .006)
    throw runtime_error("四角顺序或色卡面积无效");

  auto p = sample(f, q);
  for (int i = 19; i < 24; i++)
    if (intensity(p[i - 1]) <= intensity(p[i]))
      throw runtime_error("请确认白块到黑块的顺序，色卡方向可能旋转了");

  // Camera-space grey gains: geometric mean over all six neutral patches.
  Vec3f gain(0, 0, 0);
  for (int k = 0; k < 3; k++) {
    double sum = 0;
    for (int i = 18; i < 24; i++) {
      Vec3f r = reference(i);
      float target = (r[0] + r[1] + r[2]) / 3;
      sum += log(max(double(target), 1e-6) / max(double(p[i][k]), 1e-6));
    }
    gain[k] = float(exp(sum / 6));
    if (!isfinite(gain[k]) || gain[k] < .05f || gain[k] > 20.f)
      throw runtime_error("灰阶增益异常，请检查色卡方向与取样位置");
  }

  Patches base;
  for (int i = 0; i < 24; i++)
    base[i] = p[i].mul(gain);

  // Pick the overall exposure scale of the grey-derived gains together with
  // the matrix fit. The renderer has a highlight shoulder, so matching mid
  // greys algebraically does not minimise rendered error on the whole chart.
  auto cost = [&](double k) {
    Patches q;
    for (int i = 0; i < 24; i++)
      q[i] = base[i] * float(k);
    auto C = fitMatrix(q, -1);
    double sum = 0;
    for (int i = 0; i < 24; i++)
      sum += patchError(C * q[i], i);
    return sum / 24;
  };
  const double phi = (sqrt(5.) - 1) / 2, lo0 = .5, hi0 = 1.5;
  double lo = lo0, hi = hi0;
  double x1 = hi - phi * (hi - lo), x2 = lo + phi * (hi - lo);
  double f1 = cost(x1), f2 = cost(x2);
  for (int it = 0; it < 28; it++) {
    if (f1 < f2) {
      hi = x2;
      x2 = x1;
      f2 = f1;
      x1 = hi - phi * (hi - lo);
      f1 = cost(x1);
    } else {
      lo = x1;
      x1 = x2;
      f1 = f2;
      x2 = lo + phi * (hi - lo);
      f2 = cost(x2);
    }
  }
  float k = float((lo + hi) / 2);
  if (!isfinite(k) || k <= lo0 || k >= hi0)
    throw runtime_error("灰阶增益优化失败，请检查色卡取样位置");
  gain *= k;
  Patches normalized;
  for (int i = 0; i < 24; i++)
    normalized[i] = p[i].mul(gain);

  double before = 0;
  for (int i = 0; i < 18; i++)
    before += patchError(f.rgb * normalized[i], i);
  before /= 18;
  if (!isfinite(before) || before > 30)
    throw runtime_error("参考色差过大，请检查色卡方向与取样位置");

  double after = 0;
  for (int i = 0; i < 18; i++) {
    auto partial = fitMatrix(normalized, i);
    after += patchError(partial * normalized[i], i);
  }
  after /= 18;
  if (!isfinite(after))
    throw runtime_error("留出验证失败，请检查色卡取样位置");

  Matx33f C = fitMatrix(normalized, -1);
  if (!isfinite(determinant(C)) || abs(determinant(C)) < 1e-4f)
    throw runtime_error("拟合色彩矩阵不可逆，请重新取样");
  Matx33f invRgb = f.rgb.inv();
  if (!isfinite(determinant(invRgb)) || abs(determinant(invRgb)) < 1e-6f)
    throw runtime_error("相机色彩矩阵不可逆");
  Matx33f M = C * invRgb;
  for (float v : M.val)
    if (!isfinite(v))
      throw runtime_error("拟合色彩矩阵异常");

  ostringstream o;
  o.precision(9);
  o << R"({"version":5,"before":)" << before << R"(,"after":)" << after
    << R"(,"matrix":[)";
  for (int i = 0; i < 9; i++)
    o << (i ? "," : "") << M.val[i];
  o << R"(],"neutral":[)";
  for (int i = 0; i < 3; i++)
    o << (i ? "," : "") << gain[i] / color::legacyExposure();
  return o.str() + "]}";
}
