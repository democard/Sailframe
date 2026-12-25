# Windows MiniRTC SDK

在 `windows` 目录运行：

~~~powershell
python .\sdk\build.py
~~~

脚本从 `third_party/minirtc-sdk/deps/submodules/minirtc` 编译 **x64 Release /MT**，沿用上游的 xmake 依赖图。在 `sdk/build` 中生成 WSS 校验、媒体与传输适配副本和构建产物，不改上游。修改 `prepare_media.py`、`export.lua`、`host/prepare_tls.py` 或依赖后，先重建 SDK，再构建宿主。仅重建宿主不会更新静态库中的视频发包计数。可用 Windows 的手动测试目标 `local_pair` 检查合成视频的出站码率和累计包数。

`video_probe.h` 由适配脚本复制到 SDK 构建目录。更新它也要先重建 SDK。宿主只在 FramePump 已定时的桌面提交中启用 `PacedVideoScopeV2`，未使用该标记的调用仍由 SDK 控制节拍。此机制不修改 MiniRTC 公共结构或回调签名。

在线换档时，`prepare_media.py` 适配的控制器区分两种情况：原地改帧率时用已确认的码率同步码控帧率，保留历史采样；实际替换编码器时清除旧实例的码率确认，让下一次正码率分配重新提交。这样即使目标数值相同，也不会把旧实例的成功记录当成新实例的设置结果。

NVENC 仅在 `Reconfigure` 成功后保存新目标码率。驱动拒绝或抛出异常时，后续调整分辨率或切换编码后端仍使用上一次有效配置。

## 桌面画质

NVENC 的 H.265 桌面流在「均衡」和「清晰优先」偏好下，允许 P 帧最低 QP 达到 18，与 I 帧相同；「流畅优先」仍为 20。这里调整的是码控可选范围，不强制逐帧使用最低 QP。码率上限、VBV、最高 QP 和帧率策略不变。

NVENC 的 H.264、H.265 桌面流在 VUI 中分别标注 SDR 桌面的 BT.709 原色、sRGB 传递特性和采集端实际使用的 BT.601 有限范围矩阵。CPU 和 GPU 均按原路径生成 NV12，不增加逐帧颜色转换。

- `media_test` 检查合成色块的 NV12 分量，覆盖 CPU 旋转、可用时的 GPU 读回及 CPU 回退。它只检查编码前的颜色。
- 手动测试 `local_pair` 默认保留 60 FPS 流畅优先；`local_pair --144` 用 640×360 高清均衡 HEVC，先静止 3 秒再运动 3 秒。每段沿用目标帧数 90% 的门槛，静止时检查编码尺寸，并分别统计通过以下检查的帧数：16 条单像素亮竖线、16 条单像素暗横线与各自背景的平均亮度差均须至少 100；暗、中、亮三组灰阶的各块亮度误差不超过 12，每组亮度差至少 8。
- 本机合成测试不覆盖平板的颜色解释和实际送屏。真机复测时，在相同分辨率、路由和帧率设置下，比较小字、滚动停下后的细节、红绿蓝色块和实际送屏帧率。

## 构建环境

- Python 3、VS 2022 C++ x64 和 Windows SDK。本机验证版本：MSVC 14.44、Windows SDK 10.0.26100.0。
- `--sdk` 指定含 `deps/submodules/minirtc` 的根目录。本机使用子模块 `19446f0`、xmake 3.1.2 和 `D:\xmake_global` 下已安装的 x64 静态依赖（含定制 libnice、clang-cl 编译的 libyuv）。路径可用 `--xmake`、`--global-dir` 更换。脚本不自动安装缺少的包。
- 启用 NVENC。`--cuda` 指向包含 `include/cuda.h` 的目录，默认读 `CUDA_PATH`，其次使用下方局部目录。当前机器已准备好。清空构建目录后若无 CUDA Toolkit，可先单独准备官方开发头，不修改全局 Python 环境：

~~~powershell
python -m pip --isolated install --index-url https://pypi.org/simple --no-deps --only-binary=:all: --target .\sdk\build\cuda nvidia-cuda-runtime-cu12==12.8.90
~~~

## CMake 接入

~~~cmake
# 在创建宿主和同一链接单元的静态库之前设置。
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
include(sdk/MiniRTC.cmake)
add_executable(my_host main.cpp)
target_link_libraries(my_host PRIVATE sailframe_rtc)
~~~

使用 `-G "Visual Studio 17 2022" -A x64`，以 `--config Release` 构建。导入目标提供 `<minirtc.h>`、`<libyuv.h>` 和静态依赖。CMake 不运行 xmake。如需隔离构建，可用 `--build-dir DIR` 并在 CMake 配置时传入 `-DSAILFRAME_RTC_SDK=DIR/install`。该目录包含配套的头文件、静态库及链接清单，勿单独替换 `minirtc.lib`。
