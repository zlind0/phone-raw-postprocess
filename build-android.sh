#!/bin/bash
set -eu
cd "$(dirname "$0")"
mkdir -p .deps
cd .deps
if [ ! -d LibRaw-0.22.3 ]; then
 curl -fsSL --retry 2 https://www.libraw.org/data/LibRaw-0.22.3.tar.gz -o raw.tar.gz
 echo "789f3c33466210a1a0907f747a97c715d21bbf4af712f257fcbbd90111b227e4  raw.tar.gz" | shasum -a 256 -c -
 tar xzf raw.tar.gz
fi
if [ ! -d libjpeg-turbo-3.1.2 ]; then
 curl -fsSL --retry 2 https://codeload.github.com/libjpeg-turbo/libjpeg-turbo/tar.gz/refs/tags/3.1.2 -o jpg.tar.gz
 echo "560f6338b547544c4f9721b18d8b87685d433ec78b3c644c70d77adad22c55e6  jpg.tar.gz" | shasum -a 256 -c -
 tar xzf jpg.tar.gz
fi
if [ ! -d opencv-4.12.0 ]; then
 curl -fsSL --retry 2 https://codeload.github.com/opencv/opencv/tar.gz/refs/tags/4.12.0 -o cv.tar.gz
 echo "44c106d5bb47efec04e531fd93008b3fcd1d27138985c5baf4eafac0e1ec9e9d  cv.tar.gz" | shasum -a 256 -c -
 tar xzf cv.tar.gz
fi
if [ ! -d libavif-1.2.1 ]; then
 curl -fsSL --retry 2 https://codeload.github.com/AOMediaCodec/libavif/tar.gz/refs/tags/v1.2.1 -o avif.tar.gz
 echo "9c859c7c12ccb0f407511bfe303e6a7247f5f6738f54852662c6df8048daddf4  avif.tar.gz" | shasum -a 256 -c -
 tar xzf avif.tar.gz
fi
if [ ! -d libaom-3.12.1 ]; then
 curl -fsSL --retry 2 https://storage.googleapis.com/aom-releases/libaom-3.12.1.tar.gz -o aom.tar.gz
 echo "9e9775180dec7dfd61a79e00bda3809d43891aee6b2e331ff7f26986207ea22e  aom.tar.gz" | shasum -a 256 -c -
 tar xzf aom.tar.gz
fi
sdk=${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}
ndk=${ANDROID_NDK_HOME:-$sdk/ndk/27.0.12077973}
export PATH="$sdk/cmake/3.22.1/bin:$PATH"
for abi in ${ANDROID_ABIS:-arm64-v8a x86_64}; do
 build="$PWD/android-$abi"
 prefix="$build/install"
 flags=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-29 -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF)
 if [ ! -f "$prefix/sdk/native/staticlibs/$abi/libopencv_imgproc.a" ]; then
   cmake -S opencv-4.12.0 -B "$build/cv" "${flags[@]}" -DBUILD_LIST=core,imgproc -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_ANDROID_PROJECTS=OFF -DBUILD_ANDROID_EXAMPLES=OFF -DBUILD_JAVA=OFF -DWITH_OPENCL=OFF -DWITH_ITT=OFF -DWITH_CAROTENE=OFF -DWITH_KLEIDICV=OFF -DWITH_CPUFEATURES=OFF -DWITH_ADE=OFF -DWITH_IPP=OFF -DCPU_DISPATCH=
   cmake --build "$build/cv" -j6 --target install
 fi
 if [ ! -f "$prefix/lib/libturbojpeg.a" ]; then
   cmake -S libjpeg-turbo-3.1.2 -B "$build/jpg" "${flags[@]}" -DENABLE_SHARED=OFF -DENABLE_STATIC=ON
   cmake --build "$build/jpg" -j6 --target install
 fi
 cmake -S ../android -B "$build/native" "${flags[@]}" -DCMAKE_LIBRARY_OUTPUT_DIRECTORY="$PWD/android-jni/$abi"
 cmake --build "$build/native" -j6 --target rawstudio
done
