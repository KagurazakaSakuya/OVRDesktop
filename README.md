# OVR Desktop

轻量级 **Windows + SteamVR** 桌面叠加层工具。在 VR 场景中直接呼出并操作 Windows 桌面，支持双手射线控制、虚拟键盘、HUD 跟随、系统通知以及一键 OTA 自动更新。

## 快速开始

1. 前往 [Releases](https://github.com/KagurazakaSakuya/OVRDesktop/releases/latest) 下载 `OVRDesktop-performance-win64.zip` 并解压到固定目录。
2. 启动 SteamVR，双击运行 `OVRDesktop.exe`（需保留完整目录，不要单独复制 EXE）。
3. **两只手柄同时双击握持键** 呼出或隐藏桌面（也可按 `Ctrl + Alt + D`）。

> 可在桌面端窗口的 **「启动与权限」** 页开启 **随 SteamVR 启动**、**Windows 通知** 和 **管理员窗口操作**；在 **「软件更新」** 页可随时检查并自动更新到 GitHub 最新版本。

## 常用操作

| 操作 | 手柄 |
| --- | --- |
| 显示 / 隐藏桌面 | 双手同时双击握持键（或 `Ctrl + Alt + D`） |
| 移动鼠标 / 点击 | 任意一只手瞄准桌面，扳机点击或拖拽 |
| 滚动页面 | 摇杆上下（触摸模式下也可按住扳机上下滑动） |
| 右键 | Quest 左 X / 右 A · Index A · Vive 触控板点击 |
| 移动 / 旋转屏幕 | 单手长按握持键拖动 |
| 缩放 / 推拉距离 | 抓取屏幕时，同手摇杆左右缩放、上下推拉 |
| 工具栏 | 屏幕下方可切换鼠标/触摸模式、固定、键盘、设置、HUD 跟随、收起 |

## 主要特性

- **低延迟 GPU 桌面捕获**：基于 Windows Graphics Capture / DXGI，隐藏时不占用采集开销。
- **双手独立指针与虚拟键盘**：支持双手协同打字、修饰键锁存、独立摆放与锁定。
- **HUD 跟随与房间固定**：支持随头显移动或锁定在空间固定位置，顶部显示时间与头显电量。
- **多语言界面**：内置 8 种语言，默认自动匹配 Windows 系统语言。
- **内置 OTA 自动更新**：支持免 GitHub API 限流多源检查、镜像回退下载与 SHA-256 校验。

## 快捷键

- `Ctrl + Alt + D`：显示 / 隐藏桌面
- `Ctrl + Alt + R`：按当前朝向重新定位
- `Ctrl + Alt + H`：切换 HUD 跟随
- `Ctrl + Alt + K`：开关虚拟键盘
- `Ctrl + Alt + T`：切换触摸 / 鼠标模式
- `Ctrl + Alt + End`：退出程序

## 从源码构建

需要 Windows 10/11 与 Visual Studio 2022（C++ 桌面开发工具）：

```powershell
.\scripts\build.ps1 -Configuration Release
.\scripts\package.ps1 -Configuration Release
```

更多架构与测试说明见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)、[docs/PERFORMANCE.md](docs/PERFORMANCE.md) 与 [docs/TESTING.md](docs/TESTING.md)。
