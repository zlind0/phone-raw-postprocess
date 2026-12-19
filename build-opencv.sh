#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p .deps
cd .deps
if [ ! -d opencv-4.12.0 ]; then
 curl -fL --retry 2 https://codeload.github.com/opencv/opencv/tar.gz/refs/tags/4.12.0 -o cv.tar.gz
 echo "44c106d5bb47efec04e531fd93008b3fcd1d27138985c5baf4eafac0e1ec9e9d  cv.tar.gz" | shasum -a 256 -c -
 tar xzf cv.tar.gz
fi
cmake -S opencv-4.12.0 -B cv-build -DCMAKE_INSTALL_PREFIX="$PWD/cv" -DCMAKE_BUILD_TYPE=Release -DBUILD_LIST=core,imgproc -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_opencv_apps=OFF -DWITH_OPENCL=OFF -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_LAPACK=OFF -DWITH_EIGEN=OFF -DWITH_CAROTENE=OFF -DWITH_AVFOUNDATION=OFF -DWITH_FFMPEG=OFF -DWITH_ADE=OFF -DWITH_KLEIDICV=OFF
cmake --build cv-build -j 6 --target install
