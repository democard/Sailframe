# Sailframe

Sailframe 是一套面向局域网与广域网的低延迟桌面远程控制工具，包含 **Windows 被控端** 和 **Android（arm64-v8a）主控端**，基于 WebRTC / MiniRTC 实现硬件加速画面传输、低延迟音频与输入控制。

## v0.3.0 统一正式版

从 `v0.3.0` 起，Windows 和 Android 均发布**单一统一正式版**，安装包内不包含任何硬编码服务器地址或私有证书指纹：

- **多服务器管理**：两端均支持添加、编辑、切换和删除多个自定义信令服务器。
- **系统 CA / 私有 CA**：留空使用系统证书校验；也可填写 44 位 Base64 SHA-256 私有 CA 指纹，Android 端支持从系统已安装的用户 CA 证书一键填入。
- **共享 `servers.json` 导入/导出**：Windows 配置保存在 `%LOCALAPPDATA%\Sailframe\servers.json`，Android 端支持通过 JSON 文件或剪贴板直接导入/导出同格式配置。
- **旧版迁移说明**：由于 `v0.2.1` 的临时签名文件不再保留，从 `v0.2.1` 升级到 `v0.3.0` 需卸载旧版 Android 应用一次；从 `v0.3.0` 起长期保持统一签名原位升级。

## 主要特性

- **高帧率低延迟视频**：硬件编码/解码直通渲染，支持高刷新率桌面串流与直连优先、失败自动回退中继（`自动` / `直连` / `中继`）。
- **平滑音频播放队列**：Lock-free 环形缓冲与自适应微速追帧，消除网络抖动下的音频爆音与硬跳帧。
- **隐私屏与远控工具**：通过 `WDA_EXCLUDEFROMCAPTURE` 在电脑端全黑防窥（支持 UAC/桌面切换自动置顶重排，`Ctrl+Alt+Shift+B` 本地退出），支持文件传输、远程锁屏/重启/关机、画中画悬浮窗与局域网唤醒（WoL）。
- **键鼠与触控优化**：触控轻点光标同步、单指拖动标题栏、外接鼠标防悬浮菜单穿透、大光标/画笔按视频比例缩放。

## 目录结构

- `android/`：Android 主控端（Java + Gradle，arm64-v8a）
- `engine/`：Android 原生引擎构建脚本与 C++ 桥接层（`libsailframe.so`）
- `windows/`：Windows 被控端（C++ / CMake / Ninja / Win32 玻璃 UI）
- `brand/`：应用图标与品牌资源

## 构建说明

- **Android 引擎与 APK**：参考 `engine/` 完成 `libsailframe.so` 构建后，在 `android/` 运行：
  ```powershell
  .\gradlew.bat :app:testDebugUnitTest :app:assembleRelease
  ```
- **Windows 被控端**：准备 MiniRTC SDK 后参考 `windows/README.md`：
  ```powershell
  cmake -S windows -B windows\build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DSAILFRAME_HOST=ON
  cmake --build windows\build-release
  ctest --test-dir windows\build-release --output-on-failure
  ```

## `servers.json` 示例

```json
{
  "version": 1,
  "selected": "srv-1",
  "custom": [
    {
      "id": "srv-1",
      "name": "主服务器",
      "host": "signal.example.com",
      "port": 9090,
      "root_pin": ""
    }
  ]
}
```