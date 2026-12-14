# 《酒鬼女神的酒诡》通用 VR 版 0.6.3

**简体中文** · [English](README.en.md)

[下载 Windows x64 完整版](https://github.com/dhies23/PukeVR/releases/download/v0.6.3/PukeVR-0.6.3-Universal-VR.zip) · [发布说明和 SHA-256 校验文件](https://github.com/dhies23/PukeVR/releases/tag/v0.6.3)

这是非官方 PC VR 模组，需要另行安装游戏本体。请下载上方完整版，GitHub 自动生成的 Source code 压缩包仅用于开发。

Windows x64 PC VR。完整解压到新的可写目录，连接头显和控制器，启动已设为 OpenXR 运行时的 SteamVR，再运行 PukeVR.exe。Quest 需要先连接电脑，不能在头显内独立安装。不要和旧版同时运行。无需虚拟 Xbox 手柄或 ViGEmBus。

## 0.6.3 输入修复

切换菜单和场景时，按住的十字键需要松开再按。十字键与右摇杆同时选方向时，十字键优先，摇杆回中后再响应。Steam Frame 输入更新期间短暂读不到完整状态时，最多沿用 50 毫秒内的完整采样。已失效的按钮、摇杆与扳机数据会被忽略。

## 0.6.1 输入修复

切换界面时，中途推着的摇杆会等回中后再响应，避免误选或转头。快速反向拨动可以直接切换方向。菜单中尚未发出的重复按键会在进入场景时取消。恢复焦点时，原来按住的控制键需松开再按，其他按键照常可用。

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
- 已在本机 SteamVR 验证五组绑定提交，模拟覆盖输入、摇杆切换和射线。尚未逐台连接设备进入游戏验证。运行时接受建议不代表已连接设备。其他型号取决于运行时提供的兼容布局。

## 开发与测试

使用 Windows x64、VS 2022 C++ Build Tools、Windows SDK 和 Python 3.10。将环境变量 XRI 指向包含 openxr/openxr.h 的目录。以下命令在仓库根目录的 PowerShell 中执行。

```powershell
python -m pip install -r requirements.txt pyinstaller
New-Item -ItemType Directory -Force build,vendor
.\source\build_board.bat
.\source\build_frame_probe.bat
.\source\build_game_look.bat
.\source\build_universal_test.bat
.\source\build_check_profiles.bat
.\build\test_universal.exe
python test_direct.py
python build_apps.py
```

重新打包需要将上方发布的原始 ZIP 放到 vendor 目录中，保留原文件名。运行 `python package.py` 将重新编译的启动器、输入程序和渲染模块与原包中的 OpenXR 加载器、注入工具、UI 模块、背景及第三方许可合并到 release 目录。打包脚本会核对原包的 SHA-256。运行 `check_registry.py` 时需要另备 Khronos OpenXR 注册表文件 `build/xr.xml`。


计划后续更新内容


0  多游戏版本兼容 


1  拆分游戏ui  各自拆分摆到合理位置  部分ui可以被vr 控制器触发


2  vr控制器显示为与主角类似的动漫风 礼服 白手套手


3  过场动画部分改用全屏第一视角  去掉边框  比如厕所出来以后上楼梯  蜡烛走廊   文本插图过场则为剧院式悬浮屏

   
以下为期望内容更新  因为工程量目前评估最大 因为涉及游戏美术替换 且需要添加新美术资源 与创作

4  3d模型的梵醺儿 同时部分动作实现和部分表情差分。（倒是目前已经看到一些社区制作的3d模型或者对应mod了  考虑以此入手合并  或者做兼容以及需求跳转下载[就是vr模组默认不含3d模型mod  需要从另外作者下载 这样]）
  
5 3d 粉色酒杯 与4几乎差不多  甚至其实预想还能让3d梵醺儿可以真正拿起酒杯

6 实体卡牌  可被通过vr手拿起而相当于确认

7



