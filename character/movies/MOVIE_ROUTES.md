# 梵醺儿动作路由与实机复测

适用游戏 1.0.2，Steam 构建 27430232。这是对本机原始资源的静态核对和实机测试步骤，不是打包清单或头显实测报告。游戏按事件选动作，不会顺序播放一整段 Blender 演示。

## 如何触发

1. 优先用普通第 1 级、非终局回合。梵醺儿当轮实际结算的酒度合计达到 4 时走 `Drink.Strong`，否则走 `Drink.Weak`。判定使用游戏计算效果后的合计，不是累计醉意、单个杯子的标号或玩家选择的杯数。
2. 双方当轮合计**分别**低于 4 才走 `Result.Weak`（前后两层翻页动画，称为 Flipbook）。任意一方达到 4 即走 `Result.Strong`（视频）。所以梵醺儿喝弱酒、玩家喝强酒，也可以看到视频结果。测试时分别覆盖这三种组合。特殊结局另走 `Final*`。
3. 另测普通第 2、3 级：敬酒与饮酒的选择表中，角色的 `AlcoholCurrent` 为 0 至 26 时用 A，27 起用 B。结果会重新选分支，例如第 3 级强结果在 27 至 40 用 B，41 起用 C。不要把结果分支锁定到敬酒分支。
4. 可复测探索中的陪饮事件。按 `CS_Search_BarDrink`，先隐藏探索角色子关卡，持杯等玩家选杯，再敬酒；约 1.8 秒后走强饮，等待视频结束再等 0.6 秒，到强结果首帧切到计分板，约 2.8 秒后淡出并恢复探索角色。这组时间是该事件的脚本，不能套用到所有对局。剧情第 1 至 3 级该事件通常用 A，剧情第 4 级用 C。

## 媒体对照

下表省略标签前缀 `Bacchus.Anim.Fam.MainGame.`、文件前缀 `T_FAM_` 和扩展名 `.mp4`。括号内为原片帧数，视频均为 2560 × 1440、24 fps。A、B、C 是互斥分支。

| 标签 | A | B | C |
| --- | --- | --- | --- |
| Cheers | CHEERS_A_TYPEA (24) | CHEERS_A_TYPEB (31) | CHEERS_A_TYPEC_01 (31) |
| Drink.Weak | DRINK_A_TYPEA_01 (79) | DRINK_B_TYPEA_01 (63) | DRINK_A_TYPEC_01 (84) |
| Drink.Strong | DRINK_A_TYPEA_02 (86) | DRINK_B_TYPEA_02 (70) | DRINK_A_TYPEC_02 (104) |
| Result.Strong | RESULT_A_TYPEA_02 (13) | RESULT_A_TYPEB_02 (13) | RESULT_A_TYPEC (23) |
| Result.Weak | Result_A_01 翻页 | Result_B_01 翻页 | Result_C_01 翻页 |
| Suggest | SUGGEST_A_TYPEA (14) | SUGGEST_A_TYPEB (14) | SUGGEST_A_TYPEC (14) |
| Suggest.Yes | YES_A_TYPEA (8) | YES_A_TYPEB (8) | YES_A_TYPEC (8) |

- `Cheers.1frame` 是 `CHEERS_A_TYPEA_Still`，实际 6 帧，强制不循环。普通 A 敬酒可重新打开媒体。弱 A 的 `_NoVoice` 与有声分支共用视频，声音由原脚本控制；弱 A 在 1.8 秒、强 A 在 2.2 秒、弱 B 与强 B 在 2.6 秒触发反应台词。
- `Bow` 用 `BOW_A` (34)，`Shuffle` 用 `SHUFFLE_A_TYPEB` (23)，`Win.A` 用翻页，`Win.B` 用 `WIN_A_TYPEB` (12，循环)。不要把 `WIN_A_TYPEB` 用于两种胜利。
- `FinalCheers`、`FinalDrink`、`FinalResult` 分别使用 `CHEERS_A_TYPEC_02`、`DRINK_A_TYPEC_02`、`STANDBY_A_TYPEC_07`。强结果的特殊分支也可用 `Idle_C_07`，弱结果的特殊分支可用 `Idle_C_02` 翻页。
- 强结果 A、B、C 视频和待机视频通常循环，直到下一事件；不能把喝酒、酒液减少、放杯烘进每轮循环。普通敬酒和饮酒采用原数据资产的播放器默认值。原字段 `MediaPlayerOptions.Loop` 的 0 为默认，1 为启用，2 为禁用。

## 路径与待机

游戏以 `PUKEY_GODDESS_SHOT_TRICK/Content/Bacchus/Movie/Fam/` 为视频根目录。`FileMediaSource` 的 `./` 从 `Content/` 起算，不是从启动器起算。以实际 MP4 路径为准，不能把子目录压平。

- 例：`STANDBY_A_TYPEA_20261014/T_FAM_STANDBY_A_TYPEA_01/T_FAM_STANDBY_A_TYPEA_01.mp4`。A 待机从 01 到 15、CLOSE、MABATAKI 均为此三级结构。特别注意 `T_FAM_STANDBY_A_TYPEA_CLOSED/T_FAM_STANDBY_A_TYPEA_CLOSE.mp4` 的父目录多一个 D。
- `Idle.*` 的 01 至 15 顺序是 Default、Smile、Grin、Yami.Smile、Happy、EyesClosed、Surprised、Sad、Serious、Yami.Serious、LookAway、Shy、Tears、Comical.RoundEyes、Comical.SquintEyes。Blink 对应 MABATAKI。上述各 48 帧。CLOSE 只有 2 帧，不等同于 EyesClosed。
- 54 个原始视频源中，唯一文件名与同名媒体资产不一致的是 `T_FAM_STANDBY_A_TYPEB_01.uexp`，其路径为 `./Bacchus/Movie/Fam/T_FAM_STANDBY_A_TYPEB.mp4`，没有 `_01`。该片 24 帧，另一段 `_02` 是 12 帧。

## 画面验收

- 停留在选杯界面，检查姿势保持、杯中有酒；选杯后检查敬酒到饮酒换片时手腕与杯口位置、喝下时液面逐渐降低、放杯后空杯不重新变满。
- 计分时观察三轮以上短循环，检查头、肩、表情与衣服回弹是否跳变，两眼是否看到相同帧；确认计分结束能回到待机。双方都弱时应能看到原翻页，不应叠两个人或黑屏。
- 切入提议、确认，随后回到探索，检查视频层和探索模型不会同时显示。保留出错前后的关卡、累计醉意、双方本轮实际酒度、是否终局以及左右眼截图，便于区分选错分支和素材问题。

## 核对依据

相对用户提供的 `B:\ vr mod nicode`：

- `_102_legacy/PUKEY_GODDESS_SHOT_TRICK/Content/Bacchus/Gameplay/Character/Fam/Anim/CT_MovieSource_Fam_V3.{uasset,uexp}`：主选择表与 9 个子表，核对标签、等级、醉意和数据资产引用。
- 同一 `Bacchus/Movie/Fam` 的媒体源 `.uexp` 与 `_102_pak` 下面的 MP4：核对实际相对路径；`analysis/dataassets/famanimation_flat.jsonl`：核对 MediaSource、FlipbookFront/Back 和循环字段。
- `analysis/blueprint_pseudo` 下 `GA_MainGameState_Cheer.uasset.pseudo.txt` 第 430 至 446 行对应强弱判据；同目录树 `BP_BT0000.uasset.pseudo.txt` 第 3 至 72 行对应探索显隐、翻页切换和 `OnPlayNewMovie` 切换播放器。预加载并不代表已显示。
- `analysis/scripts/CS_Search_BarDrink.txt`、`CS_Search_BarDrink_DrinkVoice.txt` 与 `CS_FamAnim_Drink_*.txt`：事件次序和语音等待时间。
