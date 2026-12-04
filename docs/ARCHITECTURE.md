# 实现结构

```text
Windows Graphics Capture（排除鼠标）→ D3D11 源纹理 → 缩放 shader → OpenVR Overlay
                                                     ↓
                                           SteamVR compositor
                                                     ↓
                                           VD / Steam Link / DP

SteamVR Input → 控制器 aim pose → 屏幕局部平面求交 → 显示器像素
                                                       ↓
                                     Windows 虚拟桌面绝对坐标
                                                       ↓
                                       SendInput 鼠标/按键/滚轮
```

应用初始化为 `VRApplication_Overlay`，不抢占场景应用。它是独立的 Windows 程序，不需要向游戏或 SteamVR 注入 DLL。`CreateOverlay` 创建自由定位的桌面；动作和应用清单注册用于 SteamVR Input 发现。应用清单永久注册，单独的 `VRApplication_Utility` 命令通过 `SetApplicationAutoLaunch` 管理自动启动，并读回校验。参考 [Valve IVRApplications 接口](https://github.com/ValveSoftware/openvr/blob/master/headers/openvr.h)。

`ApplicationRegistration.h` 使用稳定标识 `local.ovrdesktop`。SteamVR 对重复标识可能返回 Add 成功但继续使用旧清单，所以注册还核对 BinaryPath 和 Arguments；仅移除经检查只描述本程序的旧 `application.vrmanifest`，再添加目标路径。保留已有自动启动开关，显式 enable 命令才开启；不修改用户的其他启动应用。

`RuntimeLifecycle.h` 使用 Windows 可等待进程句柄与事件，识别同会话、正确安装目录的 `vrserver` / `vrmonitor`；句柄绑定具体进程实例，PID 重用不会接续旧会话。全局、桌面 Overlay、工具栏 Overlay、自制键盘 Overlay 四处处理退出请求。收到信号即撤销输入许可，独立线程在 500ms 清理宽限后执行本进程退出，另一个短时终止线程将输入释放卡死的额外等待限制为 50ms。所有监视对象比 OpenVR/D3D 对象存活更久，因此 VR_Shutdown 卡死也在覆盖内。依据 [Valve Overlay 示例的 Quit 处理](https://github.com/ValveSoftware/openvr/blob/master/samples/helloworldoverlay/openvroverlaycontroller.cpp) 与 [Windows 多对象等待](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitformultipleobjects)。

运行时进程监视在 VR_Init 前建立。初始化遇到 108 / 126 / 215 等头显未就绪错误时，使用可被退出事件唤醒的 500ms 间隔重试，并处理退出热键；不重试接口不匹配等永久错误。这样 SteamVR 自动启动早于 Quest 连接时仍可等待，也不会在 SteamVR 退出后继续重连。诊断 `--vr-smoke` 保留立即报告错误的行为。

## 模块

| 文件 | 职责 |
| --- | --- |
| `src/main.cpp` | 生命周期、全局热键、显隐状态、位置控制、采集调度和 OpenVR 提交 |
| `src/ApplicationRegistration.h` | 持久注册、旧版本迁移、自动启动设置和路径读回 |
| `src/RuntimeLifecycle.h` | 退出事件识别、当前 SteamVR 进程句柄监视、清理超时自我结束 |
| `src/DesktopCapture.*` | 在 SteamVR 指定显卡上创建 D3D11 设备、桌面采集、纹理缩放和旧 DXGI 显示器旋转 |
| `src/CursorlessCapture.*` | GPU 捕获时排除 Windows 原生光标，帧池、尺寸变化及资源释放 |
| `src/ControllerInput.h` | 动作清单和 SteamVR Input，避免硬编码设备索引或旧版控制器按钮编号 |
| `src/HandSelection.h` | 双手控制权、按键期间锁定和换手意图检测 |
| `src/GripShortcut.h` | 双手握持同步双击、释放要求、单手长按与快捷手势的抓取分流 |
| `src/MouseInput.h` | DPI 无关的虚拟桌面坐标、系统鼠标注入、桌面切换检查及按键释放 |
| `src/PointerInteraction.h` | 像素范围防抖、帧率独立平滑、短按/滑动状态机、操作栏命中测试 |
| `src/ScreenGrab.h` | 抓取/滚轮二维轴分配、松手后回中保护、尺寸及控制器方向推拉 |
| `src/Toolbar.h` | GDI 生成中文操作栏纹理、独立 Overlay 的位置与显隐 |
| `src/KeyboardInput.h` | QWERTY 布局、命中区域、修饰键状态、Windows 虚拟键事件和部分发送释放修复 |
| `src/Keyboard.h` | 自绘键盘、独立 Overlay、射线防抖、前台窗口校验和输入发送 |
| `src/PanelTexture.h` | 操作栏与键盘的持久 D3D11 纹理 |
| `src/PanelPointer.h` | 离线界面诊断使用的画布圆环指针 |
| `src/PanelPlacement.h` | 独立键盘位置、收起操作栏布局、逐手防抖和指针位置 |
| `src/HudAttachment.h` | 保存完整头显相对变换、无跳位切换、拖动更新与追踪空间重置 |
| `src/HandPointers.h` | 左右手独立的透明指针 Overlay 和按下反馈 |
| `src/NotificationState.h` | 通知首次快照、去重、显隐过滤、限长队列和过期策略 |
| `src/Notifications.*` | Windows 应用身份激活、通知权限和可停止的后台读取线程 |
| `src/NotificationPanel.h` | 应用名和正文画布、居中非交互弹窗、5 秒消失 |
| `src/InputRouting.h` | 三个界面的射线命中与逐手柄动作集优先级 |
| `src/PanelDiagnostics.h` | 无头显的悬停重绘、纹理身份与 GPU 像素读回检查 |
| `src/Geometry.h` | 刚体变换、完整头部朝向、屏幕求交、多显示器归一化、输入重新启用逻辑 |
| `src/Settings.h` | INI 解析、无效值回退和范围校验 |
| `assets/` | 本地化动作和控制器绑定 |

## 位置与射线

左右手通过 `GetInputSourceHandle` 获取来源，数字、模拟和姿态查询均传入对应的 `ulRestrictToDevice`，避免聚合动作把一只手的按钮与另一只手的射线混用。两侧使用同一动作集合和对称默认绑定。绑定生成脚本 `scripts/generate-bindings.ps1` 保持映射对称，静态校验比较两侧的来源、参数和姿态，Quest 的 X/A、Y/B 做语义配对。

每帧分别采样两只手；`HandSelection` 保持单一系统鼠标的控制权。当前手有扳机、右键或抓取按住时锁定，包括最后的释放帧；空闲时另一只手的新按键或摇杆意图可接管。换手释放原鼠标状态并清空防抖/触摸/抓取偏移，只对观察到的全新按下重新武装，既保留换手的首次点击，也不把早已按住的键变成新点击。无按键意图时两只手都瞄准不会反复切换。

两侧实际握持按钮统一绑定 `/actions/global/in/grip`，删除旧摇杆 toggle 与 desktop grab 动作，以免跨动作集优先级让显示后无法读取握持快捷键。每手分别提交 global 和 desktop 动作集，并设置 `ulRestrictedToDevice`；仅在该手命中可见界面时同时提高两者优先级，其他情况为 0。姿态在 `UpdateActionState` 前以当前时间采样，命中与随后交互使用同一姿态快照；抓取时先更新跟随位置再判断命中。即使隐藏也保留普通优先级的姿态采样，不反复禁用整个 desktop 集合。Index 使用 `force_input=force` 的 button 映射及 0.65/0.6 滞回阈值，参照 [Valve Moondust 的握持压力点击绑定](https://github.com/ValveSoftware/Moondust/blob/master/bindings_knuckles.json)。实际握力和逐手运行时覆盖仍需设备验证。

`GripShortcut` 读取左右可空的按下状态，自行检测新按下，不依赖聚合 bChanged。第一次单手按下最多等待 120ms；另一只手在窗内按下则形成一轮双手握持，期间禁止抓取/鼠标手势，否则进入单手抓取。两轮必须都存在左右新按下、轮间两手完全释放，第二轮配对完成时间距第一轮最多 350ms；触发后消费按住状态直到释放。单手拖屏期间另一手动作不会形成快捷手势。第二轮未配对的按住不会在超时后转成意外拖屏；无效输入、Dashboard/安全桌面、头部姿态失效或超过 500ms 的采样中断会取消手势。主循环隐藏桌面时仍采样全局握持，触发显隐不会重置消费状态。单手断连时另一手的普通抓取仍可使用。

交互计算与控制器姿态使用 OpenVR `TrackingUniverseStanding`。屏幕居中于局部 XY 平面，正 Z 朝向用户，控制器沿 aim pose 的负 Z 发射射线。HUD 渲染则把相同世界姿态转换到本帧头显局部坐标，交给 SteamVR 跟踪设备变换。

普通呼出使用 `headTransform × localScreenTransform`，保留 roll。`HudAttachment` 开启时保存 `inverse(head) × screen` 的完整变换，之后用 `head × savedOffset` 计算命中表面的世界姿态，保留用户原有侧向偏移、距离和屏幕旋转。每帧只采样一次头显姿态，切换、重新定位、手柄路由与绘制共用这份快照。关闭 HUD 保留当前世界姿态；与房间固定互斥。HUD 显隐不重新居中，追踪暂失保留偏移，追踪空间重置重新建立放置位置。

HUD 下桌面、操作栏及命中它们的圆环使用 `SetOverlayTransformTrackedDeviceRelative(Hmd, relativePose)` 渲染，让合成器随头显更新，不只依赖 CPU 循环刷新世界坐标。退出 HUD 后同一帧切回 `SetOverlayTransformAbsolute`；独立键盘始终使用自己的世界坐标。HUD 抓取期间不自动关模式，而是随着拖动和摇杆调整更新头显相对变换，释放后继续跟随新位置。HUD 开关与原先 Ctrl+Alt+H 共用操作入口。

射线先转换到屏幕局部坐标，再求 Z=0 交点。拒绝背面、平行、身后和屏幕范围外的交点。得到的 UV 原点位于左上角，映射到实际显示器像素，再按 Windows 虚拟桌面的边界转换为 0–65535 的绝对鼠标坐标；支持负原点。

抓取开始时保存 `inverse(hand) × screen`，拖动过程中使用 `hand × savedOffset` 更新完整姿态。隐藏、追踪丢失等状态会释放鼠标按键，重新进入屏幕后必须先松开再按下，防止已经扣着扳机时意外点击。

抓取期间复用 `/actions/desktop/in/scroll` 的 vector2：X 改变物理宽度，Y 改变已保存偏移的局部 Z，正 Y 使 Z 更负，从而沿控制器指向推远。两轴独立死区并按时间累计，单次时间步最多 50ms；保留全部旋转和侧向抓取偏移。非抓取状态只使用 Y 产生滚轮输入。抓取期间、输入失效或生命周期重置后，滚轮必须观察到摇杆两轴回中才重新启用，避免缩放/推拉动作泄漏为滚轮。

普通摇杆滚动在 20% 死区归一化后使用连续加速 `u * (1 + 2 * u²)`：小幅偏移保留精细控制，满幅为基础速度的三倍。`StickScroll` 按秒累计小数滚轮单位，换向、中立或输入不可用时清空残余；单次时间步限制 50ms，防止卡顿后补发大量滚动。该曲线只影响桌面滚轮，抓取尺寸和距离仍使用原线性轴。

宽度变化后，同一帧重新计算屏幕高度和操作栏位置；释放后不重新定位屏幕，下一次抓取从当前变换建立偏移。推拉发生时同步本次会话的重新定位距离，不写入持久屏幕配置。

## 触摸与防抖

射线像素先经过圆形死区，再对超出死区的位移执行指数平滑。死区内严格不移动；设置为 0 时完全旁路。隐藏、追踪丢失、模式切换和操作栏交互会清理滤波状态，避免恢复时沿过期位置移动。

触摸模式默认启用，短按在释放时发送一对左键事件。`WindowDragTarget.h` 仅在有效新按下时查询顶层窗口的 `WM_NCHITTEST`（最多等待 2ms），标题栏或可调整边框立即进入真实左键拖动；查询失败及普通内容使用点击/滚动/长按手势。内容的垂直位移须超过两倍阈值且占优才锁入滚动；其他未开始滚动的按住在 350ms 后起拖，轻微漂移不会永久禁用拖动。`TouchResult.cursor` 始终跟随当前点，`wheelTarget` 保存初始像素位置；起拖时先在原点按下，滚轮时临时移到目标再恢复。滚轮保留小数，方向可逆。拖动和滚动一旦确定便持续到松开或取消，取消、未知输入状态、拖动或滑动后不补发短按点击。鼠标模式仍支持按下拖拽。

操作栏是屏幕下方的独立 Overlay，复用桌面刚体变换，不占桌面像素。颜色纹理仅在状态或悬停按钮改变时重绘。固定按钮锁住桌面姿态、尺寸和重定位；键盘不受此锁影响。收起状态使用独立 84×88 的持久纹理，物理右边缘与展开时相同，射线只检测这块小按钮。原说明行已删除。布局改变时丢弃旧 UV，避免短暂把旧指针坐标映射到新面板。

两只手各用一块透明 40×40 指针纹理，左青右紫，扳机按下变黄。两个 `HandAim` 分别保存防抖历史，命中表面变更或丢失追踪时重置。指针放在命中面板前 2mm，并与实际按钮命中共用过滤后的 UV；普通移动仅更新变换，不重绘整张操作栏。真实 Windows 鼠标仍由 `HandSelection` 选定一只操作手。重叠的桌面和键盘按射线距离选择最近表面，避免穿透。

键盘是 `CreateOverlay` 普通叠加层，输入方式 None，复用双手射线与扳机，不调用 SteamVR 键盘/模态/焦点接口。手动或自动打开时由 `KeyboardSession::openFacing` 统一定位在当前头显视线下方约 28°，前向距离至少 1.2 米并随宽度增大，面板法线朝向眼睛，保留头部 roll。之后 `PanelPlacement` 保存独立姿态和宽度，抓取目标区分桌面与键盘，复用完整刚体变换和 `adjustGrab`。关闭再开召回当前视野偏下位置，临时隐藏恢复保留原位置；追踪空间重置则关闭并清除旧放置状态。绘制与命中共用按键矩形。Shift/Ctrl/Alt/Win 首次 down，再次 up，普通字符保留它们；Caps 为本地大小写开关。

`KeyboardSender` 跟踪实际成功发送的前缀，释放失败时保留待释放状态并在后续循环重试，完成清理前拒绝新的 down。`KeyboardExitState` 在发送前登记可能按住的键，发送后更新为确实仍按住的键；该对象比退出监视器、OpenVR 和输入对象存活更久。正常关闭、释放全部、隐藏、输入/追踪丢失都会释放；退出监视器在渲染卡死时将鼠标 up 和键盘 up 放进同一个清理批次。普通虚拟键交给 Windows 输入法；切换输入法为 Win+空格，中英文切换为单次 Shift（依赖系统输入法配置），两者暂时调整修饰键后恢复原状态。打开时记录前台窗口，除主动组合键后允许 750ms 的前台切换窗口外，外部焦点变化会关闭键盘。界面不保存输入文本。

操作栏与键盘由 GDI 绘制到 DIB，转为不透明 RGBA 后更新同一张 D3D11 纹理，通过 `SetOverlayTexture` 提交。悬停更新不再调用 `SetOverlayRaw`，也不隐藏/重建 Overlay，避免原始图片异步重新加载时旧图片消失。资源在 ClearOverlayTexture/DestroyOverlay 后才释放。参见 [Valve 对纹理上传的建议](https://github.com/ValveSoftware/openvr/wiki/IVROverlay%3A%3ASetOverlayRaw)。

`KeyboardPointers.h` 对两手分别保存悬停与扳机边沿，主循环直接传两手的最近表面命中，不再通过鼠标控制手筛选键盘输入。鼠标换手只重置鼠标/工具栏/抓取状态；键盘每手失去射线或动作时单独重新武装，隐藏、焦点变化和全局取消则重置两手。同帧共享修饰键先于字符输入，同类状态切换去重，两个普通字符按下仍分别发送；关闭/释放全部优先于另一手字符。画布只重绘高亮状态改变的按键，双手高亮保持同一 GPU 纹理。物理输入接管后的恢复按下按每手目标配对，另一只手键盘目标也可触发恢复。

## 捕获与性能

完整桌面纹理通过 GPU CopyResource 存到应用的 SRV，再用全屏三角形进行缩放，旧 DXGI 路径同时校正显示器旋转。Windows Graphics Capture 输出已是显示器正向，因此不重复旋转。输出纹理保持存活并提交给 OpenVR；正常渲染不把桌面像素读回 CPU。`--capture-test` / `--cursorless-capture-test` 为验证目的进行一次 staging readback 并输出校验和，不保存桌面图像。

VR 捕获会话在启动前设置并校验 `IsCursorCaptureEnabled(false)`，避免 DXGI 已把原生光标合入图像时仍出现第二个箭头。三帧池只在显示桌面时建立，轮询最多取三帧并保留最新帧到 GPU 拷贝/提交后；尺寸变化先重建帧池并舍弃旧尺寸帧。暂时失败隐藏旧纹理并每秒重试；不支持光标开关的旧 Windows 保留 DXGI 后备。会话和 WinRT apartment 可随显隐创建/销毁，激活工厂按本次 apartment 获取，避免全局缓存跨关闭 apartment 的悬空引用。

捕获上限与输入采样分开；隐藏时不持续渲染桌面。此版本仍复制完整帧，没有利用 dirty rect，后续可以测量 GPU 时间后优化。`scale>1` 仅插值采样，不是原生更高分辨率的桌面。

## 权限与兼容性

首版程序清单是 `asInvoker`。用户通过标准 Windows 提权入口运行时，输入进程可与管理员窗口处于相同完整性级别；普通模式受 UIPI 限制。生产版本可拆分经过身份验证的本地输入代理，并保持采集/渲染进程低权限；需要验证管道调用方和允许的命令，不应暴露任意高权限执行入口。

UIAccess 有签名和受信任安装位置等额外部署要求，不是给 manifest 填一个字段就能完成。当前没有实现 UIAccess，也不会改动 UAC。

## 下一步优先级

1. Quest + Steam Link 和 Quest + VD 分别验证动作绑定、屏幕纹理方向、点击精度和拖动释放；再验证 Index/Vive。
2. 增加 VR 内设置面板：画质预设、自定义帧率、显示器选择、姿态保存和快捷键设置。
3. 支持 Windows 原生光标形状、窗口捕获、HDR 和显示器热插拔；优化重新捕获和设备丢失后的重建。
4. 输入独立代理、签名安装；评估跨 GPU 纹理路径。
5. 使用真实串流环境测量 motion-to-pointer 延迟、GPU 占用和文字可读性，调整已实现的防抖参数，并评估锐化与性能策略。

OpenVR 头文件固定于 `0924064316de3effbcd1acf1e309182a2deb1c05`，自报 SDK 版本 2.15.6。其许可随 DLL 分发。输入优先级的限制以该头文件中 `VRActiveActionSet_t` 及 Overlay global priority 的注释为依据。

## Windows 通知读取与显示

通知使用可选的 Windows 11 外部位置身份包。开发包用 Windows 的 unsigned-package OID，注册时由系统 UAC 控制；不添加信任证书。普通启动只在已安装身份与当前 EXE 所在目录匹配时通过 IApplicationActivationManager 激活，子进程参数防止重复激活。未注册或激活失败回退普通桌面模式；管理员启动保留提升权限，当前不自动切换到普通权限的身份进程。应用单实例、SteamVR IdentifyApplication 和退出监视仍由实际运行进程处理。

`NotificationReader` 的 MTA 工作线程约每 500ms 请求一次 Windows 通知快照，异步操作等待可被停止事件打断；读取前后都检查权限。初始历史仅建立基线，以通知 ID 和创建时间去重。显隐状态切换清空队列，并按系统创建时间排除桌面显示期间到达但尚未轮询的消息；权限恢复也重新建立基线。队列最多四条，超过 15 秒的待显示通知丢弃。每条消息提取应用显示名及 ToastGeneric 文本，正文只在内存中流转。单条解析失败不影响其他消息。

弹窗为输入方式 None 的普通 Overlay，未加入手柄命中表面或优先级路由；宽 0.75m、位于头部前方 1.35m，显示 5 秒。桌面打开、Dashboard、安全桌面、追踪丢失或权限撤销时隐藏。不使用 SteamVR Dashboard/键盘接口，不注入按键。监听线程在主程序退出时停止，没有常驻通知伴随进程。Windows 通知中心只由测试命令删除其自身生成的测试消息，正常监听不会清除用户通知。

参考：[Windows 通知监听器](https://learn.microsoft.com/en-us/windows/apps/develop/notifications/app-notifications/notification-listener)、[外部位置应用身份](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/grant-identity-to-nonpackaged-apps)、[Windows 11 未签名开发包](https://learn.microsoft.com/en-us/windows/msix/package/unsigned-package)。正式分发需签名，当前包面向本地开发验证。
