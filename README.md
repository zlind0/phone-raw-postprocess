# 光谱 · RAW Studio

在本机双击项目根目录的 **Raw Studio.app** 即可试用。应用在项目目录内启动时会读取根目录的 DNG，也可以选择其他文件夹。已保存的色卡在图库显示校准结果。普通照片的图库缩略图使用手机内嵌预览，进入编辑后使用自己的 RAW 显影，两者的色彩和亮度会不同。

## 用样本试用

1. 点击「导入色卡」，多选 `色卡/` 下的四张新色卡（`IMG20261219172309.dng` 到 `IMG20261219172338.dng`，分别对应 23、14、65、135 mm）。逐张确认 24 个橙色取样框在色块内部，必要时拖动四角，点击「保存校准并继续」。同一机型、镜头、实际焦距和分辨率保留最近一份校准。同一物理镜头优先匹配原分辨率，其次选择像素总数最接近的校准档。例如 8192 × 6144 的 IMG20261203150939.dng 可用 4096 × 3072 的色卡档。跨分辨率时请对比确认显色。点击「N 个镜头已校准」可查看和删除单份校准档。
2. 点击 IMG20261216102417.dng 或 IMG20261216163513.dng。分别应匹配 23 mm 和 135 mm。切换「镜头校准」单独观察校准效果。「按住对比」暂时关闭所有调色，保留几何调整。
3. 双击滑杆复位单项。编辑器按 DNG 方向自动转正。「自动水平」根据场景直线估计角度，会自动放大去掉黑边。拖动裁剪框或四角后按「完成」。旋转 90° 会重置裁剪框。
4. 「导出 JPEG」使用完整 RAW 分辨率渲染，另外写入同名 .jpg.json 参数快照。已有文件不会覆盖。编辑参数和单张照片的校准开关保存在本地 WebView。校准档首次从旧存储迁移到 macOS 的 `~/Library/Application Support/studio.prp.raw/profiles-v1.json`，开发版与打包版共用。保存与删除成功后才更新界面。暂不支持从导出 JSON 回导。原始 DNG 只读。

## 校验色卡

当前校准格式为 V5。保存的校准档记录取样四角、3×3 矩阵和三通道灰阶增益。打开旧版校准档时，若原始色卡可用且机型、镜头、焦距和分辨率一致，会用已保存的取样框重新拟合为 V5；源文件不可用或重新拟合失败时保留旧档并在界面标记为已停用。导入时可点「预览校准效果」，返回取样后仍可修改四角。打开校准源图默认使用独立的校验设置（色卡矩阵与灰阶增益，局部调色归零），可载入普通编辑记录。普通照片默认只应用矩阵、沿用自身白平衡和曝光，编辑面板可勾选「使用色卡白平衡与曝光」应用三通道增益。所有照片按相同的线性颜色变换逐像素渲染，无区域遮罩。

## 风景调色

- 编辑器「RAW 显影」五项默认开启，按照片保存。旧编辑未记录开关时也默认开启。选择「切回旧版」可恢复原先的基础显影，保留其他调节。图库内嵌缩略图和色卡拟合流程不受影响。
- DNG 基准曝光按正负 EV 应用一次，关闭时不补偿。白平衡增益归一化用最小白平衡增益的倒数替代固定 +1.25 EV。内嵌 ProfileToneCurve 在高光压缩后按亮度插值。高质量去马赛克使用全尺寸 AHD，关闭后预览走半尺寸、全尺寸走双线性。镜头校正支持 OpcodeList3 的单平面 WarpRectilinear。无有效数据时不额外套用曲线或变形。
- 「HDR+」在单张 RAW 的线性亮度上模拟较亮曝光，用高斯权重和拉普拉斯金字塔融合两档曝光。参考 [Brooks 和 Reddy 的实现](https://www.timothybrooks.com/tech/hdr-plus/)，使用 OpenCV 在低分辨率亮度图上计算增益。仅用于 SDR 输出，不进行多帧降噪，无法恢复已截断的高光。
- HDR 强度 0～100（普通照片默认 75，色卡默认 0），动态范围压缩 1～16×（默认 4×），局部对比度 0～100（默认 50）。强度为 0 或压缩为 1× 时关闭融合。旧记录沿用原强度，缺失时按 0 处理，原映射算法已移除，显影效果可能变化。
- 清晰度在中等尺度增强或柔化局部对比。去朦胧由暗通道估计雾量，负值增雾。两项范围均为 −100 到 +100，默认 0。山景可先试清晰度 +30、去朦胧 +40，再看天空和树梢是否自然。
- 饱和度均匀增强或减弱色彩浓度，−100 时变为灰阶。自然饱和度优先增强低饱和色彩，对已经鲜艳的区域影响较小。两项范围均为 −100 到 +100，默认 0。
- 预览、全尺寸导出与 Android JNI 共用 core/tone.cpp。参数协议兼容旧版 23 和 26 个浮点数；28 个基础参数版本中 14..22 为 3×3 颜色矩阵，23..25 为映射、清晰度、去朦胧，26..27 为饱和度和自然饱和度。V5 在这 28 个基础参数后追加 3 个相机空间灰阶增益，共 31 个浮点数；旧版 29 个浮点数的 V5 参数（26 个基础参数加 3 个增益）仍可读取，饱和度和自然饱和度视为 0。旧版 V3（143 个浮点数）和 V4（41 个浮点数）格式已移除。

## 校准实测

色卡使用近似 Classic 24 sRGB 表，取样每个色块中心 20×20 区域并裁剪两端 15%，拒绝过曝或不均匀的取样。先用六个灰阶色块的几何平均估计相机三通道增益，再结合渲染器高光肩部搜索整体曝光尺度，目标函数为全部 24 块的平均 CIEDE2000。随后在 18 个彩色块上用保持每行和为一的 3×3 线性矩阵最小二乘拟合，确保中性灰保持中性。运行时灰阶增益先作用于白平衡后的相机通道，再乘相机色彩矩阵与拟合矩阵，最后经过高光压缩和 sRGB 编码。下表是 18 个彩色块逐块留出验证的平均 ΔE00，越低越好。实际保存时用全部 18 块拟合。

| 镜头 | 校准前 | 留出校准后 |
| --- | ---: | ---: |
| 14 mm | 10.44 | 4.51 |
| 23 mm | 10.66 | 4.14 |
| 65 mm | 10.63 | 4.59 |
| 135 mm | 6.96 | 4.80 |

未核实实物参考值和光源，仍有明显残余色差。此验证不代表跨场景色准。降噪使用 RGB 双边滤波。编辑预览缩至长边 1600，检查细节请使用 100%。100% 与导出均会处理整张图，50 MP 图像需要较大内存。

## Windows x64 构建

安装 Visual Studio 的“使用 C++ 的桌面开发”工作负载、CMake、Rust MSVC 工具链和 Node.js 22.12+。在项目根目录打开 PowerShell，在同一个窗口依次运行以下命令。

```powershell
.\build-deps.ps1
cd desktop
npm ci
npm run tauri -- build --no-bundle
```

首次构建会下载并编译原生依赖，后续复用 `.deps/win`。直接运行 `desktop/src-tauri/target/release/raw-studio.exe`，需要 WebView2 运行时。开发时可在 desktop 目录运行 `npm run tauri dev`。

四张色卡放在项目根目录的 `色卡/` 或 `example_dngs/色卡/` 后，在 desktop/src-tauri 目录运行 `cargo test charts -- --ignored`。

## 开发

macOS Apple Silicon，使用 Node 24、rustup、Xcode 命令行工具、CMake、Homebrew LibRaw 和 libjpeg-turbo。项目通过 rust-toolchain.toml 选择 Rust 1.95。当前 .app 是本机调试包，依赖 Homebrew 动态库。

```sh
brew install cmake libraw jpeg-turbo
./build-opencv.sh
cd desktop
npm ci
npm run tauri dev
```

打包使用 desktop 下的 `npm run tauri build -- --debug --bundles app`。产物在 src-tauri/target/debug/bundle/macos/。单独运行 Vite 没有原生图像接口。

在根目录运行以下测试。需要 `色卡/` 下四张新色卡和四张普通照片（含 12 月 3 日的两张山景），测试图写到 .deps/test/。`chart_colors.py` 的断言阈值已按 V5 残差调整。

```sh
cd desktop/src-tauri
cargo test -- --include-ignored --test-threads=1
```

运行上述测试后，在根目录执行 `python3 tests/chart_colors.py`（需 NumPy 和 Pillow）检查实际 JPEG 取样，执行 `node --test tests/profiles.mjs` 检查镜头匹配。

原生独立测试可从根目录运行。

```sh
cmake -S core -B .deps/test -DCMAKE_PREFIX_PATH="$PWD/.deps/cv" -DCMAKE_BUILD_TYPE=Release -DSTUDIO_TEST=ON
cmake --build .deps/test -j4
(cd .deps/test && FULL=1 ./check_raw ../../色卡/*.dng ../../IMG*.dng)
```

## Android

运行 `./build-android.sh`，可通过 ANDROID_NDK_HOME 指定 NDK，默认 28.2.13676358。已编译 arm64-v8a API 26 共享库 .deps/android-core/librawstudio.so。JNI 入口在 android/bridge.cpp，参数协议见 core/studio.h。两端使用同一份 C++ 源码。Android 当前只提供原生入口，需由宿主传入可读文件路径。尚未验证真机内存、速度和像素一致性。Windows 构建和依赖分发尚未适配。
