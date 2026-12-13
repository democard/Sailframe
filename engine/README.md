# Sailframe Android engine

在 Windows 上使用 Python 3、Android SDK 和 NDK 28.2.13676358：

```powershell
python .\engine\build.py
```

默认从 ANDROID_HOME 定位 NDK；可以用 --ndk 指定安装目录。--sdk 默认为
`third_party/minirtc-sdk`。它是只读的本地依赖根，必须具备这三组现成输入：

- deps/submodules/minirtc/src/api/minirtc.h；
- apps/android/.native/build/android/arm64-v8a/release/libminirtc.a（平板适配版）；
- apps/android/.native/packages 下 build.py 列出的 ARM64 静态库及 libyuv 头文件。

脚本只编译 bridge.cpp 和 video.cpp，直接链接这些静态库，不构建或打包旧应用。
链接成功后替换 jniLibs/arm64-v8a/libsailframe.so。Android debug 和 release 使用此文件；
studio 是无原生引擎的界面预览。变更 C++ 或升级依赖后再运行脚本。

## 会话边界

- 每次用户发起的前台连接新建一个 Link。收到 connected 后允许挂载 Surface；
  也可以提前挂载。切换时，务必等 surface(newSurface, afterSwitch) 的回调后
  再回收旧 Surface。离开控制界面调用 close()，连接失败或断开由 ended 回调告知。
- 启用 serverCaPin 时，SignalTrust 仅为配置中的主机与端口导出匹配的 Android 已安装根证书。
  证书缺失或已过期时停止连接；其他地址仍使用系统信任根。MiniRTC 继续验证证书链和主机名。
  本机注册身份按服务器隔离加密保存，与远端访问密码使用独立的密钥。
  未勾选「记住此电脑」时密码只用于本次加入。勾选后 SavedAccess 使用 AES-GCM，
  以服务器、端口、设备 ID 绑定密文。只有收到 Windows 首帧并成功显示后才写入偏好。
  密码被明确拒绝时移除失效密文，普通断网不删除。
  控制端等待连接就绪及 SRTP 激活报告，向用户指定的 Windows 端定向发送控制数据。
  当前仅支持密码认证，不提供设备信任配对、无人值守监听、文件传输或音频。
- 首屏取 Display1。HEVC 需要平板硬件解码支持；也可协商 H.264。媒体线程只保留一个待提交帧。
  frame 表示成功向指定的 Surface 提交，不是面板实测刷新率；stats 的帧率按解码回调计数，
  路径、RTT 和实际解码器来自 MiniRTC，而不是用户设置的偏好。
- 控制端通过 supports_cursor_image 请求 Windows 的 PNG 位图。JNI 接收 cursor_image 和 mouse，
  Link 在工作线程解码。DesktopView 根据 image_id 匹配形状更新，按图像到达顺序缓存最近 64 张。
  图像和热点使用相同的桌面缩放比例。电脑已把光标画进视频时，平板不重复叠加。
- androidTest 的 LinkLoopbackTest 在 ARM64 调试版检查 JNI/TLS 首包、密码保存与复用、Surface 切换和连续释放；
  只连本机回环随机端口，不完成登录。SignalTrustTest 测试证书选择与端点隔离。
  显式加入 `-e verifyServerTls true` 时还用导出的信任根做一次真实 TLS 握手并核验主机名。
  该测试不发起信令登录或远程控制。
