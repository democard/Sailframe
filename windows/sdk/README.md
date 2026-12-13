# Windows MiniRTC SDK

在 `windows` 目录运行：

~~~powershell
python .\sdk\build.py
~~~

脚本从 `third_party/minirtc-sdk/deps/submodules/minirtc` 编译 **x64 Release /MT**，沿用上游的 xmake 依赖图。只在 `sdk/build` 中生成 Sailframe 的 WSS 校验副本和构建产物；不编译原应用。上游版本、`host/prepare_tls.py` 或依赖变更后重跑，再配置 CMake。

## 构建环境

- Python 3、VS 2022 C++ x64 和 Windows SDK。本机验证版本：MSVC 14.44、Windows SDK 10.0.26100.0。
- `--sdk` 指定含 `deps/submodules/minirtc` 的根目录（默认 `third_party/minirtc-sdk`）。本机使用 xmake 3.1.2 及对应 x64 静态依赖（含定制 libnice、clang-cl 编译的 libyuv）。路径可用 `--xmake`、`--global-dir`（默认读 `XMAKE_GLOBALDIR`）更换。脚本不自动安装缺少的包。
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
