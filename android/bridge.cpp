#include "../core/studio.h"
#include <jni.h>
#include <string>
#include <vector>

// Kotlin: package studio.prp.raw; object Engine { external fun run(op:Int,
// path:ByteArray, args:FloatArray):ByteArray }
extern "C" JNIEXPORT jbyteArray JNICALL Java_studio_prp_raw_Engine_run(
    JNIEnv *env, jobject, jint op, jbyteArray path, jfloatArray args) {
  std::string file(env->GetArrayLength(path), 0);
  env->GetByteArrayRegion(path, 0, file.size(),
                          reinterpret_cast<jbyte *>(file.data()));
  std::vector<float> p(env->GetArrayLength(args));
  if (!p.empty())
    env->GetFloatArrayRegion(args, 0, p.size(), p.data());
  std::string response;
  int rc = studio(
      op, file.c_str(), p.data(), p.size(),
      [](void *ctx, const void *data, size_t n) {
        static_cast<std::string *>(ctx)->assign(static_cast<const char *>(data),
                                                n);
      },
      &response);
  if (rc) {
    env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"),
                  response.c_str());
    return nullptr;
  }
  auto out = env->NewByteArray(response.size());
  if (out)
    env->SetByteArrayRegion(out, 0, response.size(),
                            reinterpret_cast<const jbyte *>(response.data()));
  return out;
}
