# 《酒鬼女神的酒诡》非官方 PC VR 模组

**简体中文** · [English](README.en.md)

[下载 0.6.5.8 完整版](https://github.com/dhies23/PUKEY-GODDESS-SHOT-TRICK-VR-MOD/releases/download/0.6.5.8/PukeVR-0.6.5.8-Universal-VR.7z) · [发布说明与 SHA-256](https://github.com/dhies23/PUKEY-GODDESS-SHOT-TRICK-VR-MOD/releases/tag/0.6.5.8)

把《酒鬼女神的酒诡》的 PC 版变成真正能玩的 VR：双眼立体画面、悬浮在 3D 空间里的界面、白手套射线与指尖触碰，以及片头片尾的影院模式。

非官方模组，需要自备并单独安装游戏本体。请使用上方的完整包，GitHub 自动生成的 Source code 压缩包仅用于开发。

Windows x64 PC VR，支持 Steam Frame、Valve Index、Quest Touch、HTC Vive Wand、Windows MR 与 Khronos Simple 通用布局。连接头显与控制器，启动已设为 OpenXR 运行时的 SteamVR，再运行 PukeVR.exe。Quest 需要先串流到电脑，不能在头显内独立安装。不要和旧版同时运行，无需虚拟 Xbox 手柄或 ViGEmBus。

## 0.6.5.8 主要更新

1. **兼容游戏本体 1.0.2** — 启动器自动识别 1.0.2.3104（Steam 构建 27430232）与旧构建 27263398，遇到未知版本会停止 VR 启动。1.0.2 的菜单自动改用 Windows 窗口采集，忽略旧版实验开关 `uipipe_override.txt`。可在 `log/pukevr.log` 中搜索 `[compat]` 确认实际加载的版本。
2. **新增 VR 手臂（占位符版本）** — 双手手臂模块跟随控制器姿态，向下传给渲染层，为后续美术风格细化预留接口。当前造型、配色与材质仍是临时实现，不是最终美术。
3. **UI 面板分层** — 界面不再整块贴在眼前：面板按游戏自身的裁切区域拆成多层，分别悬浮在 3D 空间的不同深度，更接近 VR 原生的观影与操作手感。跨区绘制、淡入淡出、面板换位时自动合并并取消旧位置的待处理触碰与射线点击，避免误点。
4. **部分 UI 按钮加入 VR 射线交互，以及部分触碰交互** — 远处按钮用控制器射线选中，出现绿色四角标记后扣扳机或按 A；近处可直接用食指触碰，绿点表示接近可点击控件。目前只覆盖部分界面，完整交互是 0.7 的主要工作。
5. **头显内画面更清晰** — 启动时按实际采集尺寸和 OpenXR 推荐值选择每眼输出，例如 3840×2160 采集、每眼推荐 1808×1808 时按 1920×2160 逐像素输出。放大采样限制在本眼范围内，避免左右眼边缘串色，文字与 UI 明显更锐利。窗口菜单面板最高保留 3840×2160。
6. **若干问题修复** — 射线目标过期时按确认键不再触发默认选项；旧触碰不再挡住新的射线点击；面板消失、头部姿态过期或进入影院时暂停面板点击；启动失败最多重试一次，启动中退出会取消后续步骤。

## 功能一览

- **双眼立体渲染**：OpenXR 立体投影，SteamVR 运行时下自动选择最合适的输入布局。
- **3D 空间悬浮界面**：菜单、台词、状态页、手牌按裁切区域分层浮动，不再贴脸。
- **白手套双手**：修身白布短手套配白衬衫袖口与黑色礼服袖，跟随两只控制器；远处射线、近处指尖触碰。
- **选酒射线**：食指指向酒杯，浅蓝指示线变绿表示游戏已选中；扳机或 A 确认，摇杆与十字键仍可选杯。
- **影院模式**：片头、独立漫画与剧情插画、结局与片尾自动进入影院；回到对局或局内角色动画时立即恢复立体视角。
- **桌面镜像**：3D 场景中显示器自动显示左眼单画面，影院显示完整单眼画幅，菜单保留原始宽度。
- **右摇杆直接导航**：主菜单与普通场景都无需按住握把，摇杆回中后才会切换方向或转头。
- **六种控制器布局**：Steam Frame、Valve Index、Quest Touch、HTC Vive Wand、Microsoft Motion、Khronos Simple。

## 快速开始

1. 关闭旧版 PukeVR，把压缩包**完整解压**到新的可写目录，不要在压缩包里直接运行。
2. 连接头显与控制器到电脑。Quest 必须先串流，一体机内无法独立运行。
3. 启动 SteamVR 并把它设为当前 OpenXR 运行时，运行 `PukeVR.exe`，选择游戏目录，然后点「启动游戏」。

## 对应按键

|设备|确认及返回|附加操作|
|---|---|---|
|Steam Frame|右 A / B|十字键或右摇杆选方向，X / Y 和左右肩键发 Q / E，View 返回，Menu 设置|
|Valve Index|右 A / B|左 A / B 发 Q / E，握把按压力触发|
|Quest Touch|右 A / B|左 X / Y 发 Q / E，左菜单键发 O|
|HTC Vive Wand|右握把确认，右菜单返回|触摸左右触控板代替摇杆，左菜单发 O|
|Microsoft Motion|右握把确认，右菜单返回|左右摇杆，左菜单发 O|
|Khronos Simple|Select 点击或互动，Menu 返回|只有基本操作，无摇杆移动和转向|

两手扳机可互动，使用扳机时优先用该手射线。场景内 A 或扳机对应空格。默认左握把返回，右握把回车。摇杆按下分别对应 Esc 和回车。`frame.ini` 中 X/Y 也适用于 Index 左 A/B，LeftGrip、RightGrip 为握把，L3、R3 为摇杆按下，`[ui]` 为菜单四向。支持字母、ENTER、ESC、SPACE，留空可关闭，改完重启。

SteamVR 下自动检查左右手的控制器类型。接入 Steam Frame 时自动启用专属按键，不需要创建文件。切换设备时已按住的按钮需松开再按，摇杆回中后恢复。混用不同类型或没有可用的 Frame 数据时使用 OpenXR 通用输入。

## 直接拨右摇杆

- 主菜单直接拨右摇杆选方向，松回中间再拨可继续选择。右 A 确认，扳机切回射线并点击。没有 A 键时可用右握把确认。
- 普通场景直接拨右摇杆转向和俯仰。左摇杆移动。
- 游戏在前台显示系统光标，或辅助程序识别到选杯界面时，右摇杆自动用于方向选择。退出选择后摇杆先回中，再拨动才转头。
- 选杯检测依赖游戏版本，隐藏光标的自绘界面可能无法识别，此时可用键盘方向键。若需固定使用方向选择，可在启动器旁创建空文件 `right_stick_nav`，删除后恢复自动判断。

## 已知问题

1. **三选项阶段选「与醺儿喝一杯」**：Steam Frame 下较难选中目标。可先用左控制器十字键重置视角，再用射线选择。其他设备可在 VR 菜单里找到游戏窗口，用手柄射线在游戏窗口里瞄准酒杯点击。
2. **部分互动点不出现提示**：VR 相机与游戏真实相机存在偏差，靠近互动点后用右摇杆微微转动视角，通常就能选中。
3. **UI 射线与触碰尚未完善**：目前只覆盖部分界面，符合预期，0.7 版本集中修复。
4. **主界面场景面板偏近**：建议暂时先用按键交互。
5. **暂不支持 Steam Frame 一体机模式**：必须通过电脑串流游玩。

## 路线图

- **0.7**：完善 UI 射线与触碰交互，调整主界面面板距离，修复选杯命中问题。
- 拆分游戏 UI，各自摆到合理位置，让更多界面可以被 VR 控制器直接触发。
- 过场动画改用全屏第一视角（去掉边框），文本插图过场改为剧院式悬浮屏。
- VR 手臂美术细化：与角色一致的礼服、白衬衫袖口与白手套手臂。
- 多游戏版本兼容。
- 远期（需要额外美术资源，工程量最大）：3D 角色模型与粉色酒杯、可被手拿起的实体卡牌。

## 构建与测试

使用 Windows x64、VS 2022 C++ Build Tools、Windows SDK 和 Python 3.10。将环境变量 `XRI` 指向包含 `openxr/openxr.h` 的目录。以下命令在仓库根目录的 PowerShell 中执行。

```powershell
python -m pip install -r requirements.txt pyinstaller
New-Item -ItemType Directory -Force build,vendor
.\source\build_board.bat
.\source\build_frame_probe.bat
.\source\build_game_look.bat
.\source\build_universal_test.bat
.\source\build_check_profiles.bat
.\source\build_delivery_test.bat
.\source\test_spatial.bat
.\source\test_quality.bat
.\source\test_touch.bat
.\build\test_universal.exe
python test_direct.py
python test_glasses.py
python test_desktop.py
python build_apps.py
python package.py
```

重新打包需要把基础发布包 `PukeVR-0.6.3-Universal-VR.zip`（[PukeVR v0.6.3 发布页](https://github.com/dhies23/PukeVR/releases/tag/v0.6.3)）放到 `vendor` 目录并保留原文件名。`build_apps.py` 重新打包启动器与输入程序，`package.py` 核对原包 SHA-256 后，把重新编译的启动器、输入程序、手臂模块与渲染模块，与原包中的 OpenXR 加载器、注入工具、UI 模块、背景及第三方许可合并到 `release` 目录，并生成 `MANIFEST.json` 与 `.sha256`。运行 `check_registry.py` 时需要另备 Khronos OpenXR 注册表文件 `build/xr.xml`。

本机验证范围：游戏进程只读观察、模拟输入、投影和 Direct3D 离屏绘制；尚未在实体头显中完整通关。日志可查 `log/pukevr.log` 的 `[board]`、`[cinema]`、`[compat]`、`[glass]`，`log/xr_present.log` 的 `[quality]`，以及 `out/boot_present.txt` 的 `[hands]`、`[ctrl]`。

## 免责声明

这是玩家自制的非官方模组，与游戏开发商、发行商无关，未获其授权或背书。模组不包含游戏本体，也不分发游戏美术与音频资源，使用前请自行购买正版游戏。因使用本模组产生的存档、账号或设备问题由使用者自行承担。
