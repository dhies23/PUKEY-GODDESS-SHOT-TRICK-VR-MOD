# 梵醺儿 · 探索互动与对局动作 0.8.4

![Blender 姿势预览](preview.png)

左边是探索站姿。右边按从左到右、从上到下的顺序，分别是待机、惊讶、眼神放松、闭眼笑、松手后的余韵和再次触碰的单眼眨眼。图为 Blender 使用角色包动画图回放的姿势渲染，不是头显截图。

## 怎么试

1. 完整解压，先关闭游戏和其他 VR 启动器。启动 SteamVR，运行 PukeVR.exe。启动器顶部有两个独立复选框：「探索 3D 女主（可摸头、击掌）」和「对局 3D 女主（动作视频）」。勾选后点「启动游戏」，下次启动游戏生效；也可在游戏内设置页修改（模组根目录 `vr_settings.ini` 的 `[VR]` 下 `Explore3D` 和 `Match3D`，值为整数 0/1）。启动器里应出现「梵醺儿 3D已挂载。」。无须安装 Blender 或手动复制到游戏目录。
2. 在梵醺儿本来就会出现的自由探索场景，走到她正面。靠近时她会俯身。直接用白手套的指尖或掌心触碰发顶或刘海上方。不扣扳机，不需要射线。注意身边的家具，避免超出安全区。
3. 初次触碰会先睁大眼，停留约三分之一秒后低头闭眼笑。触碰时她会随左右手歪头，伴随手臂和尾巴的动作。松手约 0.64 秒后表情还原。移开手再在约两秒内触碰一次，她会先眨一边眼；换手再试，眨眼的方向也会变。
4. 击掌时面对她，距离约 65 厘米。将手掌举到你右侧、她脸旁略低的位置，等约 0.7 秒她抬起手，再轻轻碰一下掌心。哪只手靠近都可以，无需挥打。持续贴住只触发一次。退开或改摸头，她会放下手。
5. 进入普通对局，在选杯时观察持杯，然后检查敬酒、喝下、液面下降、放杯和计分循环。双方当轮酒度都低于 4 时沿用原版翻页。任一方达到 4，可在普通非终局回合检查结果视频。再返回探索检查姿势复位。

![击掌姿势回放](salute.png)

[击掌正面与侧面同步回放](salute.mp4) · [两组举杯、饮酒、计分示例](match.mp4)

上图用导出动作的回放数据在 Blender 渲染。探索角色使用实时三维部件，击掌按玩家手柄信号切换 34 个抬手及回弹姿势。对局由原媒体播放器按事件选片，使用 Blender 预渲染的模型动作，不能绕到角色背面。保留原脚本、配音时机和原视频音轨。片头、终局专用演出、C 分支举杯和饮酒、钥匙与夸张动作等未覆盖的内容沿用原片。38 项实际替换见 ../fam/manifest.json 的 movies，原版分支规则见[对局触发说明](movies/MOVIE_ROUTES.md)。

## 运行与恢复

- **资源分工与独立开关**：探索 3D 女主使用 `fam/PukeVR_Fam_084_P.ucas` 与 `PukeVR_Fam_084_P.utoc`（IoStore 资源），开启后可在自由探索中摸头、击掌；对局 3D 女主使用 `fam/PukeVR_Fam_084_P.pak`（38 段对局动作视频）。仅开探索时，启动器把 `fam/PukeVR_Fam_084_P.empty.pak`（UnrealPak 生成的 0 文件空壳包）安装为 `PukeVR_Fam_084_P.pak`，满足 UE 挂载 IoStore 时需要同名 pak 的条件；仅开对局时只安装视频 `.pak`，不安装 `.ucas/.utoc`；两个都开时安装原三件包；两个都关时不安装角色/对局资源。`vr_settings.ini` 缺少某个键时，该键按旧版 `fam/disabled` 规则回退；旧版一键开关仍可用，新复选框写入两个键并保留其他字段，与 Windows `GetPrivateProfileIntW` / `WritePrivateProfileStringW` 兼容。
- 角色仅适配 Steam 27430232，还会核对游戏索引与所启用资源（以及仅探索时占位包）的 SHA-256。若文件缺失、版本不同、目录不可写或检测到同名模组，启动器会提示原因并跳过本次角色挂载。旧构建 27263398 保留基础 VR，未知版本不启动 VR。
- 游戏运行期间，当前组合所需的 PukeVR_Fam_084_P.* 资源和会话记录暂存在游戏 Content/Paks/~mods。游戏退出后启动器清理自己的文件，不替换原版归档。若异常中断，请先退出游戏，再从同一启动器启动以回收可验证的残留；会话记录按上次实际安装的文件逐个核对，因此切换组合后也能先回收旧组合。遇见用户更换过的文件时不会自动移除。旧版停用方法仍兼容：退出后在启动器旁的 fam 目录下建立空文件 disabled（无扩展名），移除该文件恢复（`vr_settings.ini` 中已显式写入的键优先）。
- 在启动器目录执行 .\PukeVR.exe --check-paths，只检查路径和兼容性，不启动游戏。看 path_check.json 的 steam_build、fam_enabled、fam_compatible、fam_reason，以及独立开关状态 explore3d_enabled、match3d_enabled。启动记录见 out/boot_timeline.txt。
- log/pukevr.log 里 [fam] exploration pack=1 view=1 表示找到角色文件和有效视点。[fam] gesture=1、2、3 分别是左手、右手、双手摸头信号，4 对应抬手，12 对应击掌。feedback=1、2 表示左手或右手反馈。这些日志只记录发送端。实机出现异常时，保留当次日志、触碰方向、画面和发生时间。
- 接触按场景锚点和头部近似体积计算，并非逐个发丝的物理碰撞。手套沿用 VR 叠加绘制，可能在物体前显示。未进行头显内的实际游戏验收。

## 本地重建

基于用户提供的 Fam3D V4-008 工程。主体、服装、头发、尾巴使用 ALF 提供的 denmone.blend；面部和眼睛使用 CB 一号机提供的压缩包内 PMX，模型署名「梵·醺儿 / Fan Xun Er by Kinsama」。表情节奏和轮廓参考本机游戏素材中 STANDBY_A_TYPEA 的待机、张嘴惊讶、半闭眼、笑眼画面。复用原工程的探索角色替换与转身逻辑，新增 VR 近身姿势、摸头表情和双手信号。仅供本机私用，未附原始模型、游戏原包或第三方构建工具，未取得公开再分发授权。

仅在开发副本里重建。将用户原工程的整个「梵醺儿模型文件」文件夹置于 character 下，与 Fam3D 同级。使用 Python 3.12 x64 与 Blender 5.3；在 character 目录执行下列命令。PUKEVR_RETOC_DIR 指向本机已有 retoc.exe 与 oo2core_9_win64.dll 所在目录。若未自动发现 Steam 游戏，可用 FAM3D_GAME_ROOT 指定游戏安装目录。

~~~powershell
$env:PUKEVR_RETOC_DIR = 'B:\ vr mod nicode\tools\retoc'
python -m pip install -r Fam3D/requirements.txt
python Fam3D/build_solid.py --blender M:\blender5.3\blender.exe
python Fam3D/test_solid.py
python Fam3D/test_follow.py
python Fam3D/test_side.py
python Fam3D/test_pat.py
python Fam3D/test_salute.py
python Fam3D/test_sleeve.py M:\blender5.3\blender.exe
python Fam3D/preview.py M:\blender5.3\blender.exe
python Fam3D/preview.py M:\blender5.3\blender.exe --salute
python Fam3D/preview_salute.py
~~~

探索重建会生成 Fam3D/work 中的本地提取物和上级 fam 目录下的角色包。预览工程分别为 Fam3D/work/preview/poses.blend 和 Fam3D/work/salute/poses.blend。仅测试已有成品时，可给构建命令加 --extract-only 生成依赖。

重建对局视频需保留本机工作区中的「梵醺儿_局内动作习作」、对应游戏 1.0.2 的原始 Movie 目录和工程与原片对应表。另需 FFmpeg、ffprobe、NumPy 和 UE 5.8 UnrealPak。可用 PUKEVR_MOVIE_SOURCE 与 UNREALPAK 指定路径。在开发版本根目录运行以下命令。首次生成的探索包只有占位 pak，必须完成视频发布才能打包。再次单独重建探索模型会保留已验证的视频包。发布包还必须包含 `fam/PukeVR_Fam_084_P.empty.pak`（仅探索时使用的空壳占位包，SHA-256 记录在 `fam_session.SHELL_HASH`）；把它加入打包清单后重新打包，否则仅开探索时会安全拒绝挂载。

~~~powershell
& 'M:\blender5.3\blender.exe' -b --factory-startup --disable-autoexec --python-exit-code 1 -P character/movies/render.py --
python -X utf8 character/movies/encode.py
python -X utf8 character/movies/encode.py --publish
python -X utf8 character/movies/preview_match.py
python -X utf8 verify.py debug native gpu movies offline_apps dist
~~~
