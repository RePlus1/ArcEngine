# SampleGame 项目制作教程

项目选择、模板及当前导出/诊断操作以 [入门](../../docs/guides/getting-started/GETTING_STARTED.md) 和 [导出与排错](../../docs/guides/exporting/EXPORT_AND_TROUBLESHOOTING.md) 为准；下文玩法制作步骤保留，历史格式值不应手工覆盖当前保存版本。

本教程按 SampleGame 的实际制作顺序，讲解怎样搭出一个“两关收集逃脱”游戏：先让角色移动，再加入墙壁、钥匙和巡逻敌人，最后完成菜单、切关、存档和 Windows 导出。每一步都给出要做什么、为什么这样做，以及怎样检查结果。

工程位置：`.\examples\SampleGame`。

可以打开现有工程对照阅读，也可以在另一个 可写目录新建练习项目。新项目会生成自己的资源与实体 UUID；本文中的 UUID 属于现有 SampleGame，复现时需要替换成自己项目的值。

## 第一步：确定游戏闭环和文件分工

先确定最小玩法：每关收集三把钥匙，收齐后走到出口；第一关出口进入第二关，第二关出口显示胜利。红色巡逻敌人会扣血，生命归零可以重试本关。游戏还需要开始菜单、暂停、保存和继续。

将这些职责分到以下文件：

| 文件 | 制作内容 |
| --- | --- |
| `Assets/Scenes/EscapeLevel1.arcscene` | 第一关布局、实体和组件 |
| `Assets/Scenes/EscapeLevel2.arcscene` | 第二关布局与参数差异 |
| `Assets/Scripts/EscapeController.lua` | 玩家移动、收集、生命、出口、UI 与存档 |
| `Assets/Scripts/EscapePatrol.lua` | 敌人往返巡逻 |
| `Settings/Input.json` | 输入动作和方向轴 |
| `Assets/Audio/Collision.wav`、`Pickup.wav` | 受伤与拾取音效 |
| `KeyEscape.arcproj` | 完整游戏的项目入口及启动场景 |

制作时先用纯色 Sprite 表示角色、钥匙和墙。当前玩法不依赖动画、Tilemap 或粒子模块，等基本闭环能通关后，再根据需要增加表现。

**检查结果：**能明确说出“什么条件切关、什么条件失败、失败后恢复什么”，再开始搭场景。

## 第二步：创建项目和第一关场景

### 2.1 建立项目目录

运行 `.\build\windows-vcpkg\bin\Debug\ArcEditor.exe`，在项目选择器中选择 **Create Project...**，将新项目保存到 可写练习目录，并输入项目名称。若已进入编辑器，可保存后关闭并重新启动以进入创建入口；**File → Switch Project...** 用于切换到已有项目。

对照现有样板时，直接打开：

`.\examples\SampleGame\KeyEscape.arcproj`

当前样板另外保留了 `SampleGame.arcproj`，它默认启动早期的 ScriptSample。两个入口共享同一项目根目录、UUID 和资源；完整游戏入口使用 KeyEscape.arcproj。

项目文件保存项目标识、相对资源路径和启动场景。`.arc` 由编辑器或游戏按需生成，用于数据库、缓存、恢复和存档，不是制作游戏时需要手工搭建的源资源目录。

### 2.2 新建并保存场景

1. 使用 **File → New Scene**。
2. 使用 **File → Save Scene As...**，保存到当前项目的 `Assets/Scenes/EscapeLevel1.arcscene`。
3. 在 Assets 中右键该场景，选择 **Set as Startup Scene**。
4. 后续每完成一个小步骤就 Ctrl+S 保存。

编辑器当前打开的场景决定 F5 时运行什么；Player 和导出包运行的是 `.arcproj` 指定的启动场景。制作时要分别确认这两个位置。

**检查结果：**Assets 能找到场景，重新打开项目后仍可打开该场景。

## 第三步：搭相机、玩家和关卡边界

在 Hierarchy 使用 **+ Entity** 创建实体，并将默认的 Entity 改为下文对应名称；在 Inspector 选择组件类型后点击 **Add Component**。Transform 默认存在。制作物理实体时，先全部放在场景根级。

### 3.1 设置相机

创建 Camera 实体，添加 Camera 组件：

| 属性 | 样板值 |
| --- | --- |
| Transform Position | `(0, 0)` |
| Orthographic Height | `10` |
| Primary | 开启 |
| Clear Color | `(0.025, 0.04, 0.075, 1)` |

相机决定世界坐标范围。这里的高度 10 是世界单位，后面的 UI 则使用独立的 1280×720 参考坐标。

### 3.2 创建玩家

创建 Escape Player，配置：

| 组件 | 关键属性 |
| --- | --- |
| Transform | Position `(-5.5, -2.2)`，Scale `(1, 1)` |
| Sprite | 无纹理，Tint `(1, 0.65, 0.2, 1)`，Size `(0.7, 0.7)`，Layer `3` |
| RigidBody2D | Type `2`（动态），Gravity Scale `0`，Fixed Rotation 开启，Bullet 开启 |
| BoxCollider2D | Size `(0.7, 0.7)`，Offset `(0, 0)`，Friction `0`，Restitution `0`，Trigger 关闭 |

Sprite 决定画出来多大，BoxCollider2D 决定碰撞范围；两者需要分别设置。Scale 暂时保持 1，便于直接对应尺寸。

### 3.3 创建墙壁

墙壁只需要 Transform、Sprite 和 BoxCollider2D。没有 RigidBody2D 的碰撞体按静态物体处理。

| 实体 | Position | Sprite 和 Collider 的 Size |
| --- | --- | --- |
| North Wall | `(0, 3.5)` | `(13.6, 0.4)` |
| South Wall | `(0, -3.5)` | `(13.6, 0.4)` |
| West Wall | `(-6.8, 0)` | `(0.4, 7)` |
| East Wall | `(6.8, 0)` | `(0.4, 7)` |
| Divider | `(0, -0.7)` | `(3, 0.35)` |

墙使用蓝色，Sprite Layer 为 1，Collider Trigger 关闭。

**检查结果：**Game 中能看到橙色玩家、蓝色边界和中央障碍。下一步接入移动后，玩家不能穿墙。

## 第四步：制作输入映射与玩家移动

### 4.1 定义动作和方向轴

在当前项目的 `Settings/Input.json` 中建立移动和暂停映射。下面是完整游戏所需的最小配置；现有 SampleGame 还有 Reset、Turn 等供其他演示使用的动作，不必删除它们。

```json
{
  "version": 1,
  "actions": {
    "MoveLeft": ["A", "Left"],
    "MoveRight": ["D", "Right"],
    "MoveUp": ["W", "Up"],
    "MoveDown": ["S", "Down"],
    "Pause": ["Escape"]
  },
  "axes": {
    "MoveX": {"negative": "MoveLeft", "positive": "MoveRight"},
    "MoveY": {"negative": "MoveDown", "positive": "MoveUp"}
  }
}
```

这样脚本读取 MoveX、MoveY，不必在玩法代码里写死 WASD。修改 JSON 后，Stop 并重新 Play 生效。

### 4.2 编写第一个控制器

用文本编辑器在当前项目的 `Assets/Scripts` 下创建 UTF-8 文件 `EscapeController.lua`。可以先写成这个能独立运行的最小版本：

```lua
return {
    parameters = {
        {name = 'speed', type = 'number', default = 4, min = 0.1, max = 12}
    },
    fixed_update = function(self)
        local x, y = Input.get_axis('MoveX'), Input.get_axis('MoveY')
        local n = math.sqrt(x*x + y*y)
        if n > 0 then x, y = x / n, y / n end
        Physics.set_velocity(x * params.speed, y * params.speed)
    end
}
```

保存后，编辑器扫描资源并生成 `.meta`。选中玩家，添加 Script 组件，将该脚本资源设为 Script，保持 Enabled 开启。

方向归一化让斜向速度与横向速度一致。移动写在 fixed_update 中，通过 Physics 设置速度，让物理系统处理碰撞；非物理演示使用 Transform.get_local_position() 取副本、修改所需轴，再通过 Transform.set_local_position() 提交。

后续步骤是在同一个脚本中扩展辅助函数和回调。Lua 文件最终只返回一个模块表，不要把每节代码作为另一个 `return {...}` 直接追加到文件末尾。完整实现可随时对照 [EscapeController.lua](Assets/Scripts/EscapeController.lua)。

**检查结果：**F5 后点击 Game，WASD/方向键能移动，松开停止，斜向不加速，玩家不能穿过墙。

## 第五步：制作钥匙拾取与出口解锁

### 5.1 放置三个钥匙和出口

| 实体 | Position | Sprite/Collider Size | 外观 |
| --- | --- | --- | --- |
| Key 1 | `(-4, -2.2)` | `(0.45, 0.45)` | 绿色，Layer 1 |
| Key 2 | `(0, 2.2)` | `(0.45, 0.45)` | 绿色，Layer 1 |
| Key 3 | `(4, -2.2)` | `(0.45, 0.45)` | 绿色，Layer 1 |
| Exit | `(5.7, 2.2)` | `(0.8, 1.1)` | 初始紫色，Layer 1 |

四个实体都添加 BoxCollider2D，开启 Trigger，不需要添加 RigidBody2D。它们与动态玩家重叠时发送触发事件，而不会挡住玩家。

### 5.2 区分实体 UUID 和资源 UUID

本样板用实体 UUID 识别三把钥匙、敌人和出口。保存场景后，可以从 `.arcscene` 中的 `entity UUID "名称"` 行找到它们。资源 UUID 则来自场景、脚本或音频文件旁的 `.meta`。

| 引用 | 应使用哪种 UUID |
| --- | --- |
| 判断碰到了哪把钥匙 | 钥匙实体的 UUID |
| 给钥匙改变颜色/透明度 | 钥匙实体的 UUID |
| Script 组件绑定脚本 | Lua 资源的 UUID |
| Audio.play | 音频资源的 UUID |
| Scene.load | 场景资源的 UUID |

现有样板中 Key 1～3 的实体 UUID 分别以 `000000000003`、`000000000004`、`000000000005` 结尾，完整值在场景文件和控制器中一致。新建工程时应记录自己的值，不能用现有样板的 UUID 指向新建实体。

### 5.3 保存收集状态

在 on_create 中初始化 `self.keys = {false, false, false}`。在脚本顶部定义当前场景三把钥匙的 UUID 列表 `keys`。

拾取回调的核心是：

```lua
on_trigger_enter = function(self, other)
    if self.state ~= 'playing' then return end
    for i, id in ipairs(keys) do
        if other == id and not self.keys[i] then
            self.keys[i] = true
            paint(self)
        end
    end
end
```

这里的 self.state 在下一步加入状态管理。制作此处的临时验证版时，可先在 on_create 中设为 playing。

`paint(self)` 按收集状态修改表现，摘录如下：

```lua
for i, id in ipairs(keys) do
    Scene.set_sprite_tint(id, 0.25, 0.95, 0.5, self.keys[i] and 0 or 1)
end
```

拾取后透明度变成 0，碰撞体仍存在；`not self.keys[i]` 防止重复收集。这样读档时只需恢复布尔值并重画，不必重新创建已销毁的实体。

为出口维护 `self.exit`：进入出口触发器设为 true，离开设为 false。在 update 中同时检查“正在游戏、位于出口、钥匙数量为 3”，再执行过关。出口的颜色也由 paint 根据数量更新。

**检查结果：**每把钥匙只计数一次并隐藏；没收齐时出口无效，收齐后出口变蓝，离出口较远时不会提前过关。

## 第六步：加入巡逻敌人、生命与失败重试

### 6.1 配置敌人实体

创建 Red Patrol：Position `(-3, 0)`，红色 Sprite Size `(0.8, 0.8)`、Layer 2，Collider 尺寸相同并开启 Trigger。

添加 RigidBody2D，Type 设为 `1`（运动学）、Gravity Scale 为 0、Fixed Rotation 开启。敌人由脚本设置速度沿路线移动，玩家与它重叠产生受伤事件。

### 6.2 编写巡逻脚本

创建 `Assets/Scripts/EscapePatrol.lua`，绑定到敌人的 Script 组件：

```lua
return {
    parameters = {
        {name = 'speed', type = 'number', default = 1.8, min = 0.1, max = 8},
        {name = 'left', type = 'number', default = -3, min = -6, max = 0},
        {name = 'right', type = 'number', default = 3, min = 0.1, max = 6}
    },
    on_create = function(self) self.direction = 1 end,
    fixed_update = function(self)
        local x = Transform.get_local_position().x
        if x >= params.right then self.direction = -1 end
        if x <= params.left then self.direction = 1 end
        Physics.set_velocity(self.direction * params.speed, 0)
    end
}
```

左右边界决定方向，speed 决定速度。Inspector 中的参数覆盖可以让同一个脚本在两关使用不同速度。

### 6.3 在玩家控制器中处理伤害

1. 初始化生命为 3、免疫倒计时为 0。
2. 进入敌人触发区时记录 `self.enemy = true`，退出时设为 false。
3. update 每帧减少免疫倒计时。
4. 若仍接触敌人且免疫结束，生命减 1，免疫重置为 1.2 秒。
5. 生命归零时进入 dead 状态、速度归零，并暂停游戏。

除了监听进入事件，还要维护“是否持续接触”的状态，否则玩家站在敌人身上只会受到一次伤害。

完整样板用 `fresh(level)` 生成本关新进度，再由 `apply(self, data)` 统一恢复生命、起点、钥匙显示、速度和暂停状态。Retry 复用这条恢复路径，避免只恢复生命却漏掉钥匙和位置。

**检查结果：**敌人来回巡逻；接触会扣血，短时间内不会连续归零；持续接触最终失败，重试后恢复本关起点与三点生命。

## 第七步：先建立状态机，再制作 UI

将玩家控制器的流程整理为状态：

| 状态 | 如何进入 | 玩家能做什么 |
| --- | --- | --- |
| menu | 初次进入、返回菜单 | 新游戏、继续、调音量 |
| playing | 新游戏、恢复进度、继续运行 | 移动、收集、进出口 |
| paused | Escape 或 HUD 暂停按钮 | 继续、保存、读取、菜单、调音量 |
| loading | 已提交跨关请求 | 等待新场景接管 |
| dead | 生命归零 | 重试本关、返回菜单 |
| won | 第二关完成 | 新游戏、返回菜单 |

初次进入时设置 `self.state = 'menu'` 并调用 `Game.pause(true)`。点击 New Game 时初始化数据、设为 playing，并 `Game.pause(false)`。

UI 写在 `on_ui` 中。Game.pause 后 UI 仍会运行，固定更新、普通玩法更新和物理暂停，因此暂停菜单仍能响应操作。

下面是菜单按钮的写法，需放在 on_ui 内；`new_game` 是控制器提前定义的初始化辅助函数：

```lua
UI.panel(200, 95, 880, 550)
UI.label('KEY ESCAPE', 360, 140, 5)
if UI.button('start', 'NEW GAME', 430, 280, 420, 52) then
    new_game(self)
end
```

界面参考坐标为 1280×720。button 的第一个参数是唯一 ID，第二个才是显示文字；同一帧内按钮 ID 不能重复。当前内置字形支持 ASCII，所以样板按钮使用英文。

接着按 state 绘制对应内容：menu 绘制开始和继续；playing 绘制钥匙、HP、时间与暂停按钮；paused 绘制操作菜单；dead 和 won 绘制各自结算。

Escape 查询 `Input.was_action_pressed('Pause')`，在 playing 与 paused 之间切换，同时更新 Game.pause。编辑器 F6 是另一层调试暂停，F7 单步不会绕过游戏自己的暂停状态。

**检查结果：**菜单期间敌人不移动；开始后移动；暂停时角色、巡逻和计时冻结，菜单按钮仍可点击；失败与胜利不会误显示同一套按钮。

## 第八步：制作第二关并接通场景切换

### 8.1 从第一关派生布局

在第一关停止运行后，用 **Save Scene As...** 保存为 `EscapeLevel2.arcscene`，再修改第二关内容。

保存同一文档为另一个场景可以保留实体 UUID，适合本样板通过同一组 UUID 识别两关中的钥匙、敌人和出口。两个场景本身仍是不同资源，必须有不同的 `.meta` UUID。

本样板的第二关差异：

| 内容 | 第一关 | 第二关 |
| --- | --- | --- |
| 玩家脚本参数 level | `1` | `2` |
| 敌人 speed | `1.8` | `2.7` |
| Divider Position | `(0, -0.7)` | `(-1.5, 0.7)` |
| 新增 Second Divider | 无 | Position `(2, -0.7)`，Size `(2, 0.35)` |

钥匙、出口和玩家起点保持一致。障碍和巡逻速度变化让第二关更难，同时复用控制器逻辑。

### 8.2 声明场景资源参数

EscapeController 的完整参数中有 first_scene 和 second_scene，类型为 asset、asset_type 为 Scene。绑定自己项目的两个场景资源 UUID；新工程还要修改 Lua 中声明的默认引用，确保它们也指向本项目有效资源。

切关使用：

```lua
Scene.load(params.second_scene)
```

请求在帧末完成，调用返回 true 表示请求被接受，不等于已完成加载。新场景会建立新的 Lua 实例，旧场景的 self 和协程不会自动延续。

### 8.3 为新场景传递进度

完整样板的 `change(self, data)` 按以下顺序处理：

1. 若目标就是当前关，直接 apply 数据。
2. 否则将数据写入 escape-transfer 槽位，并标记 active。
3. 请求加载目标场景，当前状态进入 loading。
4. 新场景 on_create 读取传递数据，校验目标关卡并消费 active 标记。
5. apply 数据，恢复界面与运行状态。

当前实现用项目内的传递槽位跨越两个 Lua VM。若下个 on_ui 仍在旧实例中看到 loading，说明切关没有提交成功，控制器恢复可操作的暂停菜单，显示加载失败。

第一关完成时使用第二关的新起点、三点生命和空钥匙列表，保留累计时间；第二关完成时设为 won，暂停并显示最终结算。

**检查结果：**第一关出口进入第二关，新关卡钥匙重新可见；第二关完成显示 YOU ESCAPED；Stop 后仍回到编辑器最初打开的文档。

## 第九步：接入音效

将音频源文件放入当前项目的 Assets/Audio，等待扫描生成资源元数据。现有样板的两个 PCM WAV 是为工程生成的短音效，不需要额外音频素材包。

从对应 `.meta` 读取音频资源 UUID，在拾取和受伤时调用：

```lua
Audio.play(key_sound, self.volume * 0.6)
Audio.play(hit_sound, self.volume * 0.6)
```

这里 key_sound、hit_sound 是脚本中保存的音频资源 UUID。声音通过项目资源解析，不是直接传磁盘文件名。

将音量限定为 0～1。样板音量设置影响后续播放的提示音；没有在每帧重新播放音效。设备在第一次播放时初始化，失败时检查 Console 或 Player 日志。

**检查结果：**每把钥匙只播放一次拾取音效；伤害音效与免疫间隔一致；把音量调到 0 后后续提示音静音。

## 第十步：制作保存、读取和继续游戏

### 10.1 明确保存的数据

游戏存档要保存“恢复玩法所需的状态”，而不是只保存玩家坐标。本样板的进度包含：

| 字段 | 内容 |
| --- | --- |
| schema | 游戏自己的存档版本，当前为 1 |
| level | 当前关卡，1 或 2 |
| hp、elapsed | 生命与累计时间 |
| x、y | 玩家位置 |
| k1、k2、k3 | 三把钥匙是否已收集 |
| won | 是否已完成最终胜利 |

Save 接口接受标量键值，因此钥匙状态展开成 k1、k2、k3，不直接传嵌套 Lua 表。

### 10.2 把保存和恢复集中起来

完整实现的关键辅助函数：

| 函数 | 职责 |
| --- | --- |
| fresh(level) | 生成某关的全新进度 |
| snapshot(self) | 从当前玩家和脚本状态采集数据 |
| valid(data) | 校验版本、类型、范围及胜利条件 |
| persist(self, data) | 写入 escape-progress，并反馈保存结果 |
| apply(self, data) | 恢复数据、位置、速度、钥匙显示和暂停状态 |
| continue_game(self) | 读取、校验，再按关卡决定直接恢复还是切关 |

保存和读取的接口形式：

```lua
local ok, err = Save.write('escape-progress', data)
local data, err = Save.load('escape-progress')
```

先检查返回值，再向玩家显示成功或失败。读取必须先 valid，之后才能 apply 或 change；不要读出任何表就直接覆盖当前状态。

坐标校验要容纳玩家贴墙时的实际位置，不能只覆盖起点和钥匙位置。当前样板允许 x 在 -6.4～6.4、y 在 -3.1～3.1 内，并检查生命、时间、关卡和布尔字段。修改地图尺寸时也应同步调整这部分规则。

### 10.3 决定何时保存

- 暂停菜单 Save：保存当前中间进度。
- 第一关进入第二关：保存新关卡起始检查点。
- 死亡与最终胜利：保存相应结算状态。
- 改变音量：单独写入 escape-settings。
- 点击 New Game：明确开始并保存新进度。

源工程运行后，文件位于项目根目录的 `.arc/Saves`；导出后位于包内 `project/.arc/Saves`。缓存、数据库和游戏进度不是同一类数据，不能为了清缓存而一并删除存档。

**检查结果：**保存后 Stop/Play，再 Continue，恢复正确关卡、位置、HP 和已隐藏的钥匙；关闭 Player 后重开也能继续；无效存档只报错，不被 Continue 覆盖。

## 第十一步：通过中间样板逐项定位问题

SampleGame 保留了制作过程中的中间成果。完整游戏某一部分出问题时，可以先打开对应场景，缩小排查范围。

| 中间成果 | 验证内容 | 对应制作阶段 |
| --- | --- | --- |
| ScriptSample / PlayerController / Motion | 输入、参数、模块、任务、热重载和诊断 | 脚本与输入原型 |
| PhysicsAudioSample / PhysicsController | 固定步长移动、墙、触发器、音频 | 物理与声音接入 |
| SceneFlowA、SceneFlowB / SceneFlow | 帧末切关、旧状态清理、Prefab.spawn | 场景生命周期 |
| UiSaveSample / UiSaveController | 菜单、暂停、保存与重建后继续 | UI 与存档原型 |
| EscapeLevel1、EscapeLevel2 | 所有能力组合后的完整闭环 | 最终样板 |

Prefab 功能在 SceneFlow 中单独验证。当前完整 Key Escape 的两关实体已经保存在场景里，并没有在游戏开始时通过 Prefab.spawn 创建巡逻敌人；不要把两种制作方式混为一谈。

需要复用实体子树时，可选中实体使用 **File → Save Selection as Prefab...**；Assets 双击编辑，右键 **Instantiate Prefab** 加入普通场景。现有实例是独立快照，源 Prefab 修改不会自动同步到它们。

**检查结果：**中间样板能各自运行；完整游戏的问题可以归到输入、物理、场景、UI 或存档中的某一层。

## 第十二步：完成编辑器、Player 与导出验收

### 12.1 编辑器内检查

按下面顺序检查，不要只验证“画面能打开”：

1. 新游戏能走完第一关和第二关。
2. 少一把钥匙时出口不切关。
3. 敌人能往返、扣血，死亡后可重试本关。
4. 暂停冻结玩家、敌人和计时，菜单仍响应。
5. 读档后视觉与数据一致，收过的钥匙不会重新计数。
6. 切关之后 Stop，恢复原编辑场景和起点。
7. Ctrl+S 保存的编辑修改重开后仍存在。

运行状态不会由 Stop 写回编辑场景，但 Save.write 写入的进度会保留。调试快捷键：F5 开始，F6 编辑器暂停，F7 单步，Shift+F5 停止。

### 12.2 独立 Player 检查

使用当前项目的 `.arcproj` 启动开发版 Player，确认启动的是项目指定的场景。完整游戏入口为 KeyEscape.arcproj；编辑器当前选中第二关不会自动改变 Player 的启动场景。

独立 Player 不创建终端。运行失败时查看 exe 旁的 `Logs/Player.log`，日志保留最新一次运行内容。

### 12.3 导出完整目录

1. 打开 KeyEscape.arcproj，确认启动场景为 EscapeLevel1。
2. Stop，保存场景和脚本。
3. 使用 **File → Export Windows Game...**。
4. 选择 现有可写父目录，如 `.\build\windows-vcpkg\exports`。
5. 导出器创建新的唯一目录；运行其中的 ArcPlayer.exe。
6. 将整个包复制到另一个含中文或空格的 可写目录，再测试通关和保存。

导出使用现有 windows-vcpkg 中的 Release x64 Player，不自动安装依赖或编译第三方。若运行时版本不匹配，应在原构建目录中增量构建，不必另建构建目录。

包中应有 Player、所需 DLL、shader、project/Assets、输入配置及相对启动配置。不能只复制 exe。源码缓存、编辑器设置和已有进度不进入新包；运行后会生成自己的日志和存档。

`export-manifest.json` 记录静态文件哈希，`ThirdPartyNotices` 保存依赖许可说明。旧导出是制作时的快照，之后修改源码不会自动更新它；再次导出应使用新目录。

**最终检查结果：**完整包从开始菜单可以玩到最终胜利，关闭重开能继续，从其他目录启动也能找到资源和 shader。

## 对照阅读：完整实现入口

以下链接均相对于本教程所在的 SampleGame 目录：

- [完整游戏入口](KeyEscape.arcproj)
- [第一关场景](Assets/Scenes/EscapeLevel1.arcscene)
- [第二关场景](Assets/Scenes/EscapeLevel2.arcscene)
- [完整玩家与游戏流程控制器](Assets/Scripts/EscapeController.lua)
- [巡逻敌人脚本](Assets/Scripts/EscapePatrol.lua)
- [输入映射](Settings/Input.json)
- [Lua API 与参数契约](../../docs/reference/lua/SCRIPTING.md)
