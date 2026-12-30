# 光谱 · RAW Studio

在本机双击项目根目录的 **Raw Studio.app** 即可试用。应用在项目目录内启动时会读取根目录的 DNG 和佳能 CR3，也可以选择其他文件夹。已保存的色卡在图库显示校准结果。普通照片的图库缩略图使用相机内嵌预览，进入编辑后使用自己的 RAW 显影，两者的色彩和亮度会不同。

Android 和桌面版共用「RAW 显影 → 镜头光学校正」。普通照片默认开启。DNG 使用内嵌的单平面 WarpRectilinear 指令。佳能 CR3 支持 EOS RP 的 0x3040 镜头数据包（已用 RF 24–240mm 验证），按原片曲线校正畸变、调整取景范围并补偿暗角。同时从 Bayer 原始数据估计横向色差，在去马赛克前对齐红、蓝通道。边缘不足或估计不一致时跳过相应通道。取景范围为估算值，可能与机内 JPEG 略有差异。遇到未知版本或无效曲线时跳过校正。

## 用样本试用

1. 点击「镜头校准管理」中的「导入色卡」，多选 `色卡/` 下的四张新色卡（`IMG20261219172309.dng` 到 `IMG20261219172338.dng`，分别对应 23、14、65、135 mm）。逐张确认 24 个橙色取样框在色块内部，必要时拖动四角，点击「保存校准并继续」。按 RAW 元数据中的机身型号和镜头型号匹配，每个组合共用一份校准，重新保存时替换。变焦和分辨率变化不影响匹配。手机各摄像头由不同的镜头型号区分。缺少镜头型号时，以实际焦距辅助区分。校准档仍记录色卡拍摄焦距和尺寸，供查看和重新拟合。点击「镜头校准管理」可查看和删除单份校准档。
2. 点击 IMG20261216102417.dng 或 IMG20261216163513.dng。分别应匹配 23 mm 和 135 mm。切换「镜头校准」单独观察校准效果。「按住对比」暂时关闭所有调色，保留几何调整。
3. 双击滑杆复位单项。编辑器按 RAW 方向自动转正。「自动水平」根据场景直线估计角度，会自动放大去掉黑边。拖动裁剪框或四角后按「完成」。旋转 90° 会重置裁剪框。
4. 「导出 JPEG」使用完整 RAW 分辨率渲染，另外写入同名 .jpg.json 参数快照。已有文件不会覆盖。编辑参数和单张照片的校准开关保存在本地 WebView。校准档首次从旧存储迁移到 macOS 的 `~/Library/Application Support/studio.prp.raw/profiles-v1.json`，开发版与打包版共用。保存与删除成功后才更新界面。暂不支持从导出 JSON 回导。原始 RAW 文件只读。

## 自动曝光与白平衡

首次打开没有保存过编辑参数的普通照片时，编辑器先分析整张 RAW，再显示调整后的预览。切图后会保留结果。分析期间手动调整会取消本次自动应用。已保存的照片可点击「自动曝光与白平衡」重新计算。点击「恢复原值」只清零曝光、色温和色调，保留镜头校准、色卡增益和其他设置。色卡校验不自动调整。

Windows x64 桌面版通过 ONNX Runtime 在本机运行两个模型。CCMNet 使用线性传感器颜色、边缘直方图和 DNG ColorMatrix1/2 估计光源，按相机原始增益换算为色温、色调偏移。对于偏离较大的预测，结合近中性亮部的颜色一致性约束修正幅度。缺少有效矩阵或使用自定义色卡增益时使用统计白平衡。ZeroEC CoTF 根据低分辨率显影预测目标亮度，再按当前 HDR+ 和相机曲线的实际响应拟合全局 EV。预览和导出沿用原 RAW 管线。切换 HDR+ 或 RAW 设置后，可按需重新计算。

统计测光结合亮度分位数、实际显影响应和高光余量决定曝光调整幅度。统计白平衡排除接近任一通道饱和的样本，比较中性色表面和边缘的估计。在颜色单一、边缘不足或两者分歧较大时，保留更多相机白平衡。

原生接口 op 8 复用预览解码缓存，参数与 op 2 相同，返回 JSON 对象 `{"values":[EV, warmth, tint],"ccmnet":true,"zeroec":true}`。布尔值及编辑器底栏显示实际使用的模型。未启用 ONNX Runtime 的构建（包括当前 macOS、Android）仍使用统计估计。

Windows 开发环境升级时需重新运行 `build-deps.ps1` 安装 ONNX Runtime 1.22.0。分发时请保留 exe 同目录的 `onnxruntime.dll`、两个 ONNX 模型、`models.md` 和许可声明。CCMNet 使用 CC BY-NC 4.0，仅限非商业使用。详见[模型来源、转换及授权](core/models/README.md)。

在 `desktop/src-tauri` 运行 `cargo test auto_samples -- --ignored --nocapture` 可批量检查 `example_dngs` 根目录下的 DNG。按文件名排序，从 0 开始编号，对照图和自动调整图分别保存到 `.deps/auto/<编号>-0.jpg` 和 `.deps/auto/<编号>-1.jpg`。日志中的计时不含首次解码。用 `cargo test auto_neutrals -- --ignored --nocapture` 可单独比较四张色卡自动调整前后的中性灰再现角误差。该测试把色卡当作普通照片，拟合的色卡增益只用于计算参考值。

## 校验色卡

当前校准格式为 V5。保存的校准档记录取样四角、3×3 矩阵和三通道灰阶增益。打开旧版校准档时，若原始色卡可用且机型、镜头、焦距和分辨率一致，会用已保存的取样框重新拟合为 V5；源文件不可用或重新拟合失败时保留旧档并在界面标记为已停用。导入时可点「预览校准效果」，返回取样后仍可修改四角。打开校准源图默认使用独立的校验设置（色卡矩阵与灰阶增益，局部调色归零），可载入普通编辑记录。普通照片默认只应用矩阵、沿用自身白平衡和曝光，编辑面板可勾选「使用色卡白平衡与曝光」应用三通道增益。所有照片按相同的线性颜色变换逐像素渲染，无区域遮罩。

## 风景调色

- 编辑器「RAW 显影」五项默认开启，按照片保存。旧编辑未记录开关时也默认开启。选择「切回旧版」可恢复原先的基础显影，保留其他调节。图库内嵌缩略图和色卡拟合流程不受影响。
- DNG 基准曝光按正负 EV 应用一次，关闭时不补偿。白平衡增益归一化用最小白平衡增益的倒数替代固定 +1.25 EV。内嵌 ProfileToneCurve 在高光压缩后按亮度插值。高质量去马赛克使用全尺寸 AHD，关闭后预览走半尺寸、全尺寸走双线性。镜头校正支持 OpcodeList3 的单平面 WarpRectilinear。无有效数据时不额外套用曲线或变形。
- 「HDR+」对单张 RAW 做局部色调映射，参考 [HDR+](https://www.hdrplusdata.org/hdrplus.pdf) 保留局部反差的思路以及 [darktable 色调均衡器](https://docs.darktable.org/usermanual/development/en/module-reference/processing-modules/tone-equalizer/) 的保边曝光调整。引擎用对数亮度的第 10 和第 90 百分位估计暗部信号和场景跨度，在两种尺度上分离明暗结构与纹理。亮部压缩随场景变化，暗部和强边缘限制细节增强。显影时减弱相机曲线的重复提亮，适度分离冷暖色并优先增强低饱和色彩。没有多帧降噪，无法恢复所有通道均已截断的高光。
- SDR 输出在调色后统一处理超出色域的 RGB，先限制负通道，再平滑压低高光峰值并收敛色度。关闭 HDR+ 后仍保留这一步。
- HDR 强度 0～100（普通照片默认 75，色卡默认 0），动态范围压缩 1～16×（默认 4×），局部对比度 0～100（默认 50）。强度为 0 或压缩为 1× 时关闭 HDR+ 的明暗与色彩调整。旧记录沿用原强度，缺失时按 0 处理，原映射算法已移除，显影效果可能变化。
- 清晰度在中等尺度增强或柔化局部对比。去朦胧由暗通道估计雾量，负值增雾。两项范围均为 −100 到 +100，默认 0。山景可先试清晰度 +30、去朦胧 +40，再看天空和树梢是否自然。
- 饱和度均匀增强或减弱色彩浓度，−100 时变为灰阶。自然饱和度优先增强低饱和色彩，对已经鲜艳的区域影响较小。两项范围均为 −100 到 +100，默认 0。
- 预览、全尺寸导出与 Android JNI 共用 core/tone.cpp。参数协议兼容旧版 23 和 26 个浮点数；28 个基础参数版本中 14..22 为 3×3 颜色矩阵，23..25 为映射、清晰度、去朦胧，26..27 为饱和度和自然饱和度。V5 在这 28 个基础参数后追加 3 个相机空间灰阶增益，共 31 个浮点数；旧版 29 个浮点数的 V5 参数（26 个基础参数加 3 个增益）仍可读取，饱和度和自然饱和度视为 0。旧版 V3（143 个浮点数）和 V4（41 个浮点数）格式已移除。

## 校准实测

开启「使用色卡白平衡与曝光」后，V5 灰阶增益提供曝光基准，暂停叠加相机基准曝光和白平衡增益归一化。手动 EV 仍生效。沿用原有 V5 文件格式和增益单位，无需转换。桌面端色卡源图首次校验时使用与拟合相同的 RAW 选项。

Bayer 解码时分别检查各通道的高亮直方图，无可靠截断峰时使用解码器的标称白点。高光恢复和色卡校验共用这些阈值。取样时跳过已截断的像素，任一色块中心受影响的取样点超过 15% 时拒绝校准。

色卡使用近似 Classic 24 sRGB 表，取样每个色块中心 20×20 区域并裁剪两端 15%，拒绝过曝或不均匀的取样。先用六个灰阶色块的几何平均估计相机三通道增益，再结合渲染器高光肩部搜索整体曝光尺度，目标函数为全部 24 块的平均 CIEDE2000。随后在 18 个彩色块上用保持每行和为一的 3×3 线性矩阵最小二乘拟合，确保中性灰保持中性。运行时灰阶增益先作用于白平衡后的相机通道，再乘相机色彩矩阵与拟合矩阵，最后经过高光压缩和 sRGB 编码。下表是 18 个彩色块逐块留出验证的平均 ΔE00，越低越好。实际保存时用全部 18 块拟合。

| 镜头 | 校准前 | 留出校准后 |
| --- | ---: | ---: |
| 14 mm | 10.44 | 4.51 |
| 23 mm | 10.66 | 4.14 |
| 65 mm | 10.63 | 4.59 |
| 135 mm | 6.96 | 4.80 |

未核实实物参考值和光源，仍有明显残余色差。此验证不代表跨场景色准。降噪使用 RGB 双边滤波。编辑预览缩至长边 1600，检查细节请使用 100%。100% 与导出均会处理整张图，50 MP 图像需要较大内存。

## Windows x64 构建

升级旧版本后请重新运行 `build-deps.ps1`。脚本会用 OpenMP 重编 LibRaw，启用 libjpeg-turbo SIMD。找不到 NASM 时会下载并校验 NASM 2.16.03，放入项目的 `.deps` 目录。运行时需要 Microsoft Visual C++ x64 运行库（含 vcomp140.dll）。

编辑器先显示相机内嵌 JPEG（如有），后台完成 RAW 显影后替换。支持 WebGL 2 的设备拖动调色滑块时会临时显示近似效果，停止后以原生渲染为准。GPU 不可用时自动走原生预览。放大后最多缓存一张全尺寸线性图，超过 768 MiB 的图跳过缓存。更改 AHD 或镜头校正设置后需要重新解码。

使用 CMake 的 `STUDIO_TEST=ON` 构建 `check_raw` 后，在独立输出目录设置环境变量 `BENCH_RENDER=1`、`HDR75=1`、`RAW_OPTIONS=31` 并传入 DNG 路径，可测量内嵌预览、首次显影、重复渲染和滑块变化。加上 `BENCH_ZOOM=1` 可测量首次放大、缓存放大及缓存命中时的导出。计时不含前端显示和自动分析。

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
ctest --test-dir .deps/test --output-on-failure
(cd .deps/test && FULL=1 ./check_raw ../../色卡/*.dng ../../IMG*.dng)
```

## Android

用 Android Studio 打开 `android/`。应用支持 Android 11 及以上，使用原生 Java View、MediaStore、系统文件选择器和 JNI。Android 与 desktop 复用 `core/` 的 LibRaw 解码、调色、校平、色卡和几何处理。自动调整使用统计估计。GPU 负责界面合成和部分滑块的即时近似预览，精确渲染和编码走 CPU。LibRaw 启用 OpenMP，OpenCV 使用 pthreads，AVIF 使用 libavif 和多线程 libaom。批量任务按张串行执行，避免同时持有多个全尺寸帧。

### 本地构建

本机使用 JDK 21、Android SDK 35、Build Tools 34.0.0、NDK 27.0.12077973、CMake 3.22.1 和 Git for Windows。将 SDK 路径写入未入库的 `android/local.properties`，例如 `sdk.dir=E\:/AndroidSDK`。Windows 下运行

```powershell
Set-Location android
$env:JAVA_HOME="$HOME\.jdks\jbr-21.0.13.1"
.\gradlew.bat assembleDebug lintDebug
# 只打包 arm64 手机库
.\gradlew.bat assembleDebug -Pabi=arm64-v8a
```

Gradle 在构建前调用 `android/build-native.ps1` 或 Unix 上的 `build-android.sh`，首次构建下载并按 SHA-256 校验缺少的源码，原生依赖缓存在 `.deps/`。Unix 还需要 NASM、Perl、curl、shasum。默认 APK 包含 arm64-v8a 和 x86_64，输出为 `android/build/outputs/apk/debug/RawStudio-debug.apk`。

在 `android/` 下运行 `./gradlew installRelease`（Windows 用 `.\gradlew.bat installRelease`）会安装 **RAW Studio (Local)**。此命令调用 `installLocalRelease`，沿用 Release 构建设置并使用本机调试证书签名。独立包名 `studio.prp.raw.localrelease` 允许与其他签名的原版共存，两者的授权、校准档和编辑记录各自独立。仅供本机测试，发布时仍使用 `assembleRelease` 并另行签名。

### 使用与验证

合并 Android 应用工程前，在一台 arm64-v8a、API 37 真机上通过原生接口测试了 IMG20261203151009.dng（同一份 23 mm 校准矩阵，曝光 +0.30 EV，色温 +6，RAW 选项 31，HDR+ 75、4×、50）。预览 JPEG 与 macOS 逐字节一致，8192 × 6144 导出解码后有 1,359 个像素不同，8 位通道最大差值为 3。未验证上层应用的 JNI 调用、峰值内存和速度。该结果仅适用于当时的原生测试库。

- 授权后默认显示系统图库内的 RAW，可添加系统文件夹。系统图库按拍摄日期筛选，缺少拍摄日期和文件夹来源时使用修改时间。长按多选。返回时自动保存每张图的编辑参数，缩略图缓存默认 512 MiB，按最近使用顺序淘汰。
- 设置中的「自动曝光与白平衡」默认开启。未编辑照片首次进入编辑器或直接导出时自动测算，单张与批量导出共用结果。已有编辑保持不变。关闭默认开关后，仍可在光线页手动触发。
- 在编辑器中显示全图时，单指左滑查看下一张，右滑查看上一张。返回图库时会保留浏览位置，删除后从相邻照片继续。双击照片可围绕点击位置放大到 3 倍，再次双击恢复全图。也可双指缩放至最高 8 倍，单指拖动查看细节。放大后会在后台加载最长边 3200 像素的预览。查看位置和倍率不影响裁剪及导出。
- 编辑器底部的图标依次为光线、色彩、HDR、细节、构图、RAW 和校准。再次点选当前图标可收起控制面板，点任意图标可展开对应面板。切换照片或重启应用后保留面板的展开或收起状态。组内滑杆直接显示，点右侧数值复位。长按图标可查看名称。
- 从设置或编辑器的「校准」进入「校准管理」，导入 24 色 RAW 色卡。按机身和镜头型号匹配，缺少镜头型号时以实际焦距辅助区分，校准后平均色差下降时默认自动应用。可为每个镜头开关自动应用、替换或移除校准。编辑器中可单独启用、关闭或恢复跟随，并独立选择色卡白平衡与曝光。预览、缩略图和批量导出使用同一套匹配规则。
- 输出到 `Pictures/RAW Studio/`，默认 JPG、95% 质量、100% 尺寸、最长边不限。分辨率百分比作用于裁剪后的宽高，再受最长边限制。编辑页导出后保留当前照片和选项卡，手动返回相册时更新筛选结果。相册监听系统图库变更，按本应用记录的成片 URI 核对发布状态与文件可读性。回收站内的成片不计入已导出，恢复后会重新计入。JPG 和 AVIF 只要任一成片仍有效，就显示已导出。批量导出时请保持应用在前台。
- DNG 读取 TIFF/EP 主目录、EXIF 子目录和 GPS，重写方向和尺寸，排除 RAW 传感器数据与缩略图。授权读取原始位置后成片也会携带原有 GPS。其他 RAW 使用 AndroidX ExifInterface，支持范围取决于文件格式。JPEG 的 APP1 有长度限制，过大的 DNG 元数据会报告错误。
- 安装 Pillow 和 tifffile 后，可用 `python tests/android_exif.py 原片.dng 成片.jpg 成片.avif` 检查本应用生成的文件。检查项包括方向、像素尺寸、相机和镜头、曝光参数及 GPS。
