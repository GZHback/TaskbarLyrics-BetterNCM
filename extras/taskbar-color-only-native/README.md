# Taskbar Lyrics 原生纯变色覆盖层

这是一个**独立、可选安装**的 BetterNCM 插件。它不修改 TaskbarLyrics 的 `src/`、`dist/` 或 `native.dll`，只替换纯变色覆盖层的渲染进程，并继续使用 TaskbarLyrics 已经写出的歌词状态和 HTTP 协议。

原名 `TaskbarLyricsColorOnly`（WPF 版）的插件包与本插件使用相同的 slug，二选一安装即可；升级时新包会覆盖旧包。

## 做了什么

- 用 **C++ / Win32 / DirectWrite / Direct2D** 重写渲染，去掉 .NET Framework、WPF、XAML 和 JIT 的基础开销；
- 覆盖层通过 Win32 **owner** 挂到 `Shell_TrayWnd`，Windows 保证它位于任务栏之上，不需要每次点击任务栏后抢 topmost；
- 不使用 `SetParent` 变成跨进程子窗口，也不注入 `explorer.exe`。覆盖层仍是无边框、鼠标穿透、不可激活的独立透明窗口；Explorer 重启后优先直接重新绑定新的 `Shell_TrayWnd`，若 owner 被系统清除且原窗口无法再设置 owner，则保留进程和 HTTP 服务并以新任务栏为 owner 重建窗口；
- 显式拦截 `WM_GETOBJECT`，不向任务栏的无障碍树暴露自己的 UIA Provider，避免同步跨进程 UIA 查询让 Explorer 卡住；
- 保留现有的纯变色表现：当前字/词使用原始亮度并放大到 `1.08×`，其余主歌词压到 `min(原始透明度, 50%)`，原位置用透明 drawing effect 隐藏以避免重影；
- 放大后的当前词按**墨迹中心**对齐原范围，并按基线锚定；不直接缩放已栅格化的位图，因此放大后仍然清晰；
- 翻译保持单独排版，按主歌词原始墨迹中心做光学居中，不随当前词左右跳动；
- 保留单层向下的淡阴影、颜色、字号、字重、正常/斜体、行距、字族回退、DPI、窗口几何跟踪、全屏自动隐藏和原生歌词窗口短暂隐藏时沿用最后位置；
- 资源按行、字体、字号、颜色、宽度和当前词缓存；只有歌词和可见状态变化时才重建对应 TextLayout；
- HTTP 状态服务仍是 `127.0.0.1:62335` 的 `POST /state`、`GET /health`，插件包装器无需修改协议；`/health` 额外返回 `version`、`lease`、`taskbarOwned` 和 `taskbarAttachCount` 便于诊断；
- 覆盖层 exe 随插件打包，插件加载时通过 BetterNCM `app.exec` 自动启动，并使用 `--lease` 心跳：插件每 2 秒的 `/health` 续租，网易云或插件停止后覆盖层约 10 秒内自动退出，不会留下孤儿进程。

实现思路参考了 [BetterLyrics](https://github.com/jayfunc/BetterLyrics) 的分层缓存和任务栏挂载经验，但本目录代码为独立编写，不复制其 GPL 源码。

## 本机实测对比

同一台 Windows 11 26100、1920×1080、100% 缩放、`yyb` 字体，播放态连续采样约 60 秒：

| 指标 | 旧 WPF 覆盖层 | 原生 v2.0.0 |
|---|---:|---:|
| 工作集 | 约 83–93 MB | 22.6–22.9 MB |
| 私有内存 | 约 78–103 MB | 5.3–5.7 MB |
| 句柄 | 约 668–688 | 234–243 |
| CPU | 约单核 8–9% | 约单核 1.79% |

最终 60.2 秒采样中 CPU 时间增加 1.076 秒，工作集 22.6→22.9 MB，私有内存 5.3→5.5 MB。采样期间遇到一次 Explorer 重启，覆盖层自动恢复并继续渲染；上述数据包含恢复过程的少量开销。数据仅代表这台机器和这次测试，不等于所有环境下的保证值。

## 安装（普通用户）

从本仓库此目录的 GitHub Actions `native-color-overlay-plugin` 构建产物（或对应 Release）取得 `TaskbarLyricsColorOnly-Native.plugin`，放入 BetterNCM 的 `plugins` 目录，重启网易云音乐。

插件包内已经包含 `TaskbarLyricsColorOverlay.exe`。BetterNCM 会把插件解压到 `plugins_runtime/TaskbarLyricsColorOnly/`，插件脚本随后启动同目录的原生程序，不需要单独创建开机启动项。

从旧 WPF 版本升级时，如果过去手工设置过 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 下的 `TaskbarLyricsColorOnly` 自启动项，请先删除它并结束旧的 `TaskbarLyricsColorOverlay.exe`，避免旧 WPF 进程占用 `62335` 端口。

## 构建（开发者）

要求 Windows 10/11 x64、CMake 3.20+、Visual Studio 2022 或 Build Tools（含 C++ 桌面工具和 Windows SDK）。

```powershell
cmake -S extras/taskbar-color-only-native/cpp -B build-native-color-overlay -A x64
cmake --build build-native-color-overlay --config Release --parallel
```

产物为 `build-native-color-overlay/Release/TaskbarLyricsColorOverlay.exe`。把它复制到本目录的 `plugin/`，再将 `manifest.json`、`main.js`、`TaskbarLyricsColorOverlay.exe` 三个文件打包为 zip，扩展名改为 `.plugin`。

仓库工作流 `.github/workflows/build-native-color-overlay.yml` 会在 Windows runner 上完成上述编译和打包，并上传：

- `native-color-overlay-exe`：单独的 x64 Release 程序；
- `native-color-overlay-plugin`：可直接安装的完整可选插件包；
- 两个原始文件的 SHA-256 校验值。

## 行为与限制

- 只在 Windows 11 26100、1920×1080、100% 缩放、单显示器、`yyb` 字体下做过完整实测；高 DPI、多显示器、竖排/顶部/右侧任务栏仍需额外验证；
- 覆盖层跟随 TaskbarLyrics 原生 `taskbar_lyrics` 窗口的矩形；它不是把内容画进 Explorer 的 XAML 任务栏，因此布局不参与系统任务栏自身排版，也不会修改任务栏控件；
- 只支持主任务栏 `Shell_TrayWnd`；副屏 `Shell_SecondaryTrayWnd` 尚未支持；
- 固定光学居中，不同步 TaskbarLyrics 的下划线、删除线、非居中主歌词对齐设置，与旧 WPF 覆盖层限制一致；
- 原生程序启动时的 `GetDpiForWindow` 使用目标窗口 DPI；没有音频时的纯音乐行、长歌词裁剪、字体回退仍由 TaskbarLyrics 的排版参数决定；
- 仍需本机回环 HTTP 传递状态，没有额外认证；端口只监听 `127.0.0.1`，不接受外部网络连接；
- Explorer 卡顿时覆盖层会随任务栏一起不可用，这是系统级问题，不由覆盖层崩溃引起；若需要更强的任务栏恢复能力，可继续把其他插件对 UIA 的同步查询移出任务栏消息线程。

## 许可证

与仓库其余代码一样使用 MIT。第三方项目和商标归各自作者所有。
