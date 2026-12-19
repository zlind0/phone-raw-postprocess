#include "../core/studio.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>
using namespace std;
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
  int fail = 0;
  for (int i = 1; i < argc; i++)
    try {
      auto path = argv[i];
      cout << path << " " << run(0, path) << endl;
      auto stem = to_string(i);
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
