#!/bin/bash
set -eu
cd "$(dirname "$0")"
[ -d .deps/opencv-4.12.0 ] || ./build-opencv.sh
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
ndk=${ANDROID_NDK_HOME:-$HOME/Library/Android/sdk/ndk/28.2.13676358}
prefix="$PWD/arm64"
flags=(-DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF)
cmake -S opencv-4.12.0 -B android-cv "${flags[@]}" -DBUILD_LIST=core,imgproc -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_ANDROID_PROJECTS=OFF -DBUILD_ANDROID_EXAMPLES=OFF -DBUILD_JAVA=OFF -DWITH_OPENCL=OFF -DWITH_ITT=OFF -DWITH_CAROTENE=OFF -DWITH_KLEIDICV=OFF -DWITH_CPUFEATURES=OFF -DWITH_ADE=OFF
cmake --build android-cv -j6 --target install
cmake -S libjpeg-turbo-3.1.2 -B android-jpg "${flags[@]}" -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build android-jpg -j5 --target install
cmake -S ../android -B android-core "${flags[@]}"
cmake --build android-core -j6 --target rawstudio
