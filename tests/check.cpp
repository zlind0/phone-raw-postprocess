#include "../core/studio.h"
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif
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
