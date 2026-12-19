# Build the native dependencies for the Windows desktop app into .deps\win.
# Requires: CMake (in PATH), Visual Studio with the C++ desktop workload (cl/nmake/lib),
# and curl.exe (or PowerShell's Invoke-WebRequest).
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$deps = Join-Path $root '.deps'
$prefix = Join-Path $deps 'win'
$lib = Join-Path $prefix 'lib'
$include = Join-Path $prefix 'include'
New-Item -ItemType Directory -Force $deps, $prefix, $lib, $include | Out-Null

function Find-CMake {
    $cmd = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $package = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages\Kitware.CMake_*\cmake-*-windows-x86_64\bin\cmake.exe'
    $installed = Get-Item -Path $package -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($installed) {
        # Cargo's cmake crate also needs the executable in this shell.
        $env:Path = "$($installed.DirectoryName);$env:Path"
        return $installed.FullName
    }
    throw 'cmake not found in PATH. Install CMake (e.g. winget install -e --id Kitware.CMake) and reopen the terminal.'
}
$cmake = Find-CMake

function Get-Sha256([string]$Path) {
    (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant()
}

function Get-Archive([string]$Name, [string[]]$Urls, [string]$Sha) {
    $file = Join-Path $deps $Name
    if ((Test-Path $file) -and ((Get-Sha256 $file) -eq $Sha)) { return }
    $ok = $false
    foreach ($url in $Urls) {
        Write-Host "Downloading $url"
        Remove-Item -LiteralPath $file -Force -ErrorAction SilentlyContinue
        $curl = Get-Command curl.exe -ErrorAction SilentlyContinue
        try {
            if ($curl) {
                & $curl.Source -fsSL --retry 2 $url -o $file
            } else {
                Invoke-WebRequest -Uri $url -OutFile $file
            }
        } catch {
            continue
        }
        if ((Test-Path $file) -and ((Get-Sha256 $file) -eq $Sha)) { $ok = $true; break }
    }
    if (-not $ok) { throw "Failed to download $Name with matching SHA256" }
}

function Expand-Tar([string]$Archive, [string]$DirName) {
    if (Test-Path (Join-Path $deps $DirName)) { return }
    $tar = Get-Command tar.exe -ErrorAction SilentlyContinue
    Push-Location $deps
    try {
        if ($tar) {
            & $tar.Source -xzf $Archive
        } else {
            & $cmake -E tar xzf $Archive
        }
        if ($LASTEXITCODE -ne 0) { throw "Failed to extract $Archive" }
    } finally {
        Pop-Location
    }
}

Get-Archive 'ort.zip' @('https://github.com/microsoft/onnxruntime/releases/download/v1.22.0/onnxruntime-win-x64-1.22.0.zip') '174c616efc0271194488642a72f1a514e01487da4dfe84c49296d66e40ebe0da'
if (!(Test-Path (Join-Path $deps 'onnxruntime-win-x64-1.22.0/lib/onnxruntime.dll'))) {
    Expand-Archive -LiteralPath (Join-Path $deps 'ort.zip') -DestinationPath $deps -Force
}

function Invoke-CMakeBuild([string]$Source, [string]$Build, [string[]]$Defines, [int]$Jobs = 6) {
    & $cmake -S $Source -B $Build -A x64 @Defines
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed for $Source" }
    & $cmake --build $Build --config Release --parallel $Jobs --target install
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed for $Source" }
}

function Find-VsDevCmd {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($install) {
            $candidate = Join-Path $install 'Common7\Tools\VsDevCmd.bat'
            if (Test-Path $candidate) { return $candidate }
            $candidate = Join-Path $install 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $candidate) { return $candidate }
        }
    }
    throw 'Visual Studio C++ build tools not found. Install the Desktop development with C++ workload.'
}

$cvArchive = 'cv.tar.gz'
$cvSha = '44c106d5bb47efec04e531fd93008b3fcd1d27138985c5baf4eafac0e1ec9e9d'
$rawArchive = 'raw.tar.gz'
$rawSha = '789f3c33466210a1a0907f747a97c715d21bbf4af712f257fcbbd90111b227e4'
$jpgArchive = 'jpg.tar.gz'
$jpgSha = '560f6338b547544c4f9721b18d8b87685d433ec78b3c644c70d77adad22c55e6'
$zlibArchive = 'zlib.tar.gz'
$zlibSha = '17e88863f3600672ab49182f217281b6fc4d3c762bde361935e436a95214d05c'

if (-not ((Test-Path (Join-Path $lib 'z.lib')) -and (Test-Path (Join-Path $include 'zlib.h')))) {
    Write-Host '=== zlib 1.3.1 ==='
    Get-Archive $zlibArchive @(
        'https://codeload.github.com/madler/zlib/tar.gz/refs/tags/v1.3.1'
    ) $zlibSha
    Expand-Tar (Join-Path $deps $zlibArchive) 'zlib-1.3.1'
    Invoke-CMakeBuild (Join-Path $deps 'zlib-1.3.1') (Join-Path $deps 'build-zlib') @(
        "-DCMAKE_INSTALL_PREFIX=$prefix",
        '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',
        '-DZLIB_BUILD_EXAMPLES=OFF'
    )
    Copy-Item (Join-Path $lib 'zlibstatic.lib') (Join-Path $lib 'z.lib') -Force
}

if (-not ((Test-Path (Join-Path $lib 'raw-openmp.stamp')) -and (Test-Path (Join-Path $lib 'raw.lib')) -and (Test-Path (Join-Path $include 'libraw\libraw.h')))) {
    Write-Host '=== LibRaw 0.22.3 ==='
    Get-Archive $rawArchive @(
        'https://www.libraw.org/data/LibRaw-0.22.3.tar.gz'
    ) $rawSha
    Expand-Tar (Join-Path $deps $rawArchive) 'LibRaw-0.22.3'
    $vsDev = Find-VsDevCmd
    $rawDir = Join-Path $deps 'LibRaw-0.22.3'
    New-Item -ItemType Directory -Force (Join-Path $rawDir 'object') | Out-Null
    $bat = Join-Path $deps 'build-raw.bat'
    @"
@echo off
call "$vsDev" -arch=amd64 -host_arch=amd64 >nul
cd /d "$rawDir"
nmake /A /nologo /f Makefile.msvc COPT_OPT="/openmp /DUSE_ZLIB /I..\win\include" lib\libraw_static.lib
"@ | Set-Content -LiteralPath $bat -Encoding ASCII
    & cmd.exe /c $bat
    if ($LASTEXITCODE -ne 0) { throw 'LibRaw build failed' }
    New-Item -ItemType Directory -Force (Join-Path $include 'libraw') | Out-Null
    Copy-Item (Join-Path $rawDir 'libraw\*.h') (Join-Path $include 'libraw') -Force
    Copy-Item (Join-Path $rawDir 'lib\libraw_static.lib') (Join-Path $lib 'raw.lib') -Force
    Set-Content (Join-Path $lib 'raw-openmp.stamp') '0.22.3'
}

if (-not ((Test-Path (Join-Path $lib 'jpeg-simd.stamp')) -and (Test-Path (Join-Path $lib 'turbojpeg.lib')) -and (Test-Path (Join-Path $include 'turbojpeg.h')))) {
    Write-Host '=== libjpeg-turbo 3.1.2 ==='
    Get-Archive $jpgArchive @(
        'https://codeload.github.com/libjpeg-turbo/libjpeg-turbo/tar.gz/refs/tags/3.1.2'
    ) $jpgSha
    Expand-Tar (Join-Path $deps $jpgArchive) 'libjpeg-turbo-3.1.2'
    if (-not (Get-Command nasm.exe -ErrorAction SilentlyContinue)) {
        Get-Archive 'nasm.zip' @('https://www.nasm.us/pub/nasm/releasebuilds/2.16.03/win64/nasm-2.16.03-win64.zip') '3ee4782247bcb874378d02f7eab4e294a84d3d15f3f6ee2de2f47a46aa7226e6'
        Expand-Archive (Join-Path $deps 'nasm.zip') -DestinationPath $deps -Force
        $env:Path = "$deps\nasm-2.16.03;$env:Path"
    }
    Invoke-CMakeBuild (Join-Path $deps 'libjpeg-turbo-3.1.2') (Join-Path $deps 'build-jpg-simd') @(
        "-DCMAKE_INSTALL_PREFIX=$prefix",
        '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',
        '-DENABLE_SHARED=OFF',
        '-DENABLE_STATIC=ON',
        '-DWITH_SIMD=ON',
        '-DREQUIRE_SIMD=ON',
        '-DWITH_TURBOJPEG=ON',
        '-DWITH_TESTS=OFF',
        '-DWITH_TOOLS=OFF',
        '-DWITH_JAVA=OFF',
        '-DWITH_CRT_DLL=ON'
    )
    Copy-Item (Join-Path $lib 'turbojpeg-static.lib') (Join-Path $lib 'turbojpeg.lib') -Force
    Set-Content (Join-Path $lib 'jpeg-simd.stamp') '3.1.2'
}

if (-not ((Test-Path (Join-Path $lib 'opencv_core.lib')) -and (Test-Path (Join-Path $lib 'opencv_imgproc.lib')) -and (Test-Path (Join-Path $include 'opencv2\core.hpp')))) {
    Write-Host '=== OpenCV 4.12.0 (core, imgproc) ==='
    Get-Archive $cvArchive @(
        'https://gitee.com/mirrors/opencv/repository/archive/4.12.0.tar.gz',
        'https://codeload.github.com/opencv/opencv/tar.gz/refs/tags/4.12.0'
    ) $cvSha
    Expand-Tar (Join-Path $deps $cvArchive) 'opencv-4.12.0'
    Invoke-CMakeBuild (Join-Path $deps 'opencv-4.12.0') (Join-Path $deps 'build-cv') @(
        "-DCMAKE_INSTALL_PREFIX=$prefix",
        '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',
        '-DBUILD_SHARED_LIBS=OFF',
        '-DBUILD_LIST=core,imgproc',
        '-DBUILD_TESTS=OFF',
        '-DBUILD_PERF_TESTS=OFF',
        '-DBUILD_EXAMPLES=OFF',
        '-DBUILD_opencv_apps=OFF',
        '-DBUILD_WITH_STATIC_CRT=OFF',
        '-DWITH_OPENCL=OFF',
        '-DWITH_IPP=OFF',
        '-DWITH_ITT=OFF',
        '-DWITH_LAPACK=OFF',
        '-DWITH_EIGEN=OFF',
        '-DWITH_CAROTENE=OFF',
        '-DWITH_AVFOUNDATION=OFF',
        '-DWITH_FFMPEG=OFF',
        '-DWITH_ADE=OFF',
        '-DWITH_KLEIDICV=OFF',
        '-DWITH_OPENEXR=OFF',
        '-DWITH_TIFF=OFF',
        '-DWITH_PNG=OFF',
        '-DWITH_JPEG=OFF',
        '-DWITH_JASPER=OFF',
        '-DWITH_WEBP=OFF',
        '-DOPENCV_GENERATE_PKGCONFIG=OFF'
    )
    $static = Join-Path $prefix 'staticlib'
    Copy-Item (Join-Path $static 'opencv_core4120.lib') (Join-Path $lib 'opencv_core.lib') -Force
    Copy-Item (Join-Path $static 'opencv_imgproc4120.lib') (Join-Path $lib 'opencv_imgproc.lib') -Force
}

Write-Host "Windows dependencies are ready in $prefix"
