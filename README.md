# Sailframe 0.2.1 · MatePad 主控与 Windows 被控

> **开箱即用**：[Releases](../../releases) 页面提供通用版 `Sailframe-Windows-x64.exe` 和 `Sailframe-Android-arm64.apk`（含 `SHA256SUMS.txt`），首次打开直接在界面内填写自建信令服务器地址与端口即可使用；如需系统 CA 验证可留空指纹，使用自签根证书时可填写 Base64 SHA-256 指纹。

运行 Windows 版，点击「配置服务器」（或主界面的服务器栏）填写自建信令服务器后点「允许连接」。在平板输入这台电脑的 Sailframe ID 和访问密码。首次连接时，电脑会显示「信任这台平板？」；选「同意并信任」后才开始共享主显示器，后续同一台平板可免重复确认。每次仅允许一个连接，断开后需重新开启。

确认平板和电脑使用同一个服务器，输入 Windows 被控端的 9 位 ID 和访问密码。应用只使用你配置的信令服务器，直连协商和中继地址由该服务器下发。连接模式支持「自动」（严格纯直连优先，失败或超时无缝切换中继）、「直连」与「中继」，连接后分别以「局域网 / P2P / 中继」标识实时链路；远控中支持开启 Windows **隐私屏**（本地黑屏防窥且远端正常画面，电脑端按 `Ctrl+Alt+Shift+B` 可随时退出、断连自动恢复）。

**点电脑卡片即可连接**：首次连接时勾选「记住此电脑」。收到电脑画面后，Sailframe 会保存最近一台电脑的 ID 和用 Android Keystore 加密的访问密码。它只是平板上的连接快捷方式，与 Windows 是否信任这台平板是两项独立设置。密码不会回填到文本框。系统安全存储暂时不可读时，保留记录并提示重试。如果电脑拒绝了已保存的密码，应用会保留设备 ID 并重新显示密码输入框。

- 点「连接其他电脑」可填写新的设备 ID；点击上次的设备 ID 可返回。成功连入另一台电脑会替换上一次的记录。
- 点右上角「连接设置 → 清除连接记录和保存的密码」可手动删除设备 ID 和密码。
- 服务器配置与切换：Windows 被控端与平板端均支持在界面内添加、切换、删除自定义服务器（支持系统 CA 或自建根证书 SHA-256 指纹），配置仅保存在各自本机；如需预置默认服务器，也可在构建前通过 `android/private.properties` 注入（参考 `android/private.properties.example`）。平板与 Windows 必须使用同一信令服务器，切换服务器会清除平板端保存的最近电脑和密码。
- 撤销平板信任：在 Windows 被控端的空闲页点「清除所有可信平板」。此电脑上的所有平板下次连接都需重新确认；Android 的「清除连接记录」不会撤销 Windows 信任。
- 首页右上角的「连接设置 → 画质与帧率」支持手动填写 1–144 的任一整数，预设按钮只用于快速填入。
- 输入密码使用平板系统输入法。接着蓝牙键盘时如需同时弹出软键盘，在系统实体键盘设置中开启「显示屏幕键盘」。
- 手指直接发 Windows 原生触控，实体鼠标和触控板独立工作，不用切换。若电脑不支持原生触控，「远控工具」会提示，手指不会模拟鼠标。
- 画面保持电脑原比例。MatePad 横屏约为 2800×1840，显示 16:10 桌面时会有固定留边；留边不是远端桌面区域，鼠标点击、滚轮和触控不会发送进去，边缘悬停只映射到画面边缘。
- Windows 提供光标图像，实体鼠标由 Android 原生指针显示。新图像还在传输时暂留上一张；电脑只提供形状时，使用对应的系统指针。华为和荣耀设备的特定合成滚动手势会转换成滚轮，不发送为手指触点。
- 默认左下角的悬浮球可以拖到左右两边。平时保持 32% 不透明度，悬停不变亮。点开后，画面设置、网络状态和断开确认都在悬浮球旁展开。网络状态显示连接方式、往返延迟、分辨率、解码与送屏帧率、屏幕刷新率、接收码率、累计包数、丢包率及解码器。
- 远控时，用平板的系统返回手势或返回键打开「远控工具」。再次返回或点关闭即可继续操作。工具里可以发送 Esc、调整画质或断开连接，电脑支持时还可发送文字。工具打开时，鼠标只操作平板上的菜单。应用进入后台会断开连接。

### 先看小字，再看滚动

1. 选高清，先用 60 FPS 连接。打开同一段代码，观察字号、细线和连续运动时的流畅度。
2. 点「画质与帧率」填 90，快速滚动再停下。点悬浮球 →「网络状态」，查看连接方式、延迟、解码和送屏帧率。可在连接中改成 120 或 144，比较同一场景。Windows 会在收到首张桌面图后按请求节奏持续采集/提交，包括静止桌面上的动态壁纸；网络受限时优先保帧率、降低分辨率。实际解码与送屏帧率仍会受编码器、网络和显示合成影响。
3. 在支持触控的窗口里用手指点按、滑动和双指缩放，接着用实体鼠标移动、右键和滚轮。组合键被系统拦截时，可在连接设置中按需启用「实体快捷键」。

**如何看帧率**：Windows 确认的是请求档位；解码数来自视频回调，送屏数统计最近一秒成功的 EGL 提交。屏幕刷新率（Hz）读取平板系统报告的当前显示模式，不等于视频帧率。接收码率是最近统计区间的估算值，累计包数从统计创建时开始计数，丢包率是比例。Android 可用 `adb logcat -s SailframeFPS` 查看目标帧率、解码/送屏帧率、网络、编解码器和往返延迟。Windows 被控端每秒追加一行诊断到 `%LOCALAPPDATA%\Sailframe\performance.log`，记录 DXGI 新桌面帧、采集节拍、GPU/CPU NV12 路径、提交给 MiniRTC 的帧调用、出站码率/累计 RTP 包、编码器、路由和 RTT；API 调用返回 0 只表示调用被接受，不等于编码或送达。新版 Sailframe Windows 会按平板的自定义上限采集，编码器仍使用兼容档位。连接旧 Windows CrossDesk 时，支持 30、60、120、144 四档；非标准目标向上取支持档，例如 90 请求 120，平板只按 90 的节奏提交最新画面。实际值还受编码器、网络和面板合成影响。

### 维护入口

- Android 源码在 `android/app/src/main/java/dev/sailframe/remote/`。主界面和会话由 `MainActivity` 切换，`Home` 负责连接表单，`Session` 管理一条前台连接，`SessionOrb` 负责悬浮球和面板定位。
- 改画质交互看 `PicturePanel`；改四档兼容规则看 `FrameLimit`；本地节奏和刷新率选择在 `video/FramePacer`、`video/RefreshMode`。避免用电脑确认档位覆盖平板自定义上限。
- `engine/Link` 负责登录、握手、画质确认与关闭，`engine/Payloads` 负责协议字段，`input/` 独立处理触控和键盘。原生桥和 MiniRTC 构建依赖见 [engine/README.md](engine/README.md)。
- [windows/](windows/README.md) 包含 Windows 被控端、D3D11 采集、输入、光标和传输。测试使用合成画面，不读取桌面。
- 图标源为 `brand/Sailframe.svg`，用 JDK 17、Android Command-line Tools 和 FFmpeg 运行 `brand/export.ps1`，同步 Android 矢量、PNG 和 ICO。图形透明，部分 Android 桌面会给所有应用统一添加底板。

### 构建与测试

Windows，JDK 17、Android SDK 36.1，设置 JAVA_HOME、ANDROID_HOME。若从源码构建原生桥，需先准备 `third_party/minirtc-sdk` 并执行 `python engine/build.py`。默认服务器可通过本机 `android/private.properties`（参考 `android/private.properties.example`）的 `serverHost`、`serverPort`、`serverCaPin`（以及可选 `secondaryHost`、`secondaryPort`、`secondaryCaPin`）配置；缺省时请在应用里填写自定义服务器。不要在仓库或日志中提交真实密钥、服务器地址或证书指纹。

如果服务器使用自建 CA，先用独立可信渠道确认公开根证书并在平板上安装。在 `android/private.properties` 同时指定 serverHost、serverPort 和 serverCaPin。serverCaPin 是根证书 DER 的 SHA-256 指纹（标准 Base64），不是服务器叶证书的指纹。更换根证书后需要更新配置并重新构建。此本地配置不在源码压缩包中。

```powershell
cd android
.\gradlew.bat :app:assembleDebug :app:assembleDebugAndroidTest
# 在指定的 USB 测试机上安装并运行；不要在使用中的 Sailframe 会话上运行
adb -d install -r app/build/outputs/apk/debug/app-debug.apk
adb -d install -r app/build/outputs/apk/androidTest/debug/app-debug-androidTest.apk
adb -d shell am instrument -w dev.sailframe.remote.test/androidx.test.runner.AndroidJUnitRunner
```

`assembleStudio` 仅用于界面预览，包名附加 .studio，不带连接引擎。默认自动测试只连接回环地址；可选的真实 TLS 测试见 [engine/README.md](engine/README.md)。真实的远控、文字清晰度和连续滚动需要用自己的电脑与平板试用。
