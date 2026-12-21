param($Sdk="E:\AndroidSDK", $Abis=@("x86_64","arm64-v8a"), $Jobs=16)
$ErrorActionPreference="Stop"
$root=(Resolve-Path "$PSScriptRoot/..").Path.Replace('\','/')
$bin="$Sdk/cmake/3.22.1/bin"
$env:Path="$bin;$root/.deps/nasm-2.16.03;C:\Program Files\Git\usr\bin;$env:Path"
function Install-SourceArchive($dir,$file,$url,$sha) {
  if (Test-Path "$root/.deps/$dir") { return }
  $archive="$root/.deps/$file"
  if (!(Test-Path $archive)) {
    & curl.exe -fSL --retry 2 $url -o $archive
    if ($LASTEXITCODE) { throw "Could not download $file" }
  }
  if ((Get-FileHash $archive -Algorithm SHA256).Hash -ne $sha) { throw "Bad checksum: $file" }
  if ($file.EndsWith(".zip")) { Expand-Archive $archive "$root/.deps" -Force }
  else {
    & tar.exe -xf $archive -C "$root/.deps"
    if ($LASTEXITCODE) { throw "Extraction failed: $file" }
  }
}
New-Item -ItemType Directory -Force "$root/.deps" | Out-Null
Install-SourceArchive 'LibRaw-0.22.3' 'raw.tar.gz' 'https://www.libraw.org/data/LibRaw-0.22.3.tar.gz' '789f3c33466210a1a0907f747a97c715d21bbf4af712f257fcbbd90111b227e4'
Install-SourceArchive 'opencv-4.12.0' 'cv.tar.gz' 'https://codeload.github.com/opencv/opencv/tar.gz/refs/tags/4.12.0' '44c106d5bb47efec04e531fd93008b3fcd1d27138985c5baf4eafac0e1ec9e9d'
Install-SourceArchive 'libjpeg-turbo-3.1.2' 'jpg.tar.gz' 'https://codeload.github.com/libjpeg-turbo/libjpeg-turbo/tar.gz/refs/tags/3.1.2' '560f6338b547544c4f9721b18d8b87685d433ec78b3c644c70d77adad22c55e6'
Install-SourceArchive 'libavif-1.2.1' 'avif.tar.gz' 'https://codeload.github.com/AOMediaCodec/libavif/tar.gz/refs/tags/v1.2.1' '9C859C7C12CCB0F407511BFE303E6A7247F5F6738F54852662C6DF8048DADDF4'
Install-SourceArchive 'libaom-3.12.1' 'aom.tar.gz' 'https://storage.googleapis.com/aom-releases/libaom-3.12.1.tar.gz' '9E9775180DEC7DFD61A79E00BDA3809D43891AEE6B2E331FF7F26986207EA22E'
if ($Abis -contains 'x86_64') {
  Install-SourceArchive 'nasm-2.16.03' 'nasm.zip' 'https://www.nasm.us/pub/nasm/releasebuilds/2.16.03/win64/nasm-2.16.03-win64.zip' '3ee4782247bcb874378d02f7eab4e294a84d3d15f3f6ee2de2f47a46aa7226e6'
}
function Invoke-BuildStep($src,$name,$flags,$target) {
  $build="$root/.deps/android-$abi/$name"
  & "$bin/cmake.exe" -S $src -B $build @common @flags
  if ($LASTEXITCODE) { throw "$name configure failed" }
  & "$bin/cmake.exe" --build $build -j $Jobs --target $target
  if ($LASTEXITCODE) { throw "$name build failed" }
}
foreach($abi in $Abis) {
  $prefix="$root/.deps/android-$abi/install"
  $common=@('-G','Ninja',"-DCMAKE_TOOLCHAIN_FILE=$Sdk/ndk/27.0.12077973/build/cmake/android.toolchain.cmake","-DANDROID_ABI=$abi",'-DANDROID_PLATFORM=android-29',"-DCMAKE_INSTALL_PREFIX=$prefix",'-DCMAKE_BUILD_TYPE=Release','-DBUILD_SHARED_LIBS=OFF','-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON')
  if (!(Test-Path "$prefix/sdk/native/staticlibs/$abi/libopencv_imgproc.a")) {
  Invoke-BuildStep "$root/.deps/opencv-4.12.0" cv @('-DBUILD_LIST=core,imgproc','-DBUILD_TESTS=OFF','-DBUILD_PERF_TESTS=OFF','-DBUILD_ANDROID_PROJECTS=OFF','-DBUILD_ANDROID_EXAMPLES=OFF','-DBUILD_JAVA=OFF','-DWITH_OPENCL=OFF','-DWITH_ITT=OFF','-DWITH_CAROTENE=OFF','-DWITH_KLEIDICV=OFF','-DWITH_CPUFEATURES=OFF','-DWITH_ADE=OFF','-DWITH_IPP=OFF','-DCPU_DISPATCH=','-DBUILD_EXAMPLES=OFF','-DWITH_PROTOBUF=OFF') install
  }
  if (!(Test-Path "$prefix/lib/libturbojpeg.a")) {
  Invoke-BuildStep "$root/.deps/libjpeg-turbo-3.1.2" jpg @('-DENABLE_SHARED=OFF','-DENABLE_STATIC=ON') install
  }
  Invoke-BuildStep "$root/android" native @("-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=$root/.deps/android-jni/$abi") rawstudio
}
