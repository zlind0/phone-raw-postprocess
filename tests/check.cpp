#include "../core/studio.h"
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>
using namespace std;
static vector<string> arguments(int argc, char **argv) {
  vector<string> out;
#ifdef _WIN32
  int count = 0;
  LPWSTR *wide = CommandLineToArgvW(GetCommandLineW(), &count);
  if (!wide)
    return out;
  for (int i = 1; i < count; i++) {
    int n = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
      continue;
    string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, s.data(), n, nullptr, nullptr);
    out.push_back(s);
  }
  LocalFree(wide);
  (void)argc;
  (void)argv;
#else
  for (int i = 1; i < argc; i++)
    out.emplace_back(argv[i]);
#endif
  return out;
}
string run(int op, const char *path, vector<float> p = {}) {
  string s;
  if (studio(
          op, path, p.data(), p.size(),
          [](void *ctx, const void *d, size_t n) {
            static_cast<string *>(ctx)->assign((const char *)d, n);
          },
          &s))
    throw runtime_error(s);
  return s;
}
int main(int argc, char **argv) {
  vector<float> base = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                        1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1};
  if (getenv("HDR75")) {
    base.resize(26);
    base[23] = 75;
  }
  if (auto mask = getenv("RAW_OPTIONS")) {
    base.resize(28);
    base.insert(base.end(), {1, 1, 1, std::stof(mask)});
  }
  // Replay the desktop render vector for controlled comparisons.
  if (auto values = getenv("STUDIO_ARGS")) {
    istringstream in(values);
    base.clear();
    float value;
    while (in >> value)
      base.push_back(value);
  }
  int fail = 0;
  auto args = arguments(argc, argv);
  for (size_t i = 0; i < args.size(); i++)
    try {
      const char *path = args[i].c_str();
      cout << path << " " << run(0, path) << endl;
      if (getenv("CHECK_AUTO")) {
        auto params = base;
        if (params.size() < 32)
          throw runtime_error("CHECK_AUTO requires RAW_OPTIONS or full STUDIO_ARGS");
        auto auto1 = run(8, path, params);
        if (auto1 != run(8, path, params))
          throw runtime_error("inconsistent auto result");
        const string key = "\"values\":[";
        auto open = auto1.find(key);
        if (open == string::npos)
          throw runtime_error("auto JSON missing values");
        istringstream in(auto1.substr(open + key.size()));
        float values[3];
        char comma;
        for (int k = 0; k < 3; ++k)
          if (!(in >> values[k] >> comma) || comma != (k == 2 ? ']' : ','))
            throw runtime_error("invalid auto values");
        for (int k = 0; k < 3; k++)
          if (!isfinite(values[k]) ||
              (k == 0 ? fabs(values[k]) > 1.5 : fabs(values[k]) > 100))
            throw runtime_error("auto value out of range");
        cout << auto1 << endl;
        for (int k = 0; k < 3; k++)
          params[k] = values[k];
        auto stem = to_string(i + 1);
        ofstream(stem + ".jpg", ios::binary) << run(2, path, params);
        continue;
      }
      if (getenv("BENCH_TILE")) {
        using clock = chrono::steady_clock;
        using ms = chrono::duration<double, milli>;
        auto bench = [&](const char *label, int op, vector<float> p) {
          auto begin = clock::now();
          auto out = run(op, path, p);
          if (out.empty())
            throw runtime_error(string(label) + " empty response");
          cout << label << " " << ms(clock::now() - begin).count()
               << " ms (" << out.size() << " bytes)" << endl;
          return out;
        };
        auto stem = to_string(i + 1);
        ofstream(stem + "-bench1.jpg", ios::binary) << bench("op1", 1, {});
        ofstream(stem + "-bench2.jpg", ios::binary) << bench("op10", 10, {});
        ofstream(stem + "-bench3.jpg", ios::binary) << bench("op10 base", 10, base);
        continue;
      }
      if (getenv("BENCH_RENDER")) {
        using clock = chrono::steady_clock;
        using ms = chrono::duration<double, milli>;
        auto measure = [&](const char *label, int op, int index, int repeats) {
          auto args = base;
          auto begin = clock::now();
          size_t bytes = 0;
          for (int n = 0; n < repeats; ++n) {
            if (index >= 0) args.at(index) = (n + 1) * (index == 0 ? .05f : 1.f);
            bytes = run(op, path, args).size();
          }
          cout << label << " " << ms(clock::now() - begin).count() / repeats
               << " ms (" << bytes << " bytes)" << endl;
        };
        measure("Embedded", 9, -1, 1);
        auto start = clock::now();
        auto reference = run(2, path, base);
        auto warm = clock::now();
        for (int n = 0; n < 20; ++n)
          if (run(2, path, base) != reference)
            throw runtime_error("inconsistent preview");
        auto end = clock::now();
        cout << "First preview " << ms(warm - start).count()
             << " ms, cached average " << ms(end - warm).count() / 20 << " ms" << endl;
        measure("Highlights", 2, 3, 20);
        measure("Exposure", 2, 0, 20);
        if (run(2, path, base) != reference)
          throw runtime_error("stale tone guide");
        if (getenv("BENCH_ZOOM")) {
          measure("First zoom", 7, -1, 1);
          measure("Zoom highlights", 7, 3, 3);
          measure("Export", 3, -1, 1);
        }
      }
      if (getenv("CHECK_HDR")) {
        base.resize(28);
        base.insert(base.end(), {1, 1, 1, 31, 4, 50});
        auto preview = [&](float strength, float ratio, float contrast) {
          auto p = base;
          p[23] = strength;
          p[32] = ratio;
          p[33] = contrast;
          return run(2, path, p);
        };
        auto off = preview(0, 4, 50);
        auto on = preview(75, 4, 50);
        if (on == off || preview(75, 1, 50) != off ||
            preview(75, 16, 50) == on || preview(75, 4, 0) == on ||
            preview(0, 16, 100) != off)
          throw runtime_error("HDR+ slider check failed");
        auto strong = preview(100, 16, 100);
        if (strong.size() < 4 || static_cast<unsigned char>(strong[0]) != 0xff ||
            static_cast<unsigned char>(strong[1]) != 0xd8)
          throw runtime_error("HDR+ strength 100 JPEG check failed");
        if (preview(75, 4, 50) != on || preview(0, 4, 50) != off)
          throw runtime_error("HDR+ parameter switch regression");
        base[23] = 75;
        auto legacy = base;
        legacy.resize(32);
        if (run(2, path, legacy) != on)
          throw runtime_error("HDR+ legacy defaults differ");
      }
      auto stem = to_string(i + 1);
      ofstream(stem + "-thumb.jpg", ios::binary) << run(1, path);
      ofstream(stem + ".jpg", ios::binary) << run(2, path, base);
      if (string(path).find("色卡") != string::npos) {
        string corners = run(4, path);
        cout << corners << endl;
        vector<float> args(8);
        istringstream in(corners.substr(1));
        char comma;
        for (auto &a : args)
          in >> a >> comma;
        cout << run(5, path, args) << endl;
      } else if (getenv("FULL"))
        ofstream(stem + "-full.jpg", ios::binary) << run(3, path, base);
    } catch (const exception &e) {
      cerr << e.what() << endl;
      fail++;
    }
  return fail;
}
