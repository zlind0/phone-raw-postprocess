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

#include <avif/avif.h>
#include <turbojpeg.h>
#include <opencv2/core.hpp>
#include <algorithm>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <omp.h>

namespace {
struct Export {
  JNIEnv *env;
  jobject metadata;
  std::ofstream file;
  bool avif;
  int quality;
  std::string error;
};

void encode(void *context, const unsigned char *pixels, int w, int h, size_t stride) {
  auto &job = *static_cast<Export *>(context);
  auto env = job.env;
  auto method = env->GetMethodID(env->GetObjectClass(job.metadata), "exif", "(II)[B");
  auto bytes = static_cast<jbyteArray>(env->CallObjectMethod(job.metadata, method, w, h));
  if (env->ExceptionCheck()) return;
  std::vector<uint8_t> exif(env->GetArrayLength(bytes));
  env->GetByteArrayRegion(bytes, 0, exif.size(), reinterpret_cast<jbyte *>(exif.data()));
  if (job.avif) {
    std::unique_ptr<avifImage, decltype(&avifImageDestroy)> image(
        avifImageCreate(w, h, 8, AVIF_PIXEL_FORMAT_YUV420), avifImageDestroy);
    std::unique_ptr<avifEncoder, decltype(&avifEncoderDestroy)> encoder(
        avifEncoderCreate(), avifEncoderDestroy);
    if (!image || !encoder) throw std::bad_alloc();
    image->colorPrimaries = AVIF_COLOR_PRIMARIES_BT709;
    image->transferCharacteristics = AVIF_TRANSFER_CHARACTERISTICS_SRGB;
    image->matrixCoefficients = AVIF_MATRIX_COEFFICIENTS_BT601;
    auto check = [](avifResult r) {
      if (r != AVIF_RESULT_OK) throw std::runtime_error(avifResultToString(r));
    };
    check(avifImageSetMetadataExif(image.get(), exif.data(), exif.size()));
    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb, image.get());
    rgb.format = AVIF_RGB_FORMAT_RGB;
    rgb.pixels = const_cast<uint8_t *>(pixels);
    rgb.rowBytes = stride;
    rgb.maxThreads = encoder->maxThreads = cv::getNumThreads();
    check(avifImageRGBToYUV(image.get(), &rgb));
    encoder->quality = job.quality;
    encoder->speed = 7;
    encoder->autoTiling = AVIF_TRUE;
    avifRWData data = AVIF_DATA_EMPTY;
    auto result = avifEncoderWrite(encoder.get(), image.get(), &data);
    if (result == AVIF_RESULT_OK)
      job.file.write(reinterpret_cast<char *>(data.data), data.size);
    avifRWDataFree(&data);
    check(result);
  } else {
    std::unique_ptr<void, decltype(&tjDestroy)> codec(tjInitCompress(), tjDestroy);
    unsigned char *data = nullptr;
    unsigned long length = 0;
    if (!codec) throw std::bad_alloc();
    int rc = tjCompress2(codec.get(), pixels, w, stride, h, TJPF_RGB,
                         &data, &length, TJSAMP_444, job.quality, 0);
    std::unique_ptr<unsigned char, decltype(&tjFree)> holder(data, tjFree);
    if (rc) throw std::runtime_error(tjGetErrorStr2(codec.get()));
    int size = exif.size() + 8;
    if (size > 65535) throw std::runtime_error("EXIF 超出 JPEG 上限");
    job.file.write("\xff\xd8\xff\xe1", 4).put(size >> 8).put(size & 255);
    job.file.write("Exif\0\0", 6).write(reinterpret_cast<char *>(exif.data()), exif.size());
    job.file.write(reinterpret_cast<char *>(data + 2), length - 2);
  }
  job.file.close();
  if (!job.file) throw std::runtime_error("写入失败，请检查剩余空间");
}
}

extern "C" JNIEXPORT void JNICALL Java_studio_prp_raw_Engine_exportFile(
    JNIEnv *env, jclass, jstring path, jfloatArray args, jstring output,
    jint quality, jint percent, jint longest, jboolean avif, jobject metadata) {
  const char *input = env->GetStringUTFChars(path, nullptr);
  const char *dest = env->GetStringUTFChars(output, nullptr);
  Export job{env, metadata, std::ofstream(dest, std::ios::binary), bool(avif), quality, {}};
  std::vector<float> values(env->GetArrayLength(args));
  env->GetFloatArrayRegion(args, 0, values.size(), values.data());
  int rc = studio_export(input, values.data(), values.size(), percent, longest, encode,
      [](void *ctx, const void *p, size_t size) {
        static_cast<Export *>(ctx)->error.assign(static_cast<const char *>(p), size);
      }, &job);
  env->ReleaseStringUTFChars(path, input);
  env->ReleaseStringUTFChars(output, dest);
  if (rc && !env->ExceptionCheck())
    env->ThrowNew(env->FindClass("java/io/IOException"), job.error.c_str());
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *, void *) {
  int threads = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
  cv::setNumThreads(threads);
  omp_set_num_threads(threads);
  return JNI_VERSION_1_6;
}
