# TeleRec 屏幕录像

基于 [mmozeiko/wcap](https://github.com/mmozeiko/wcap)（公共领域许可）的采集/编码模块构建的 Windows 屏幕录像工具，**新增了 wcap 没有的暂停/继续能力**：暂停期间不计入视频时长，恢复后输出无缝衔接。配合 Direct2D 自绘的现代深色界面与全局快捷键。

> Windows.Graphics.Capture 采集 → GPU 着色器缩放/YUV 转换 → Media Foundation 硬编 H264 → mp4

## 功能特性

- **录制模式**：全屏（鼠标所在显示器）/ 自定义区域（拖拽框选，回车或双击确认，Esc 取消）
- **暂停/继续**：时间戳偏移实现，暂停时间不进视频（实测：墙钟 17.3s、含 8s 暂停、视频 5s）
- **全局快捷键**（被占用时自动改用备用键 F9/F10/F11，界面显示实际生效组合）
  - `Ctrl+Alt+R` 开始 / 停止
  - `Ctrl+Alt+P` 暂停 / 继续（备用 `Ctrl+Alt+F10`）
  - `Ctrl+Alt+S` 停止并保存
- **录制设置**：帧率（跟随系统/60/30）、分辨率上限（原始/1080p/720p）、码率（8/16/25/40 Mbps）、是否录制鼠标指针
- **状态显示**：实时计时（排除暂停时间）、分辨率、实际帧率、文件大小、丢帧计数
- **录制指示**：区域录制时录制区外绘制黄色边框（暂停变橙色）；全屏录制时使用系统黄框（不会被录进画面）
- **其他**：设置持久化 `trec.ini`、输出到 `视频\TeleRec`（可自定义）、录制完成可在资源管理器中定位文件、录制期间阻止系统休眠与锁屏导致的意外挂起

## 系统要求

- Windows 10 1903（build 18362）及以上（Windows.Graphics.Capture API 的最低版本）
- 需要 GPU 驱动正常（硬编 H264）；不依赖管理员权限
- 当前版本仅录制视频，**不含声音**（后续可参考 wcap 的 WASAPI loopback 模块加回）

## 构建

### 依赖

- Visual Studio 2019/2022/2026（含 C++ 桌面开发工作负载，`cl.exe`、`fxc.exe`、`rc.exe`）
- 无任何第三方库，全部使用 Windows SDK

### 步骤

```bat
cd TeleRec
build.cmd
```

脚本会自动通过 `vswhere` 定位 Visual Studio 并进入 x64 开发环境。构建产物为单文件 `TeleRec.exe`（约 200KB）。

`build.cmd` 关键参数（已内置，无需手动设置）：

| 编译开关 | 作用 |
|---|---|
| `/std:c11` + `/experimental:c11atomics` | 核心采集模块 `tele_rec_core.c` 是 C11（沿用 wcap 的 C 风格 COM 头文件与 `_Atomic` 用法） |
| `/std:c++17` + `/EHsc` | UI 层 `tele_rec_ui.cpp` 是 C++17 |
| `/utf-8` | 源码含中文（宽字符串），必须指定，否则 GBK 代码页下编译失败 |
| `/GL /O1` + `/LTCG` | 链接时优化，产出体积小 |

链接库：`d2d1 dwrite dwmapi msimg32 shlwapi mfplat mfuuid mfreadwrite evr strmiids ksuser ole32 synchronization runtimeobject wmcodecdspuuid` 等。

### 着色器说明

GPU 缩放/YUV 转换使用的 HLSL 计算着色器来自 wcap，编译产物（`shaders/*.dcs` 压缩字节码 + 生成头文件）已随源码提交，运行时 `D3DDecompressShaders` 解压。**如需改动 `wcap_shaders.hlsl`，需用 fxc 重新编译**（参考 wcap 仓库的 build.cmd :fxc 段）。

## 架构

```
tele_rec_ui.cpp (C++17, ~1500行)          tele_rec_core.c (C11)
┌────────────────────────────┐            ┌──────────────────────────┐
│ Win32 消息循环 + 窗口          │            │ Core* 接口层                 │
│ Direct2D/DirectWrite 自绘 UI  │◀──调用────│  暂停时间戳偏移/计时/状态管理    │
│ 区域选择覆盖层 (GDI)            │            ├──────────────────────────┤
│ 快捷键/配置/输出路径             │            │ wcap 模块（公共领域）          │
└────────────────────────────┘            │  wcap_screen_capture.h WGC采集 │
                                          │  wcap_encoder.h      MF编码  │
                                          │  wcap_tex_resize.h   GPU缩放 │
                                          │  wcap_yuv_convert.h  YUV转换 │
                                          │  wcap_shaders.hlsl   HLSL   │
                                          └──────────────────────────┘
```

### 1. 采集层（wcap_screen_capture.h）

- 用 C 风格直接调用 WinRT 的 `Windows.Graphics.Capture`（不走 C++/WinRT 头，保持 C11 兼容）
- `IGraphicsCaptureItemInterop::CreateForMonitor` 创建采集项 → `Direct3D11CaptureFramePool`（双缓冲）→ `FrameArrived` 事件回调 `OnCaptureFrame`
- 帧回调在本线程（DispatcherQueue 绑定消息循环），回调中取出 D3D11 纹理交给编码器，Region 参数支持只采集显示器上的指定矩形
- 支持隐藏鼠标指针、关闭系统黄框（Win11+）

### 2. 编码层（wcap_encoder.h）

- Media Foundation `IMFSinkWriter`，H264 High Profile，NV12 输入，默认走硬件编码（`MFT_ENUM_FLAG_HARDWARE` + DXGI 适配器 LUID 绑定）
- 8 个 NV12 输出纹理轮转，`IMFTrackedSample` 回收复用；编码在 MF 后台线程进行，UI 不卡
- 帧时间戳 = `帧的系统相对时间 - 累计暂停时长`（见下）
- VBR 码率控制、GOP 4 秒、2 B 帧

### 3. 暂停/继续的实现（关键设计）

- 暂停：记录 QPC 起点 `gPauseStart`，帧回调中直接丢弃帧（不推进编码时间）
- 继续：`gPauseAccum += now - gPauseStart`，此后每帧送入编码器的时间戳为 `Frame->Time - gPauseAccum`
- 效果：暂停期间视频时长不增长，恢复后画面连续，无黑帧、无跳变
- `CoreElapsedMsec()`（界面计时）同样减去 `gPauseAccum`，与视频时长一致

### 4. UI 层（tele_rec_ui.cpp）

- **DIP 设备无关渲染**：`renderTarget->SetDpi(dpi)` 后所有布局尺寸按逻辑像素书写，D2D 自动换算，任意缩放比例（100%~200%+）排版一致；命中测试 `HitTest` 反向换算 `px / (dpi/96)`
- `WM_DPICHANGED`：按 `GetDpiForWindow` 重算窗口尺寸（不盲用系统建议值），重建渲染目标
- **懒初始化 D2D/DWrite**：锁屏/无桌面环境下初始化会挂起，延迟到首次绘制，进程在锁屏下仍稳定存活
- 界面元素每帧重建 `gItems` 列表（id + 矩形 + 状态），绘制与命中测试共用同一份几何数据，所见即所点
- 区域选择覆盖层：GDI 截屏 + 暗化混合（`AlphaBlend`），复用同一覆盖窗口在录制时切换为黄色边框（色键透明，边框画在录制区域外不进画面）

### 5. 录制指示与安全细节

- 区域模式：边框窗口覆盖 `区域外扩 3px`，色键 `RGB(255,0,255)` 透明，只留 2px 黄色边
- 全屏模式：`IGraphicsCaptureSession3::IsBorderRequired` 系统黄框（不会被录进视频）
- `SetThreadExecutionState(ES_DISPLAY_REQUIRED)` 阻止休眠；`WM_POWERBROADCAST` 拒绝挂起请求
- 采集源意外关闭（如显示器断开）→ 回调 NULL → 自动停止保存并提示

## 目录结构

```
TeleRec/
├── TeleRec.exe          # 构建产物（已提交，可直接使用）
├── build.cmd            # 一键构建脚本
├── tele_rec_ui.cpp      # UI 与交互（C++17 + D2D/DWrite）
├── tele_rec_core.c      # 采集/编码核心封装 + 暂停逻辑（C11）
├── trec_core.h          # 核心层接口
├── wcap_config.h        # 最小化配置结构（编码器所需字段）
├── wcap.h               # wcap 公共头（本地化）
├── wcap_screen_capture.h / wcap_encoder.h / wcap_tex_resize.h / wcap_yuv_convert.h
├── wcap_shaders.hlsl    # GPU 着色器源码（来自 wcap）
├── shaders/             # fxc 编译产物（.dcs + .h）
├── tele_rec.rc / tele1.ico
└── test_record.ps1      # 自动化流程测试（快捷键全流程 + 时长校验）
```

## 致谢

- [mmozeiko/wcap](https://github.com/mmozeiko/wcap) — 采集/编码/GPU 转换模块来自该项目，公共领域许可（见 LICENSE）
- TeleRec 新增部分（UI、暂停逻辑、区域选择交互等）同样以公共领域发布

## 已知限制

- 仅录制视频，不含系统/麦克风声音
- 无窗口捕获模式（仅全屏/区域）
- 区域录制边框为自绘（录进画面的是区域外黄框——即用户看到的指示框本身不包含在视频内）

> AI生成
