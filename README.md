# 《酒鬼女神的酒诡》通用 VR 版 0.7.3.2 ResourceVR

**简体中文** · [English](README.en.md)

[开发构建所用的 0.6.3 基础包](https://github.com/dhies23/PukeVR/releases/download/v0.6.3/PukeVR-0.6.3-Universal-VR.zip) · [发布说明和 SHA-256 校验文件](https://github.com/dhies23/PukeVR/releases/tag/v0.6.3)

这是非官方 PC VR 模组，需要另行安装游戏本体。请使用本地打包的 0.7.3.2 ResourceVR 完整版，GitHub 自动生成的 Source code 压缩包仅用于开发。

Windows x64 PC VR。完整解压到新的可写目录，连接头显和控制器，启动已设为 OpenXR 运行时的 SteamVR，再运行 PukeVR.exe。Quest 需要先连接电脑，不能在头显内独立安装。不要和旧版同时运行。无需虚拟 Xbox 手柄或 ViGEmBus。

## 对局操作

- 选牌：用任一手的射线指向牌面，粉色角标会跟随牌的倾斜方向。停留约 65 毫秒会尝试让游戏预选，不会出牌。扣扳机或按右 A 确认，也可直接用伸直的食指轻按。再次按之前收回约 5 厘米。能否使用或弃掉这张牌仍由游戏决定。
- 「对决」「查看状态」：瞄准对应文字区域后确认，或直接触碰。「对决」使用选牌页独立的右手控件，「查看状态」使用原生打开按钮。状态页打开后不会穿透到背后的牌。
- 「更改」「就是它了」：等手形出现再触碰或瞄准确认。从侧面滑入时停约 55 毫秒。模组根据左右两侧的焦点切换到目标再确认一次。「更改」可能消耗筹码。切页或失焦时请松手后重新瞄准。
- 移动和旋转：小白条只在对局与选牌面板下方出现。用射线指向或伸手靠近，变粉后按住同一只手的扳机。移动手柄调整位置和距离，左右转动或抬压手腕调整朝向，松手固定。左右约 70 度、俯仰约 40 度，保持水平。拖动时白条变为酒红色带白芯，暂停按钮及选杯。启动器的「重摆面板」同时恢复位置和朝向。
- 选杯：把射线移出按钮区域。游戏反馈有效命中时，粉色射线出现白芯，末端菱形放大并亮起。端点不表示杯子的实际深度；杯身高亮由游戏控制。保持对准，扣扳机或按右 A 确认。轻扣另一只手的扳机可换手。使用摇杆后回中约 0.6 秒，轻扣扳机恢复射线。
- 排查：`log/pukevr.log` 的 `[cards]`、`[choice]` 是控件编号和坐标；`log/xr_present.log` 的 `[touch]`、`[drag]` 是触碰与拖动；`log/pukevr_pad.log` 的 `touch` / `ray` 后跟 `card`、`duel`、`status` 或 `choice` 是输入记录。`sent=True` 只表示已发送输入，不表示游戏已执行。

## 白手套和礼服袖

在 art 目录中，Gloves.png 是 Blender 渲染图，tailored.png 和 grip.png 是模组着色器的离屏测试图。打开 Tailcoat.blend 可以检查展示姿势和隐藏的原始网格。Blender 后台运行 tailor.py 会重新生成工程、展示图和 tailored_mesh.inc。更新模型后，将导出文件放入 source 再运行构建。

沿用 ResourceVR 0.7.1 的交互修复。手套、袖口和袖扣使用 Blender 导出的模型，双眼独立投影。根据游戏手动画配色绘制黑色外轮廓、掌纹、指节褶线和两档明暗。模型已编入渲染程序，游玩时无需安装 Blender。

## 选杯和触碰

本版本基于 0.6.5.8，支持 Steam 构建 27430232 和 27263398。请整包运行，启动器、渲染程序和输入助手须属于同一版。

- 选杯时由游戏线程报告可选状态、输入模式和选中编号。射线按食指伸直方向瞄准，扣扳机时保持方向，摇杆模式保留原游戏确认。目标过期或切换后需重新瞄准。
- 近处用任一手的食指轻按已识别按钮，收回约 5 厘米再按。远处用射线对准按钮后扣扳机。弹窗出现时按当前页面判断可交互区域，影院和角色演出期间暂停选杯。
- 双手根据控制器姿态显示。没有手指追踪时使用扳机和握把估算动作。手套未使用游戏场景深度，可能遮在场景物体前方。离屏测试不覆盖实体头显内的完整对局。

## 直接拨右摇杆

- 主菜单直接拨右摇杆选方向，松回中间再拨可继续选择。右 A 确认，扳机切回射线并点击。没有 A 键时可用右握把确认。
- 普通场景直接拨右摇杆转向和俯仰。左摇杆移动。
- 游戏在前台显示系统光标，或辅助程序识别到选杯界面时，右摇杆自动用于方向选择。退出选择后摇杆先回中，再拨动才转头。无须按住握把或其他键。
- 选杯检测依赖游戏版本，隐藏光标的自绘界面可能无法识别。此时可用键盘方向键。若需固定使用方向选择，可在启动器旁创建空文件 right_stick_nav，删除后恢复自动判断。固定选择期间无法用右摇杆转头。

## 对应按键

|设备|确认及返回|附加操作|
|---|---|---|
|Steam Frame|右 A / B|十字键或右摇杆选方向，X / Y 和左右肩键发 Q / E，View 返回，Menu 设置|
|Valve Index|右 A / B|左 A / B 发 Q / E，握把按压力触发|
|Quest Touch|右 A / B|左 X / Y 发 Q / E，左菜单键发 O|
|HTC Vive Wand|右握把确认，右菜单返回|触摸左右触控板代替摇杆，左菜单发 O|
|Microsoft Motion|右握把确认，右菜单返回|左右摇杆，左菜单发 O|
|Khronos Simple|Select 点击或互动，Menu 返回|只有基本操作，无摇杆移动和转向|

两手扳机可互动，使用扳机时优先用该手射线。场景内 A 或扳机对应空格。默认左握把返回，右握把回车。摇杆按下分别对应 Esc 和回车。frame.ini 中 X/Y 也适用于 Index 左 A/B，LeftGrip、RightGrip 为握把，L3、R3 为摇杆按下，[ui] 为菜单四向。支持字母、ENTER、ESC、SPACE，留空可关闭，改完重启。

SteamVR 下自动检查左右手的控制器类型。接入 Steam Frame 时自动启用专属按键，不需要创建文件。实体十字键优先于同时拨动的右摇杆。切换设备时已按住的按钮需松开再按，摇杆回中后恢复。混用不同类型或没有可用的 Frame 数据时使用 OpenXR 通用输入。

运行 test_frame.bat 可单独观察 Steam Frame 手柄 30 秒。启动游戏后可查 log/frame.log，route=Steam Frame 表示识别到专属手柄，active=fffff 表示 20 项动作均已激活。pressed 显示当前按下的键。

## 检测与限制

- test_controls.bat 在本地模拟 Steam Frame 和五种 OpenXR 布局，不读取真实手柄。check_openxr.bat 将绑定提交给当前 OpenXR 运行时，按 Index、Touch、Vive、Motion、Simple 顺序显示结果，0 表示接受建议。
- 游戏启动后可在 out/boot_present.txt 中搜索 [ctrl] profile 查看实际匹配。log/pukevr_pad.log 记录键盘和选杯辅助状态。

## 开发与测试

使用 Windows x64、VS 2022 C++ Build Tools、Windows SDK 和 Python 3.10。将环境变量 XRI 指向包含 openxr/openxr.h 的目录。以下命令在仓库根目录的 PowerShell 中执行。

```powershell
python -m pip install -r requirements.txt pyinstaller
New-Item -ItemType Directory -Force build,vendor
python verify.py
```

重新打包需要将上方发布的原始 ZIP 放到 vendor 目录中，保留原文件名。运行 `python package.py` 将重新编译的启动器、输入程序和渲染模块与原包中的 OpenXR 加载器、注入工具、UI 模块、背景及第三方许可合并到 release 目录。打包脚本会核对原包的 SHA-256。运行 `check_registry.py` 时需要另备 Khronos OpenXR 注册表文件 `build/xr.xml`。
