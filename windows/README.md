# Sailframe · Windows 被控端

从本目录构建前，准备 [MiniRTC SDK](sdk/README.md)。统一正式版不包含内置服务器地址或证书指纹，首次运行可在窗口「服务器」菜单中配置自建信令服务器（支持系统证书或 44 位 Base64 SHA-256 私有 CA 指纹），配置保存在 `%LOCALAPPDATA%\Sailframe\servers.json`；平板与电脑必须使用同一信令服务器。

~~~powershell
cmake -S . -B build-host -G "Visual Studio 17 2022" -A x64 -DSAILFRAME_HOST=ON
cmake --build build-host --config Release --parallel 5
ctest --test-dir build-host -C Release --output-on-failure
.\build-host\Release\Sailframe.exe
~~~

启动后自动等待平板连接；若已手动停止，点「允许连接」。登录任务带 `--tray` 时，只有成功添加托盘图标才会隐藏主窗口。普通启动会请求已运行实例显示窗口。当前 EXE 要求管理员权限，取消 UAC 会阻止新实例发出该请求。

托盘启动时不初始化动态背景解码器，窗口可见且允许播放时才加载。收到锁屏通知后停止接入；解锁和旧会话退出都完成后，原先正在登录、等待、重试或共享的主机才会重新等待连接。锁屏前手动停止、尚在审批、休眠或用户切换不会触发这次恢复。

首次连接需在电脑确认授权。切换服务器会重建会话；主机身份和可信平板按服务器隔离。会话只共享主显示器。平板 0.1.9 支持设置 1–144 的采集上限。host/session.cpp 负责会话，room.cpp 管理回调队列，media、input、cursor 和 ui 各自独立。手动测试目标 local_pair 仅供同机合成视频互通验证。

## 会话中切换画面设置

主机在 `host_info` 中声明 `supports_ordered_video_settings`。新版平板在 type 11 的 `video_settings` 中传 `ordered: true`，每条连接从 1 开始编号，超过 4294967295 后回到 1。主机缓存最新编号的处理结果；重复的同一请求只重发结果，迟到或同号不同参数的请求被拒绝。未协商有序设置时沿用旧规则，不要求编号递增；同一连接一旦启用有序模式就不能退回。

例如 90 → 100 FPS 仍属于 120 FPS 编码档。画质和偏好不变时只调整采集节奏。若码率上限提交失败，主机会尝试恢复旧编码配置并拒绝此次请求；恢复失败或采集线程已停止时结束会话。type 12 应答会回显编号、画质、编码帧率、采集帧率和偏好。`accepted` 表示配置请求已接受，码率上限由 SDK 异步处理。

有序应答发送返回 `-2` 时，主机允许平板通过原请求补发取得结果。其他控制消息仍按原规则处理。实际断开或加密失效仍立即结束会话。

## 性能日志

`%LOCALAPPDATA%\Sailframe\performance.log` 记录已授权共享期间的完整采集区间，不记录登录或待机心跳。时间戳为 UTC。连续采样时按以下顺序排查：

1. 看 `capture_target_fps` 和 `capture_slots_per_s`。后者包含空闲、繁忙与正常提交的时隙，不包含跳过的时隙。
2. 看 `capture_backend`。保留旧字段名 `dxgi_new_fps` 和 `dxgi_cadence_ms`：DXGI 使用新桌面呈现及其时间戳，WGC 使用本次取到的最新帧及其系统时间戳。新帧不等于像素变化。没有发生转换的区间也可能显示 `conversion_backend=unknown`。
3. 看 `mini_rtc_send_calls`。正常运行时应等于 `capture_slots - idle_slots - busy_slots`。API 返回 0 不保证编码或送达。与下方独立采集库不同，宿主 `media/screen.cpp` 会在桌面静止时继续提交最近的画面。
4. `video_probe=v2` 时，`video_observed` 是进入桌面流控制器的有效调用数。`budget_fps` 是最近的预算建议，`admission_fps` 是向码控传递的编码档上限。桌面由采集时钟定时，静止时也不按预算再筛一次。旧 SDK 或尚未观察到调用时为 `unavailable`，不输出编码数据。
5. 对启动了编码队列的桌面流，`video_observed` 应等于 `encode_admitted` 加七类互斥的未准入次数：暂停 `paused_drops`、分配为零 `zero_budget_drops`、传输未就绪 `transport_wait_drops`、等待关键帧重试 `key_wait_drops`、码控 `rate_control_drops`、发送队列超限 `pacer_rejects` 和编码排队槽占用 `encode_queue_drops`。`encode_calls` 是实际调用编码器的次数，`encode_negative` 记录负返回值。
6. `encoded_frames` 和 `encoded_fps` 按编码器输出回调计数，异步输出可能跨区间，且可能在发包前被丢弃。结合最近输出的 `encoded_width`、`encoded_height` 看分辨率变化，本区间无输出时尺寸为 0。
7. 看最近一次网络报告的 `outbound_bitrate_bps` 和 `outbound_rtp_packets_total`。原始视频 RTP 在本机成功提交后计数，字节含 RTP 头、不含 SRTP 附加开销、重传、纠错和填充。网络报告与采集时间窗独立；`rtt_ms=-1` 表示无有效采样。要确认接收和播放，需对照平板同一时段的解码与送屏统计。
8. 按 `route` 分组比较延迟。`direct_tier` 沿用界面分类：直连时为 `lan`、`p2p` 或 `unknown`，非直连为 `na`。这是地址特征推断，不记录端点地址。

**定位排队尖峰。** `pacer_max_ms` 是采样到的最长预计发送排队时间，`oldest_packet_max_ms` 是队首包最长已等待时间。两者分别达到 80 和 100 ms 时计入 `pacer_full` 和 `pacer_expired`，同时命中只算一次 `pacer_rejects`。`encode_queue_max_ms` 是完成编码准备的任务在编码队列中的最长等待时间，不含编码耗时。三个峰值均为本次日志区间的最大值，无样本为 -1。各峰值可能来自不同画面，不能相加估计端到端时延。

**定位采集停顿。** 144 FPS 的周期约为 6.94 ms。回调结束时，最近到期的时隙若仍在半周期容差内，可立即采最新画面；此前错过的时隙计入 `skipped_slots`，不批量补发。例如耗时 14 ms 时跳过第一个时隙，立即使用第二个。`near_deadlines` 仅统计未跳过中间时隙且在容差内立即继续的次数。虚拟时钟边界见 `tests/rate_test.cpp`。

需要 CPU 读取共享 NV12 纹理时，同一槽位的同一张画面只复制到暂存纹理一次，重复提交仍有各自的时间戳。槽位重写前作废暂存数据。读回遇到锁超时会使用保留的最新 BGRA 图像重试，硬错误转到 CPU 转换；静止时无需等下一次桌面变化。原生 GPU 编码不需要读回时不创建暂存纹理。合成纹理测试见 `media/media_test.cpp`。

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
