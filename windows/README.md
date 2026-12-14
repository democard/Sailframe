# Sailframe · Windows 被控端

从本目录构建前，准备 [MiniRTC SDK](sdk/README.md)。程序支持在界面内直接添加、切换、删除自定义信令服务器（支持系统 CA 留空指纹，或填写自建根证书 44 位 SHA-256 Base64 指纹），连接失败时会自动退避重连直到手动取消。如需在编译期预置默认主/备服务器，可在项目根目录准备 `android/private.properties`（参考 `android/private.properties.example`）。平板与电脑必须使用同一信令服务器。

~~~powershell
cmake -S . -B build-host -G "Visual Studio 17 2022" -A x64 -DSAILFRAME_HOST=ON
cmake --build build-host --config Release --parallel 5
ctest --test-dir build-host -C Release --output-on-failure
.\build-host\Release\Sailframe.exe
~~~

启动后点「允许连接」，平板连接本机 ID，再在电脑确认本次授权。切换服务器会重建会话；主机身份和可信平板按服务器隔离。会话只共享主显示器。平板 0.2.1 支持设置 1–144 的采集上限、「自动 / 直连 / 中继」连接模式及 Windows 隐私屏（`WDA_EXCLUDEFROMCAPTURE`，支持 `Ctrl+Alt+Shift+B` 本地退出与断连自动恢复）。host/session.cpp 负责会话，room.cpp 管理回调队列，media、input、cursor 和 ui 各自独立。手动测试目标 local_pair 仅供同机合成视频互通验证。

## 单独使用采集节奏库

`sailframe_capture` 是静态库。宿主在用户确认的会话中选择显示器和同一显卡上的 D3D11 设备，再由采集线程调用 `capture_desktop`：

```cpp
sailframe::FramePump pump(90);
sailframe::Encoder sink{
    [&] { return encoder.has_free_slot(); },
    [&](const sailframe::DesktopFrame& frame) {
        encoder.copy_and_submit(frame.texture, frame.rotation, frame.slot.started);
    }
};
auto counts = sailframe::capture_desktop(pump, output, device, sink);
```

示例中的 `encoder` 是宿主的编码器。贴图只在回调中有效；异步编码时，返回前先在同一设备上复制到编码器自己的纹理。若已有桌面复制对象，可直接调用 `capture_frames`。

- 控制线程用 `pump.set_fps(n)` 热切换 1–144 的任意整数，非法值返回 false 并保留原值。编码器需按实际时间戳处理变帧率。
- 没有画面更新时不重复提交。编码器忙时留待下次取最新画面，错过的时隙不补发。光标单独处理。
- 结束时调用 `pump.stop()`，等待采集线程退出再释放依赖。显示器断开或权限变化时，捕获异常中的 HRESULT 交给宿主处理；重新选定显示器后新建 FramePump。
- 下方独立测试的 FPS 指传入编码回调的频率，不是网络传输或平板显示帧率。

## 构建与验证

Windows 10 1803+，CMake 3.20+，C++17。以下命令在本目录运行：

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build -V
```

测试只用内存生成的 32×32 WARP 动态纹理，模拟 DXGI 输出，走实际采集调度、取帧和释放路径。每档测约 2 秒，按首尾两次回调的时间差计算；计数含首尾。实测记录见 `build/Testing/Temporary/LastTest.log`。真实桌面入口已编译，未启动抓屏。

| 目标 FPS | 回调 FPS | 回调间隔 P95（ms） | 跳过时隙 |
| ---: | ---: | ---: | ---: |
| 72 | 71.99 | 14.25 | 0 |
| 90 | 89.99 | 11.40 | 0 |
| 100 | 99.97 | 10.36 | 0 |
| 144 | 143.99 | 7.29 | 0 |

另用虚拟时钟逐档核验 1–144 的 100 秒时间线，测试跨线程调速、停止、非法值、静止后恢复、编码过载、回调抛错及模拟断屏。
