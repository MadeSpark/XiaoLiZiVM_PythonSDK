# XiaoLiZiVM_PythonSDK

小栗子虚拟机 Python 插件 SDK —— 让你用 **Python 3.14t (Win32, free-threaded)** 编写小栗子框架插件，支持外部依赖（Pillow、requests 等），无需 C++ 开发经验。

> 字段与参数命名统一遵循 [`../SDK字段命名规范.md`](../SDK字段命名规范.md)（QQ 号一律 `*_uin`，群名片一律 `card`）。
> 运行时为 **CPython 3.14.8 自由线程构建（PEP 703，`cp314t`，32 位）**，`sys._is_gil_enabled()` 为 `False`。详见[「运行时：Python 3.14t」](#运行时python-314t)与[「自由线程（并发）」](#自由线程并发)章节。
> 另有**可选的内嵌浏览器（webui）**：`xlz_webui.py` 让插件在框架窗口里挂真浏览器，
> 详见[「内嵌浏览器（webui，可选）」](#内嵌浏览器webui可选)章节。

---

## 目录结构

```
XiaoLiZiVM_PythonSDK/
├── Releases/                   # ★ 成品区（自动生成，可直接分发的作者工具包）
│   ├── README.md               #   包说明（自动生成）
│   ├── AI编写插件提示词.md       #   给 AI 的提示词（路径已改写为包内相对路径）
│   ├── template/               #   插件模板：整目录复制一份改名就是一个可直接打包的插件
│   │   ├── plugin_main.py      #     插件主逻辑（要改的就是它）
│   │   ├── xlz_sdk.py          #     桥接层（别改）
│   │   ├── xlz_constants.py    #     事件/状态常量（别改）
│   │   └── xlz_webui.py        #     内嵌浏览器（可选，别改；运行时需 MbKit146.dll）
│   └── tools/                  #   打包地基
│       ├── XiaoLiZiVM_PythonCompat.dll   # C++ 空壳成品
│       └── pack_payload.py     #   打包工具
├── rebuild.bat                 # 一键重建：编译 + 部署 + 打包 + 校验 + 组装成品区
├── tools/
│   └── rebuild_all.py          # rebuild.bat 的实体脚本
├── PythonSDK/                  # Python 插件 SDK 核心
│   ├── plugin.cpp              # C++ 空壳 DLL（桥接层，无需修改）
│   ├── Demo_TemplatePlugin/    # 插件模板（从这里开始）
│   │   ├── plugin_main.py      # 插件主逻辑
│   │   ├── xlz_sdk.py          # SDK 桥接层（无需修改）
│   │   ├── xlz_constants.py    # 事件/状态常量（无需修改）
│   │   └── xlz_webui.py        # 内嵌浏览器窗口（可选，无需修改）
│   ├── Demo_外部依赖演示/       # 外部依赖（Pillow）使用示例
│   ├── Demo_关键词回复/         # 关键词回复示例
│   ├── Demo_人机验证/           # 人机验证示例
│   └── tools/
│       └── pack_payload.py     # 打包工具（Python -> DLL）
├── CppSDK/                     # C++ SDK（仅供参考，Python 插件无需使用）
│   └── README.md               # C++ API 完整说明
└── xlz_pyruntime/              # Python 运行时加载器（框架依赖，无需修改）
```

---

## 成品区 `Releases/`

**只想写插件、不想碰这个仓库？直接拿 `Releases/` 这一个目录就够了。**

它只放作者需要的东西 —— 空壳 DLL、打包工具、插件模板（`template/`，含作者必带的 `xlz_sdk.py` /
`xlz_constants.py` 与可选的 `xlz_webui.py`）、给 AI 的提示词、包说明 —— 里面的 C++ SDK 源码、Demo
集合、VS 工程文件、`bin\obj` 全都不带，所以**可以单独拷贝 / 压缩 / 发给别人**，不需要 Visual Studio，
也不需要编译。

包内按用途分三层，一眼能看出哪个要动、哪个别动：

| 位置 | 放什么 | 要动吗 |
|---|---|---|
| 根目录 | `README.md`（说明）、`AI编写插件提示词.md`（给 AI） | 只读 |
| `template/` | 插件模板：`plugin_main.py` + `xlz_sdk.py` + `xlz_constants.py` + `xlz_webui.py`（可选） | **整目录复制一份改名**（如 `MyPlugin/`），然后改 `plugin_main.py` |
| `tools/` | `XiaoLiZiVM_PythonCompat.dll`（C++ 空壳）+ `pack_payload.py`（打包工具） | 只当打包输入 / 命令行调用 |

> `xlz_sdk.py` 与 `xlz_constants.py` 必须与 `plugin_main.py` 同级，所以不要单独挑文件拷 ——
> 直接 `xcopy /E /I template MyPlugin`。`xlz_webui.py` 同理（不用内嵌浏览器就完全不用碰它）。
>
> 内嵌浏览器（webui）的运行时内核 `MbKit146.dll` **不在本成品包里** —— 它属于内核分发，
> 要不要随包发、发哪个版本由发布负责人决定；插件拿不到它只会让 webui 不可用，不会崩插件。

包内文件与「30 秒上手」步骤见 [`Releases/README.md`](Releases/README.md)。

> ⚠️ **`Releases/` 是纯生成物，不要手工往里放东西。**
> 每次跑 `rebuild.bat`（或 `rebuild.bat --releases-only`）都会**整体重建**它，
> 并且带一道闸：PE 导出表校验不通过时**拒绝生成**，避免把取不到新接口的坏 DLL 放进成品区。
> 因为它可从源码随时重建，已在 `.gitignore` 里忽略。

| 命令 | 作用 |
|---|---|
| `rebuild.bat` | 完整重建（含组装成品区） |
| `rebuild.bat --releases-only` | 只按当前 DLL 重新组装成品区 |
| `rebuild.bat --no-releases` | 重建但不动成品区 |

---

## 运行时：Python 3.14t

宿主 `小栗子虚拟机.exe` 是 **32 位（Win32）进程**，所以内嵌解释器固定为 32 位构建。

| 项 | 值 |
|---|---|
| 解释器 | **CPython 3.14.8 free-threading build（PEP 703）** |
| 平台 | **Win32 / x86（32 位）** |
| 运行时目录 | `main\corn\python\` |
| 主 DLL | `python314t.dll`（稳定 ABI 转发 DLL 为 `python3t.dll`，没有 `python3.dll`） |
| 标准库 | `Lib\`（不再使用 `python314.zip`，也没有 `._pth`） |
| 扩展模块 | `DLLs\*.cp314t-win32.pyd` |
| GIL | `sys._is_gil_enabled() == False` |
| 最低系统 | **Windows 10+**（3.14 的硬性要求） |

几个容易踩坑的差异：

- **第三方二进制扩展必须是 `cp314t`**：wheel 文件名形如 `pillow-13.0.0-cp314-cp314t-win32.whl`。
  GIL 版 3.14 的 `cp314-cp314-win32` 扩展**不能加载**；`abi3` 也**不行**（它依赖不存在的
  `python3.dll`）。`abi3t` 在 3.14.8t 下**未验证**（没有对应的扩展后缀/轮子标签），不要依赖；
  请按 `cp314t` 或纯 Python（`py3-none-any`）处理。
- **`sys.abiflags` 在 3.14t 里不存在**：需要扩展后缀时用
  `sysconfig.get_config_var("EXT_SUFFIX")`（值为 `.cp314t-win32.pyd`）或 `SOABI`
  （值为 `cp314t-win32`），不要自己拼 `cp314`。
- **3.12 / 3.13 删除的标准库模块不可用**：`distutils`、`imp`、`asynchat`、`asyncore`、
  `smtpd`（3.12 移除），`cgi`、`cgitb`、`pipes`、`telnetlib`、`2to3`/`lib2to3`（3.13 移除）。
  老插件迁移时先全局搜索这些 import。
- **自由线程不等于所有扩展都能并行**：纯 Python 代码可真正多线程并行；若某个 C 扩展在
  调用时重新启用 GIL，则该扩展执行期间仍会串行化。
- **32 位地址空间只有约 2 GB**：实测 3.14t 可分配的大块内存比 3.10.11 低约 38%（小对象约低
  10%）；重型依赖、大图/大模型先在真实宿主里压测，别假设和旧版一样宽裕。
- **不是隔离模式**：包内没有 `site-packages`，但 `Py_Initialize()` 后 `sys.prefix` 为空、
  `sys.executable` 指向宿主 exe；`%APPDATA%\Python\Python314t-32\site-packages`（若存在）和
  `PYTHON*` 环境变量仍会生效。需要隔离时不要依赖这些路径。
- **单线程不会更快**：3.14t 的多线程收益来自并行（本次 4 线程约 2.9x、8 线程约 4.4x），
  单线程与 3.10.11 基本持平甚至略慢；别把“自由线程”当成单线程提速。
- **运行时会在 `Lib\` 下写 `__pycache__`**：发布包本身干净；安装目录只读时每次启动会重新编译。
- **`main\corn\sqlite3.dll` 是旧版同名 DLL**：若宿主在插件 import 前已加载它，`import sqlite3`
  可能失败；这是旧版已有问题，不是 3.14t 引入。不要把旧 `sqlite3.dll` 放进 `python\` 或抢先加载。

---

## 快速开始

### 1. 复制模板

复制 `PythonSDK/Demo_TemplatePlugin/` 目录，重命名为你的插件名，例如 `MyPlugin/`。

> 只拿成品区 `Releases/` 写插件的，复制的是 `Releases/template/`（内容相同，复制后目录里就是三件套）。

### 2. 编辑 `plugin_main.py`

```python
from xlz_sdk import Bridge

api: Bridge = None

def apprun(ctx: dict) -> dict:
    """插件初始化，返回插件信息"""
    global api
    api = Bridge(ctx["dll_path"])
    api.output_log("[MyPlugin] 初始化成功")
    return {
        "app_name": "我的插件",
        "author": "作者名",
        "app_version": "1.0.0",
        "description": "插件描述",
        "permissions": ["输出日志", "发送群消息"],  # 按需申请
    }

def on_group_message(ev: dict) -> int:
    """
    收到群消息
    ev: {'my_uin': int, 'group_uin': int, 'sender_uin': int,
         'message': str, 'group_name': str, 'card': str}
    返回 0=继续传递, 1=拦截
    """
    if ev.get("message") == "测试":
        api.send_group_message(ev["my_uin"], ev["group_uin"], "收到！")
        return 1
    return 0

def on_private_message(ev: dict) -> int:
    """收到私聊消息"""
    return 0

def on_enable(ev: dict) -> int:
    """插件启用"""
    return 0

def on_disable(ev: dict) -> int:
    """插件禁用"""
    return 0

def on_uninstall() -> int:
    """插件卸载"""
    return 0
```

### 3. 打包为 DLL

```bash
python PythonSDK/tools/pack_payload.py \
    PythonSDK/bin/Release/XiaoLiZiVM_PythonCompat.dll \
    MyPlugin/ \
    输出/MyPlugin.dll
```

参数说明：
- `XiaoLiZiVM_PythonCompat.dll` — 编译好的 C++ 空壳 DLL（已在 `PythonSDK/bin/Release/` 提供）
- `MyPlugin/` — 你的插件目录（含 `plugin_main.py`、`xlz_sdk.py` 及依赖）
- `输出/MyPlugin.dll` — 生成的插件 DLL

生成的 DLL 直接放入框架插件目录即可。

---

## 可用回调事件

| 函数名 | 触发时机 | 参数字段 |
|---|---|---|
| `apprun(ctx)` | 插件加载/初始化 | `dll_path`, `pluginkey` |
| `on_enable()` | 插件启用 | 无参数，返回 0=正常 / 1=拒绝启用 |
| `on_disable()` | 插件禁用 | 无参数 |
| `on_uninstall()` | 插件卸载 | 无参数 |
| `on_setting()` | 用户点击插件设置 | 无参数 |
| `on_group_message(ev)` | 收到群消息 | `my_uin`, `group_uin`, `sender_uin`, `message`, `group_name`, `card` |
| `on_private_message(ev)` | 收到私聊消息 | `my_uin`, `sender_uin`, `message` |
| `on_event_message(ev)` | 其他事件 | `my_uin`, `event_type`, `event_sub_type`, `trigger_uin`, `source_group_uin`, `operate_uin`, `message` |

所有回调返回 `0`（继续）或 `1`（拦截）。建议用常量而不是魔法数字，见下节。

---

## 事件常量（`xlz_constants.py`）

易语言 SDK 常量表里的事件 / 状态常量已迁移到 `xlz_constants.py`，**数值与框架内部定义逐条一致**（源：`cornsdk6.0.8.e` 常量表）。全部为 `IntEnum`，按易语言常量前缀分成 13 组：

| 分组（Python） | 对应易语言前缀 | 条数 | 用途 |
|---|---|---|---|
| `MessageHandle` | `消息处理_` | 2 | 消息回调返回值：`INTERCEPT`(1) / `IGNORE`(0) |
| `MessageType` | `消息类型_` | 8 | 私聊/临时会话的消息类型（`TEMPORARY_SESSION`=141 等） |
| `ChannelPushType` | `频道推送类型_` | 3 | `SUB_CHANNEL_MESSAGE` / `DIRECT_MESSAGE` / `EVENT_MESSAGE` |
| `GroupEvent` | `群事件_` | 41 | 群事件子类型（进群、退群、禁言、群名片变更…） |
| `ZoneEvent` | `空间事件_` | 1 | `RELATED_TO_ME`(29) |
| `FrameworkEvent` | `框架事件_` | 3 | `LOGIN_SUCCESS` / `LOGIN_FAILED` / `RESTARTING_FOR_UPDATE` |
| `DiscussionGroupEvent` | `讨论组事件_` | 5 | 讨论组成员/名称变更（300–304） |
| `FriendEvent` | `好友事件_` | 20 | 好友请求、签名变更、点赞、输入状态…（100–119） |
| `LoginEvent` | `登录事件_` | 5 | 电脑/移动端上下线、其他应用登录验证（200–204） |
| `VirtualMachineEvent` | `虚拟机事件_` | 1 | `ONEBOT_RAW_REQUEST`(205) |
| `SubChannelEvent` | `子频道事件_` | 4 | 子频道系统提示、贴表情、撤回、直播状态（0–3） |
| `ChannelEvent` | `频道事件_` | 1 | `USER_APPLY_JOIN_CHANNEL`(4) |
| `EnableResponse` | `启用响应_` | 2 | 插件启用回调返回值：`REJECT`(8) / `DONE`(0) |

> 说明：易语言常量表里「消息处理_拦截 / 启用响应_拒绝」等原本是**文本常量**（`"1"` / `"8"`），
> 这里按其作为**回调返回值的实际语义**暴露为整数枚举。

用法示例：

```python
from xlz_sdk import Bridge
from xlz_constants import GroupEvent, MessageHandle, EnableResponse

api: Bridge = None

def on_group_message(ev: dict) -> int:
    # ev 里的类型字段是真·整数，可直接与 IntEnum 比较
    if ev.get("message_sub_type") == GroupEvent.MEMBER_JOINED:
        api.output_log("有人入群")
    if ev.get("message") == "测试":
        api.send_group_message(ev["my_uin"], ev["group_uin"], "收到！")
        return MessageHandle.INTERCEPT          # == 1
    return MessageHandle.IGNORE                 # == 0

def on_enable() -> int:
    return EnableResponse.DONE                  # == 0
```

事件类型 / 子类型字段与枚举的对应关系：

- 群/私聊消息 `ev["message_type"]`、`ev["message_sub_type"]` → `MessageType`、`GroupEvent`
- 其他事件 `ev["event_type"]`、`ev["event_sub_type"]` → `GroupEvent` / `FriendEvent` / `LoginEvent` …
- 回调返回值 → `MessageHandle`（消息类）、`EnableResponse`（启用类）

`xlz_constants.py` 与 `xlz_sdk.py` 一样，**直接随插件目录打包**（4 个 Demo 均已包含）。C++ 端同名头文件是 `xlz_constants.h`（`GroupEvent::MemberJoined` ↔ `GroupEvent.MEMBER_JOINED`）。

---

## 可申请的权限

在 `apprun` 返回值的 `permissions` 字段中填写中文权限名（列表）：

```python
"permissions": [
    "输出日志",
    "发送群消息",
    "发送好友消息",
    "上传群图片",
    "上传好友图片",
    "上传群语音",
    "上传好友语音",
    "上传群文件",
    "撤回消息_群聊",
    "禁言群成员",
    "删除群成员",
    "全员禁言",
    "取群列表",
    "取群成员列表",
    "取群名片",
    "设置群名片",
    "取昵称_从缓存",
    "强制取昵称",
    "取图片下载地址",
    "取好友文件下载地址",
    "处理好友验证事件",
    "处理群验证事件",
    "QQ点赞",
    "群聊打卡",
    "分享音乐",
    "取群成员信息",
    "取插件数据目录",
    "重载自身",
]
```

完整 API 列表及参数说明见 [CppSDK/README.md](CppSDK/README.md)（与 Python SDK 接口一一对应）。

---

## 添加外部依赖

> **必须使用 32 位（Win32）、CPython 3.14 自由线程（`cp314t`）的包，否则无法加载。**

### 安装方式

使用 pip 安装到插件目录：

```bash
# 必须指定：32 位、CPython 3.14 自由线程（cp314t）、目标目录为你的插件文件夹
"C:\Python314t_32\python.exe" -m pip install pillow \
    --only-binary=:all: \
    --python-version 3.14 \
    --platform win32 \
    --abi cp314t \
    --target MyPlugin/
```

`--abi cp314t` 是关键：不加它，pip 可能选中 GIL 版的 `cp314-cp314-win32` 轮子，装进去也无法 import。

实测（pip 26.1，同上参数）：`pillow` → `pillow-13.0.0-cp314-cp314t-win32.whl`、`numpy` / `cryptography` → `cp314-cp314t-win32`、
`requests` → `py3-none-any`；去掉 `--abi cp314t` 后 `pillow` 会落到 `cp314-cp314-win32`、`cryptography` 会落到 `cp311-abi3-win32`，
这两个轮子在 3.14.8t 下都加载不了。

> **pip 从哪来**：上面三个参数是「目标覆盖」，只看你要什么轮子，跟运行 pip 的解释器版本无关，任意已装 pip 的 Python 都行
> （本机用 CPython 3.12 + pip 26.1 实测同样能挑到 `cp314-cp314t-win32`）。**框架自带的 `corn\python` 不带 pip**
> （没有 `site-packages`、没有 `ensurepip`），不要拿它装依赖。
> `--target` 会在插件目录留下 `*.dist-info`（几 KB 元数据，打完包可以删）；`__pycache__` / `*.pyc` 会被 `pack_payload.py` 自动排除。

或者直接从 [PyPI](https://pypi.org/) 下载文件名带 `cp314-cp314t-win32` 的 wheel
（例如 `pillow-13.0.0-cp314-cp314t-win32.whl`）手动解压到插件目录。

### 使用方式

外部依赖放在插件目录内，打包时会一并打入 DLL：

```
MyPlugin/
├── plugin_main.py
├── xlz_sdk.py
├── PIL/                  # Pillow 依赖
│   ├── Image.py
│   └── ...
└── pillow-13.x.dist-info/
```

在 `plugin_main.py` 中直接 import 即可：

```python
from PIL import Image, ImageDraw, ImageFont
import io

def on_group_message(ev: dict) -> int:
    if ev["message"] == "生成图片":
        img = Image.new("RGB", (200, 200), color=(30, 30, 30))
        buf = io.BytesIO()
        img.save(buf, format="PNG")
        img_code = api.upload_group_image(
            ev["my_uin"], ev["group_uin"], False, buf.getvalue()
        )
        api.send_group_message(ev["my_uin"], ev["group_uin"], img_code)
    return 0
```

### 注意事项

- **必须 32 位（win32）**：框架是 32 位进程，64 位 `.pyd` 无法加载
- **必须 CPython 3.14 自由线程（`cp314t`）**：运行时是 3.14.8 free-threading 构建；GIL 版
  `cp314` 的 `.pyd` 不能加载，`abi3` 也不行（`abi3t` 在 3.14.8t 下未验证，不要依赖）
- 纯 Python 包（无 `.pyd`）不受此限制
- 需要 `ctypes` 的包可以直接使用，运行时已内置支持

---

## 打包工具详细说明

`PythonSDK/tools/pack_payload.py` 将插件目录压缩后附加到空壳 DLL 尾部。

```bash
python pack_payload.py <shell_dll> <payload_dir> <out_dll>
```

| 参数 | 说明 |
|---|---|
| `shell_dll` | C++ 空壳 DLL（`XiaoLiZiVM_PythonCompat.dll`） |
| `payload_dir` | 插件目录（含 `plugin_main.py`） |
| `out_dll` | 输出 DLL 路径 |

**示例**：

```bash
python PythonSDK/tools/pack_payload.py \
    PythonSDK/bin/Release/XiaoLiZiVM_PythonCompat.dll \
    PythonSDK/Demo_TemplatePlugin/ \
    output/MyPlugin.dll
```

### 老插件 DLL 不重打包也能修（一键修复）

插件源码不在手上也能修。每个插件 DLL 都是「C++ 空壳 + payload zip + 32 字节 footer」，
而插件加载的就是**它自己体内那份空壳**（`Bridge(ctx["dll_path"])`）——
所以“替换一个共享 DLL”是不成立的，必须逐个插件 DLL 换。

把插件 DLL 拖到 `PythonSDK/tools/一键修复插件DLL.bat` 上即可，它一次做完两件事：

| 换什么 | 为什么必须换 |
|---|---|
| C++ 空壳 | 跨 stdcall 的寄存器保存、空地址保护、SEH 捕获都在空壳里（D2） |
| payload 的 `xlz_sdk.py` | 参数宽度推导在 Python 侧；老版把所有 `int` 当 `i64`，4 字节形参会踩坏栈（D1） |

```bash
# 推荐：DLL（或整个插件目录）直接拖到 一键修复插件DLL.bat 上
python PythonSDK/tools/upgrade_plugin_dll.py 我的插件.dll               # 原地升级，自动备份 .bak
python PythonSDK/tools/upgrade_plugin_dll.py 我的插件.dll --list        # 只看 payload 内容
python PythonSDK/tools/upgrade_plugin_dll.py 我的插件.dll --out 新.dll  # 另存
python PythonSDK/tools/upgrade_plugin_dll.py 我的插件.dll --no-python   # 只换空壳
```

`tools/` 与 `template/` 需同层（默认从 `template/` 取新版 `xlz_sdk.py`）。工具被单独挪走时用
`--sdk 新版xlz_sdk.py --shell 新空壳.dll` 显式指定；找不到会打中文提示，不会抛 traceback。

写盘前逐项校验 footer 魔数、payload 区间、zip 完整性、新空壳的 v2 导出，任何一项不对就报错退出；
框架还开着、DLL 被占用时直接提示先关框架。原地模式先备份，失败不破坏原文件。

> **只换空壳**（`reshell_plugin_dll.py`，payload 逐字节保留）适合“payload 里本来就是新版
> `xlz_sdk.py`”的场景 —— 它能修掉零参数接口的崩溃，修不掉 4/8 字节宽度错位。
> 那个脚本仍然保留：`reshell_plugin_dll.py 我的插件.dll [--out 新.dll] [--shell 别的空壳.dll] [--list]`。

---

## 重新编译 C++ 产物（改了 `plugin.cpp` 或 `CppSDK` 后必做）

> ⚠️ **源码改了 ≠ 产物改了。** `PythonSDK` 依赖 `CppSDK`（含 `..\CppSDK\include` 与 `..\CppSDK\src`），
> 改完 C++ 源码**必须重编**，否则 `bin\Release\` 里的 DLL 还是旧的 ——
> 新 `xlz_sdk.py` 调用的新接口在旧 DLL 里取不到，插件会在初始化时直接失败。

### 方式一：一键重建（推荐）

双击根目录的 `rebuild.bat`（脚本在 `tools/rebuild_all.py`）：

```bat
:: 完整重建：编 2 个 DLL + 部署 main\corn\ + 重打 4 个 Demo 成品 + 校验导出表 + 组装 Releases\
rebuild.bat

:: 跳过 MSBuild，只做部署 + 打包 + 校验 + 组装成品区
rebuild.bat --skip-build

:: 只按当前 DLL 重新组装 Releases\ 成品区（不编译、不部署、不重打 Demo）
rebuild.bat --releases-only

:: 只打印计划，不写任何文件
rebuild.bat --dry-run

:: 不往 main\corn\ 拷 xlz_pyruntime.dll / 重建但不动 Releases\ 成品区
rebuild.bat --no-deploy
rebuild.bat --no-releases
```

> `PythonSDK/exports.def` 里**只能写 ASCII 注释**。实测：在 v2 导出块前写一行中文注释，
> 链接器会**静默吞掉紧随其后的那一条导出**（当时丢的是 `XLZ_Bridge_GetVersion`，
> 少了个 `XLZ_Bridge_GetVersion` 别名，但 `GetProcAddress` 因为 stdcall 修饰名回退仍能取到，
> 所以只有导出表核对能抓住它）。改 `.def` 后务必跑一次 `rebuild.bat` 让导出核对过一遍。

脚本会自动用 `vswhere` 定位 MSBuild；编译完成后按 `exports.def` **逐条核对 PE 导出表**，
少一个就报错退出（能直接抓住"源码改了但没编进去"这类问题），**并且不会再组装 `Releases\`** ——
成品区里永远是能用的那份 DLL。

### 方式二：手动（Visual Studio）

1. 打开 `PythonSDK/PythonCompatPlugin.sln` → 选 `Win32` + `Release` → 生成
   输出 `PythonSDK/bin/Release/XiaoLiZiVM_PythonCompat.dll`
2. 打开 `xlz_pyruntime/xlz_pyruntime.sln` → 选 `Win32` + `Release` → 生成
   输出 `xlz_pyruntime/bin/Release/xlz_pyruntime.dll`，需拷到框架的 `main\corn\`
3. 用 `pack_payload.py` 重新打包各 Demo 成品
4. 跑 `rebuild.bat --releases-only` 重新组装 `Releases\` 成品区（不跑的话成品区还是旧 DLL）

> **必须选 Win32，不能用 x64。**

---

## xlz_sdk.py API 速查

| 方法 | 说明 |
|---|---|
| `output_log(msg)` | 输出日志到框架控制台 |
| `send_group_message(my_uin, group_uin, msg)` | 发送群消息 |
| `send_private_message(my_uin, friend_uin, msg)` | 发送私聊消息 |
| `upload_group_image(my_uin, group_uin, is_flash, pic_bytes)` | 上传群图片，返回图片代码 |
| `upload_friend_image(my_uin, friend_uin, is_flash, ptr, size)` | 上传好友图片 |
| `upload_group_audio(my_uin, group_uin, type, text, ptr, size)` | 上传群语音 |
| `upload_group_file(my_uin, group_uin, file_path, folder)` | 上传群文件 |
| `get_group_list(my_uin)` | 取群列表 |
| `get_group_member_list(my_uin, group_uin)` | 取群成员列表 |
| `get_group_card(my_uin, group_uin, member_uin)` | 取群名片 |
| `set_group_card(my_uin, group_uin, member_uin, card)` | 设置群名片 |
| `mute_group_member(my_uin, group_uin, member_uin, seconds)` | 禁言群成员 |
| `remove_group_member(my_uin, group_uin, member_uin, refuse)` | 踢出群成员 |
| `recall_group_message(my_uin, group_uin, random, req)` | 撤回群消息 |
| `get_image_download_url(image_code, my_uin, group_uin)` | 取图片下载地址 |
| `get_nickname_from_cache(other_uin)` | 从缓存取昵称 |
| `get_nickname_force(my_uin, other_uin)` | 强制取昵称 |
| `get_plugin_data_directory()` | 取插件数据目录 |
| `get_framework_version()` | 取框架版本 |
| `get_plugin_self_version()` | 取插件自身版本号 |
| `reload_itself(new_dll_path)` | 重载自身 |
| `qq_like(my_uin, other_uin)` | QQ点赞 |
| `mute_all(my_uin, group_uin, enabled)` | 全员禁言 |

完整参数说明见 [CppSDK/README.md](CppSDK/README.md)。

### 诊断与校验接口（协议 v2，外壳 0x00020000）

| 方法 | 说明 |
|---|---|
| `bridge.protocol` | 外壳协议主版本号（`1` = 老外壳，`2` = 支持错误码/校验；取不到 `XLZ_Bridge_GetVersion` 时按 1 处理） |
| `bridge.set_debug(True)` | 打开外壳的 `debug.log`：每次调用记录 API 名、参数宽度、地址、耗时、异常码 |
| `bridge.has_api(name)` | 该 API 在当前框架里有没有解析到地址（不执行） |
| `bridge.validate_call(name, args)` | 只校验参数个数/宽度，**不执行、不抛异常**，通过返回 `None`，不通过返回错误文本 |
| `bridge.last_error()` | 解释上一次失败：错误码 + 文本（成功时返回 `None`） |

错误码（`XLZApiError.code` / `HasApi` 无地址等）：

| 码 | 含义 |
|---|---|
| 0 | 成功 |
| 1 | 该 API 在 apidata 里没有地址（框架版本不支持） |
| 2 | 参数个数不符（声明 3 个给了 4 个） |
| 3 | 参数宽度不符（该传 4 字节却传了 8 字节） |
| 4 | 参数标记无法解析 |
| 5 | 宿主 API 抛了 SEH 异常（`access violation` 等，异常码见日志） |
| 6 | 外壳内部错误（缓冲区/分配失败） |
| 7 | 入参非法（空 API 名 / 空指针等） |

> **参数宽度现在会被强制校验**：宽度或个数对不上直接抛 `XLZApiError`，
> 不会再像早期版本那样把栈压歪、最后以 `access violation reading 0x00000000` 的形式炸在别处。

---

## 自由线程（并发）

> 运行时是 **CPython 3.14.8 free-threading（PEP 703，`cp314t`）**，GIL 默认关闭：
> `sys._is_gil_enabled()` 返回 `False`。三件事同时成立：
> 1. 运行时初始化后**主动释放 GIL**，框架消息线程之外的其他线程可以正常运行 Python 代码；
> 2. 桥接层（`plugin.cpp`）已**线程安全**，可在任意 Python 线程内直接调用 `api.*` 方法；
> 3. 事件可选择**异步派发**到 C++ 侧工作线程，慢速事件不再阻塞框架消息线程。
>
> 与旧 GIL 构建的区别：纯 Python 线程现在可以**真正同时执行字节码**，CPU 密集代码
> 不再被“同一时刻只有一个线程跑 Python”限制。

### 三种并发手段

| 手段 | 适用场景 | 用法 |
|---|---|---|
| `run_in_thread(fn, *a, **kw)` | 事件回调里做耗时活（网络/IO/图像处理），不想卡住框架消息线程 | 返回 `Future`，可 `.result()` 取结果、`.exception()` 取异常 |
| `spawn(target, *a, **kw)` | 起一个 detached 线程，不关心返回值 | 返回 `Thread`（daemon） |
| `api.set_async(True)` | 让**所有**事件都走异步派发，回调立即返回 | 全局开关，见下方"注意" |

```python
from xlz_sdk import Bridge, run_in_thread, spawn, shutdown_threads

api: Bridge = None

def apprun(ctx: dict) -> dict:
    global api
    api = Bridge(ctx["dll_path"])
    # 可选：开启异步事件派发（见下）
    # api.set_async(True)
    return {"app_name": "我的插件", "author": "作者名", "app_version": "1.0.0",
            "description": "插件描述", "permissions": ["输出日志", "发送群消息"]}

def _slow_task(my_uin: int, group_uin: int, message: str) -> None:
    # 这里可以放心做耗时操作，不会拖住框架消息线程
    import time
    time.sleep(3)
    api.send_group_message(my_uin, group_uin, f"处理完成：{message}")

def on_group_message(ev: dict) -> int:
    if ev.get("message") == "慢任务":
        # 把耗时逻辑丢到线程池，回调立刻返回，框架不会被卡住
        run_in_thread(_slow_task, ev["my_uin"], ev["group_uin"], ev["message"])
        return 1
    return 0

def on_uninstall() -> int:
    # 卸载时回收线程池（wait=False 表示不等待在跑的线程结束）
    shutdown_threads(wait=False)
    return 0
```

### 注意事项

- **`set_async(True)` 与"拦截"互斥**：异步模式下事件被投递到工作线程后回调**立即返回 0**，因此 `return 1` **不再能拦截后续插件**。需要拦截语义（抢答、独占处理）时请保持默认的同步模式。
- **桥接层已线程安全，但仍建议遵循"能不同线程碰同一可变状态就不碰"**：跨线程共享 Python 对象时请自行加锁（`threading.Lock`）。
- **`shutdown_threads()` 在 `on_uninstall` / `on_disable` 里调用**，避免插件卸载后还有线程池里的任务在跑。
- **这是真正的自由线程构建**：插件自己的后台线程可以并行跑 CPU 密集型纯 Python 代码，多个线程能同时执行字节码；但若某个 C 扩展在调用期间重新启用 GIL，则该扩展调用仍会串行化。与"框架消息线程是单线程"是两码事。

---

## 内嵌浏览器（webui，可选）

需要「在框架窗口里显示网页 / 用 HTML+JS 做界面」时才用。相关模块：`PythonSDK/Demo_TemplatePlugin/xlz_webui.py`
（成品区里是 `template/xlz_webui.py`），它是 `ctypes` 直接调 `MbKit146.dll`（miniblink 内核，与易语言
`MB浏览框` 同一套）的封装，**不经过 C++ 桥接层** —— 所以 C++ 侧一行都没改，Python 插件想用直接 `import`。

### 最小可用例子

```python
from xlz_webui import WebView, MbKitError, MbKitThreadError

def on_group_message(ev: dict) -> int:
    if ev.get("message") == "网页":
        hwnd = api.get_framework_main_window_handle()   # 宿主主窗口句柄
        wv = WebView(hwnd)                              # 自动按搜索顺序找 MbKit146.dll
        wv.on_document_ready2(lambda url: api.output_log("页面就绪 " + url))
        wv.on_console(lambda lv, text, src, line: api.output_log(text))
        wv.js_bind_function("pyEcho", lambda s: "来自 Python：" + str(s), 1)
        wv.load_html("<button onclick='alert(pyEcho(1))'>调用 Python</button>")
    return 0
```

模板（`plugin_main.py`）里已经放了一份**注释状态**的完整示例（`_open_webui()`），取消注释即可试。

### 方法一览

| 方法 | 说明 |
|---|---|
| `WebView(hwnd=0, *, dll_path=None, transparent=False, input_hook=True, check_thread=True, strict_version=True)` | 构造；`hwnd=0` 为无窗口（仅初始化 / 自检用） |
| `bind(hwnd, *, transparent=None, input_hook=None, raise_on_thread=True)` / `destroy()` / `close()` | 绑窗口（建 view + 接管窗口过程）/ 销毁并还原窗口 |
| `load_url` / `load_file` / `load_html(html, base_url=None)` | 三种加载方式（`load_html_with_base_url` 为别名） |
| `run_js` / `run_js_to_string` / `run_js_to_int` | 执行 JS，取回 `None` / 字符串 / 整数 |
| `js_bind_function(name, fn, argc=0)` | 把 Python 函数暴露给网页 JS（名字只能 ASCII） |
| `on_document_ready2(fn)` / `on_console(fn)` / `on_loading_finish(fn)` / `on_title_changed(fn)` | 事件回调；传 `None` 取消注册 |
| `reload` / `stop_loading` / `go_back` / `go_forward` / `is_loading` / `is_document_ready` | 导航控制 |
| `get_url` / `get_title` / `get_source` / `view_size` | 读取页面信息 |
| `set_zoom` / `set_user_agent` / `set_cookie_enabled` / `set_debug_config` | 杂项设置 |
| `post(fn)` / `pump(ms)` / `repaint()` / `resize(w, h)` | 跨线程投递 / 泵消息 / 重绘 / 改大小 |
| `on_download` / `on_download_start` / `on_download_progress` / `on_download_finish` / `on_load_url_begin` / `set_download_dir` | 下载拦截与静默落盘（见下面[「下载拦截与静默下载」](#下载拦截与静默下载)，需 `MbKit/1.4.5`） |
| `WebView.self_diag()` / `MbKit.self_diag()` / `detach_all()` / `is_unloading()` | 自检 / 全局解绑 / 卸载标志 |

### 下载拦截与静默下载

需要「接管网页下载 / 静默落盘 / 屏蔽乱下载 / 拦导航」时才用。这 6 个方法只在 **2026-10-20 版
`MbKit146.dll`（`MbKit/1.4.5`，325 导出）** 上有对应导出；旧内核上 `GetProcAddress` 返回 0，
调用抛 `MbKitError`（不会崩插件）。实现见 `PythonSDK/Demo_TemplatePlugin/xlz_webui.py`。

| 方法 | 说明 |
|---|---|
| `on_download(fn)` | `fn(url) -> bool`：**False = 取消本次下载**；`None`/无返回 = 放行（默认）。传 `None` 只清掉本进程的回调（内核侧仍算已注册 → 仍按放行） |
| `on_download_start(fn)` | `fn(url, filename, total) -> bool`：**True = 业务接管**（内核取消自己那份，此后不再发进度/完成）；`None` = 不接管（默认）。`total=0` 表示未知（或 >2 GB） |
| `on_download_progress(fn)` | `fn(received, total, percent)`：`total=0` 时 `percent=-1`；字节数上限 `2147483647` |
| `on_download_finish(fn)` | `fn(path, result)`：`result=0` 成功；**取消/接管路径不触发** |
| `on_load_url_begin(fn)` | `fn(url) -> bool`：**False = 取消本次导航**（连「即将导航」都不发）；`None` = 放行（默认）。**高危** |
| `set_download_dir(path)` | `str`/`pathlib` 均可，内部转 GBK（编码不了抛 `MbKitError`）；`""`/`None` = 清掉本 view 的静默目录（回到 Edge 自己的下载 UI，内核**不会**重置 profile 里已设过的默认目录）。**只有同时注册 `on_download` 且返回真才生效** |

内核里的实际顺序：`on_download_start`（接管就到此为止）→ `on_download`（取消就到此为止）→
落盘（设过目录则静默落盘，否则 Edge 默认下载 UI）→ 进度（每 300 ms 有**新字节**才发）→
完成（只发一次，`result=0` 成功）。

```python
# 用法 A：只收进度（不改内核行为，下载仍走 Edge 默认 UI）
def on_group_message(ev: dict) -> int:
    if ev.get("message") == "网页":
        wv = WebView(api.get_framework_main_window_handle())
        # percent=-1 表示大小未知（total=0），别拿它算进度条
        wv.on_download_progress(
            lambda recv, total, pct: api.output_log("下载 %s/%s（%s%%）" % (recv, total, pct)))
        wv.on_download_finish(
            lambda path, result: api.output_log("完成 result=%s 文件=%s" % (result, path)))
        wv.load_url("https://example.com/")
    return 0
```

```python
# 用法 B：业务接管（返回 True 后内核取消自己那份，此后不再有进度/完成回调）
def handle_download_start(url, filename, total):
    if total > 64 * 1024 * 1024:        # 太大的不接管，交回内核（返回 False/None）
        return False
    api.output_log("接管下载：%s（%s 字节，建议名=%s）" % (url, total, filename))
    # 自己的下载逻辑在这里【登记】——别在这个回调里阻塞（它在宿主消息线程）
    return True                          # True = 接管

wv.on_download_start(handle_download_start)
```

```python
# 用法 C：URL 白名单取消（只放行自家域名，其余一律取消）
def allow_download(url):
    if url.startswith("https://dl.example.com/"):
        return True                      # 放行
    api.output_log("已拦截下载：%s" % url)
    return False                         # False = 取消本次下载

wv.on_download(allow_download)
```

```python
# 静默落盘：on_download 返回真 + set_download_dir 同时成立才生效（缺一不可）
wv.on_download(lambda url: True)         # ★ 必须注册，且别返回 False；None 也按放行（True 最稳妥）。没注册 → 内核直接走 Edge 默认下载
dl_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "downloads")
os.makedirs(dl_dir, exist_ok=True)       # 内核也会尝试建目录；建不出/不可写会退回 Edge 默认下载（静默失效），建议自己先建
wv.set_download_dir(dl_dir)              # 内部转 GBK；编码不了抛 MbKitError；""/None = 清掉本 view 的静默目录（回到 Edge 自己的下载 UI）
```

**五个必须知道的坑**

1. **返回方向相反**：`on_download` 返回 `False` = 取消（默认放行）；`on_download_start` 返回
   `True` = 接管（默认不接管）。写反不会报错，只会表现为「下载静默消失」或「以为接管了其实内核在自己下」。
2. **`set_download_dir` 依赖 `on_download`**：内核先查 `wkeOnDownload` 有没有注册，**没注册就直接放行
   Edge 默认下载**，目录根本不生效。所以「静默落盘」= `on_download(→True)` + `set_download_dir(目录)`。
3. **`on_load_url_begin` 默认放行、写错就断网**：返回 `False` 会取消**所有**匹配的导航（含子框架 /
   重定向），没有兜底回调可救 —— 不确定就 `return None`。另外下载过程本身**没有**断点续传 / 自动重试 /
   多线程下载，需要就自己在接管路径里实现。
4. **拿不到文件名时没有进度/完成事件**：没设下载目录、且从 URL 推断不出文件名时，内核不挂 watch ——
   只有 `on_download` 会来，`on_download_progress` / `on_download_finish` 可能一次都不出现。别把
   「没有 finish」当成下载失败。
5. **`on_download(None)` 不是真解绑**：它只清掉本进程的回调表，内核侧仍算「已注册」，thunk 按放行
   返回 —— 若之前设过 `set_download_dir`，就会变成**静默落盘**。真要回退只能销毁 view（`destroy()`）。


### 三条必须守住的规则

1. **线程铁律**：`WebView(...)` 与 `bind()` 必须在「承载窗口的创建线程」上调用 —— 对宿主窗口就是
   框架消息线程，也就是 `on_*` 回调所在的线程，所以**在回调里直接调是对的**。**绝对不要**放进
   `run_in_thread` / `spawn`：那是灰屏（白屏）的经典原因。`bind()` 会对比窗口创建线程与当前线程，
   不一致直接抛 `MbKitThreadError`（`bind(..., raise_on_thread=False)` 只降级为警告，后果自负）。
   跨线程想动已建好的 view，请用 `wv.post(fn)` 投递回宿主消息线程执行。
2. **入口顺序**：构造 → `bind(hwnd)` → 注册事件 / `js_bind_function` → `load_*`。要立刻执行 JS
   必须等 `on_document_ready2` 回调，之前 DOM 还没生成。
3. **热重载契约**：`on_uninstall` 里顺序不能换 ——
   ① 先停一切会碰窗口的线程 / 定时器（`shutdown_threads(wait=False)`）；
   ② 再 `xlz_webui.detach_all()`（内部会先立卸载标志 `is_unloading()`，再逐个销毁本插件的所有 view）；
   ③ 最后内核全解绑（`detach_all` 尾部完成）。
    注意：`detach_all()` 是终止性收摊，不会自动清除卸载标志；若同一进程里要“禁用后再启用”并复用本模块对象，请在 `on_enable()` 里调用 `xlz_webui.end_unload()`（热重载会重新载入模块，标志自动复位）。
   所有 `on_*` 回调进来先看卸载标志，是卸载中就立刻返回，**绝不在 view 销毁后进用户回调**。

```python
from xlz_webui import detach_all as webui_detach_all

def on_uninstall() -> int:
    shutdown_threads(wait=False)     # ① 停线程
    webui_detach_all()               # ② + ③ 销毁 view、内核全解绑（内部先立卸载标志）
    return 0
```

### `MbKit146.dll` 的放置与版本

- 搜索顺序：**已加载模块**（宿主或别的插件先载入的）→ `dll_path=` 显式指定 → 环境变量 `XLZ_MBKIT_DLL` →
  宿主 exe 目录 → 插件目录 → 裸名（走系统搜索路径）。
- **共用规则（2026-10-30 起与易语言 miniblink 模块一致）**：进程里已经有内核时直接共用，**只按内容判定、不看路径**。
  `dll_path=` / 环境变量指定的文件存在且内容与已载入那份不同时，抛 `MbKitVersionMismatchError`
  （`MbKitNotFoundError` 的子类），不会载入第二份内核。易语言模块在同样情况下报
  「进程里已载入的 MbKit146.dll（<路径>）与本模块内置内核不是同一版本。请让宿主和所有使用本模块的插件用同一版本的 miniblink 模块重新编译，然后重启宿主」。
- **找不到不会崩插件**：构造时抛 `MbKitNotFoundError`，异常消息里列出所有搜索过的路径（命中的那条
  会标 `<-- 命中`），按提示放 DLL 即可。
- 版本要求 `MbKit/1.4.5`。注意 `MbKit_Version()` 在**内核启动之前返回空串**，所以版本校验发生在
  第一次 `bind()`（启动内核）之后 —— 别在 `apprun` 里断言版本；要复查用 `MbKit.refresh_version()`。
- 内核 DLL 是 32 位（Win32），必须和框架 / 插件同为 32 位环境。

### 已知限制（如实记录）

- 内核**一个进程只有一份**，换内核只能重启宿主 exe。
- 快速连续热重载插件（约 5 次）仍可能让宿主崩在 `win32u.dll+0x11cc` —— 属于内核侧 WebView2
  异步释放的竞态，Python 侧无法兜住，目前只能先「别连着重载」。
- view 销毁是**延迟回收**（约 400 ms），刚 `destroy()` 的窗口不要立刻复用。
- 只有**窗口模式**经过验证；`hwnd=0` 的无窗口模式仅能初始化内核，不保证渲染。
- 输入法只做了候选窗定位（未处理内联编辑）；`js_bind_function` 的函数名只能是 ASCII 字母 / 数字 / 下划线；窗口过程被托管后会带来每消息的额外开销（可接受，但别在 `WM_MOUSEMOVE` 里做重活）。

---

## 常见问题

**Q: webui 窗口一片白 / 灰？**

九成是 `bind()` 不在窗口创建线程（比如放进了 `run_in_thread`）。先看是否抛了 `MbKitThreadError`；
再确认 `hwnd` 用的是 `api.get_framework_main_window_handle()`，而不是自己 `CreateWindow` 出来的窗口。
详见[「内嵌浏览器（webui，可选）」](#内嵌浏览器webui可选)章节。

**Q: 报 `MbKitNotFoundError`？**

按异常里列的路径把 `MbKit146.dll` 放一份（插件目录或宿主目录最省事），或者设环境变量
`XLZ_MBKIT_DLL` / 传 `WebView(dll_path=...)`。

**Q: 重载几次插件后宿主直接崩了？**

已知内核竞态（`win32u.dll+0x11cc`），发生在快速连续重载时。目前只能节制重载频率，详见
[「内嵌浏览器（webui，可选）」](#内嵌浏览器webui可选)的「已知限制」。

**Q: 插件加载后没有反应？**

查看框架日志目录下的 `debug.log`，确认 `apprun success` 是否出现。

**Q: `import xxx` 报错找不到模块？**

确认依赖包是 `cp314-cp314t-win32`（或纯 Python `py3-none-any`）版本，且已放在插件目录内。

**Q: `.pyd` 文件加载失败？**

确认是 32 位（`win32`）且 ABI 为 `cp314t` 的版本：不能是 `win_amd64`，也不能是 GIL 版 `cp314` 或 `abi3`。

**Q: 多个插件之间事件串运行？**

这是已知问题，SDK 已通过函数作用域隔离解决，确保使用最新版 `XiaoLiZiVM_PythonCompat.dll`。

**Q: 回调里做耗时操作（网络请求 / 图像处理）会卡住框架吗？**

会——同步模式下事件在框架消息线程内执行。请把耗时逻辑用 `run_in_thread(fn, ...)` 丢到线程池，或整体开启 `api.set_async(True)`（此时无法再用返回值拦截后续插件）。详见[「自由线程（并发）」](#自由线程并发)章节。

**Q: 我可以在自己起的线程里调用 `api.send_group_message` 吗？**

可以。本版本起桥接层已线程安全，`api.*` 可在任意线程调用；但请勿跨线程共享未加锁的可变 Python 状态。

---

## 修复记录：`access violation reading 0x00000000`（协议 v2）

现场：`XLZ_Python_GroupManager` 在 12 小时里稳定每 60 秒报两次
`桥接调用「调用指定OneBot接口」失败: exception: access violation reading 0x00000000`
（`取框架QQ` 同症状，比例 2:1），**一次成功都没有**。

这类报错有个要命的性质：`reading 0x00000000` 既可能是「往空指针读」，也可能是「EIP 跳到 0」，
ctypes 一律翻译成同一句话 —— 光看日志无法区分。所以这一版不是猜，而是把能确定的东西全改成确定的：

| # | 缺陷 | 后果 | 处理 |
|---|---|---|---|
| D1 | `_pack` 把**所有** Python `int` 当 `i64` 压栈 | 易语言声明 4 字节（`整数型`）的形参被塞进 8 字节 → ESP 错位，返回后炸在别处 | 按 `类模块_corn.txt` 逐参数推导宽度，38 个 API / 117 个参数全部落表（`gen_signatures.py` 生成） |
| D2 | `CallStdCallRaw` 不保存 `esi`/`edi`，不挡空地址，不接 SEH | 宿主函数返回后寄存器被改 → 上层用坏指针；宿主异常直接把进程掀翻 | asm 段保存/恢复寄存器；地址为 0 直接返回并置错误码；`__try/__except` 把 SEH 转成错误码 + 异常地址 |
| D3 | 无错误通道 | 只能看到 ctypes 那句 `access violation`，`empty response` 也不知从哪来 | `thread_local` 错误码/错误文本 + `XLZ_Bridge_GetLastErrorCode/Text`，Python 侧 `XLZApiError.code` |
| D4 | 参数个数/宽度不校验 | 少传多传都静默压栈，栈歪了才发现 | `_pack` 严格校验，不符直接抛 `XLZApiError`（code 2/3）；`validate_call` 提供不抛异常的预检 |
| D5 | 字符串用 `|`/`:` 分隔 | 文本里含 `|` 或 `:` 就错位（群名、QQ 昵称里很常见） | v2 线格式 `s<字节数>:内容`；v1 `s:abc` 与 `s:3:abc` 继续兼容（老插件 DLL 不重打包也能跑） |
| D6 | `stoul/stoll` 失败抛异常 + 未知标记静默丢弃 | 参数悄悄少一个 | 全部走返回值 + 错误码，未知标记直接报错 |
| D7 | 权限映射表里 `调用指定OneBot接口` 写错字 | 权限申请落空 | 修正键名 |
| D8 | 无协议协商 | 新 `xlz_sdk.py` 配老外壳时行为不可预期 | `XLZ_Bridge_GetVersion` 握手，`Bridge.protocol` 为 1 时退回 v1 行为 |

### 验证过的东西

- `rebuild_all.py` 导出表核对：空壳 25/25、运行时 3/3、**4 个 Demo 成品各 25/25**（成品里嵌的确实是新空壳）。
- `test_bridge_offline.py` 全绿：38 个包装函数的宽度推导、`撤回消息_群聊` 的 `i64×3 + i32`、含 `|`/`:` 的文本、v1 兼容、错误码 1（无地址）逐条断言。
- 换壳工具与 `pack_payload.py` 产物**逐字节一致**（同 payload 打两次hash 相同），证明"不重打包地换空壳"是安全的。
- `test_upgrade_plugin_dll.py` 全绿：造一个“老 payload + 老壳”的假插件 → 一键修复后
  `xlz_sdk.py` 换成新版、`plugin_main.py` 逐字节未动、升级后 DLL 能加载且 `XLZ_Bridge_GetVersion` 返回 2、
  `.bak` 里保留的仍是老 payload、重复运行不会覆盖最早的备份、
  换进去的 SDK 对 `撤回消息_群聊` 推出 `i64:1|i64:2|i64:3|i32:4`。

### 现场怎么用

1. 已经发布出去的插件 DLL（例如 `XLZ_GroupManager_Python.dll`）**不需要源码**：
   把它拖到 `PythonSDK\tools\一键修复插件DLL.bat` 上（或 `python upgrade_plugin_dll.py 它.dll`）。
   空壳和 `xlz_sdk.py` 一起换，`Bridge.protocol` 才会变成 2，宽度推导、错误码通道、SEH 保护才全部生效。
2. 怀疑还有宿主侧异常时，在插件里加一行 `bridge.set_debug(True)`，
   外壳会往插件目录写 `debug.log`，每次调用留有 `api / addr / 耗时 / 参数 / 返回 / 异常码`。
   `addr != 0` 且`耗时 > 0` 才炸 → 问题在宿主函数内部（该去 `.e` 侧加保护）；
   `addr != 0` 且耗时 0 → 问题在宿主返回之后。
3. `empty response`（`get_login_info` / `get_group_system_msg`）是 OneBot 适配器侧现象，
   与桥接层无关，但有了 `耗时` 字段后可以区分"适配器超时"和"宿主根本没调"。

### py-v2.1：`code=3` 现场归因（宿主侧）

协议 v2 上线后，用户机器上又出现另一种 `code=3`：只有 `取框架QQ` 与 `调用指定OneBot接口` 两个 API
连续失败 6.5 小时，其余 API 一切正常。完整取证与实验见
[「code=3（0xC0000005 访问违例）诊断报告」](docs/诊断-code3-访问违例.md)，结论是：

- 这两个 API 是**唯二需要同步问适配器**的宿主 API；用户宿主为 **V3.1.9**，其「适配器断线后重连永久卡死」缺陷在
  **3.2.0** 才修复（更新日志第 1 条），异常指令落在宿主模块内 ⇒ 属于宿主缺陷，不是壳层或插件缺陷。
- 本地 V3.2.0 上同一插件长跑、多线程高压、强杀/挂起适配器，`宿主 API 异常` 计数始终为 0。

本版改进：

1. **SEH 取证落到一行**：`[桥接] 宿主 API 异常 api=… access=read|write|dep fault=0x… eip=0x… mod=模块+RVA`，
   直接指明「谁在访存」，责任方不再靠猜（见 `plugin.cpp` 的 `SehInfo` / `DescribeSeh`）。
2. **权限机制写进文档**：宿主会把 `appinfo` 的 `data.needapilist` 合并进 `app_plugin_sets.db` 的 `pluginsets`
   并补 `safe=1 / state=1`，**不需要**手写 `<dllname>.dll.json`；`api是否有权限` 恒返回 0，不能当判据。
3. **`取框架QQ` 返回的是 JSON**（`{"QQlist":{"<uin>":{…}}}`），不是裸 QQ 号；取登录号优先用回调里的 `self_id`
   或 OneBot `get_login_info`，把它降为兜底。
4. **`code=3` 语义**：宿主/链路故障。插件侧应指数退避（建议退到 15 分钟）而不是 60 秒硬轮询 —— 在 3.1.9 上
   高频重试正是把宿主数据接收线程反复堵死的原因。

## 打包发行版

发行版**只放两个 zip**：作者成品包 + 源码包；源码包**不带第三方依赖**（Pillow 的 `PIL/`、`*.dist-info/`
由用户按上文「依赖安装」自行下载）。格式、自检清单和已经踩过的坑见
[「发行版规范」](docs/发行版规范.md)，一条命令生成：

```bat
python tools\rebuild_all.py --releases-only
python tools\make_release_zips.py --date 2026-12-12 --out ..\..\发布包\py-v2.2
```

## License

GNU Lesser General Public License v3.0 (LGPL-3.0)

## C++ 兼容层修改发布说明

本项目的 C++ 兼容层（`PythonSDK/plugin.cpp` 与 `xlz_pyruntime/xlz_pyruntime.cpp`）按 LGPL-3.0 进行发布与约束。

若你修改了上述任一文件并对外发布（无论源码或二进制），你必须公开你对这两部分兼容层代码的修改源码。

这并不强制你开源整个项目；你自己的业务代码、上层插件逻辑可以保持闭源。但兼容层修改部分必须可获取。



