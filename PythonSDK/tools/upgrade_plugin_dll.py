# -*- coding: utf-8 -*-
"""一键修好「已经发布出去的」Python 插件 DLL：换新空壳 + 换新版 xlz_sdk.py。

为什么不是只换空壳
------------------
reading 0x00000000 那批缺陷分两半：

  * C++ 空壳（plugin.cpp）—— 跨 stdcall 不保存 callee-saved 寄存器、不挡空地址、
    不接 SEH。住在**插件 DLL 本体**里（插件是 Bridge(ctx["dll_path"])，加载的就是自己）。
  * Python 侧 xlz_sdk.py —— 早期把所有 int 当 i64 压栈，4 字节形参被塞 8 字节，
    ESP 错位。住在**payload zip** 里。

只换空壳的话，payload 里那份老 xlz_sdk.py 还会继续压错宽度。所以这个工具一次做完两件事：

    拆 payload -> 替换 xlz_sdk.py / xlz_constants.py -> 接上新空壳 -> 重新落盘（自动 .bak）

插件自己的 plugin_main.py 和别的一切文件都原样保留。

用法
----
    python upgrade_plugin_dll.py 我的插件.dll                 # 原地升级（自动备份 .bak）
    python upgrade_plugin_dll.py 我的插件.dll --out 新.dll     # 另存
    python upgrade_plugin_dll.py 我的插件.dll --list           # 只看 payload 里有什么
    python upgrade_plugin_dll.py 我的插件.dll --no-shell       # 只换 xlz_sdk.py，不动空壳
    python upgrade_plugin_dll.py 我的插件.dll --no-python      # 只换空壳，不动 payload

安全性
------
写入前逐项校验：footer 魔数 / payload 区间 / zip 完整性 / 新空壳导出 XLZ_Bridge_GetVersion。
任何一项不对就报错退出，不产出半个坏 DLL；原地模式先备份，失败不会破坏原文件。
"""

import argparse
import io
import pathlib
import shutil
import struct
import sys
import zipfile

MAGIC = b"XLZPYZIP"
FOOTER_SIZE = 32

HERE = pathlib.Path(__file__).resolve().parent
SDK_DIR = HERE.parent                       # .../PythonSDK（在 Releases\tools 里时就是 Releases）
TEMPLATE_DIR = SDK_DIR / "Demo_TemplatePlugin"
DEFAULT_SHELL = SDK_DIR / "bin" / "Release" / "XiaoLiZiVM_PythonCompat.dll"

# 这个工具会被整个复制到别处用（Releases\tools\ 就是），所以找新空壳/新 payload 时
# 先看脚本自己旁边，再看 SDK 源码树 —— 顺序不能反，否则挪走就找不到了。
SHELL_DIRS = (HERE, HERE / "payload", SDK_DIR / "bin" / "Release",
              SDK_DIR.parent / "PythonSDK" / "bin" / "Release")
PAYLOAD_DIRS = (HERE / "payload", HERE, HERE.parent / "template", TEMPLATE_DIR,
                SDK_DIR.parent / "PythonSDK" / "Demo_TemplatePlugin",
                SDK_DIR / "Demo_TemplatePlugin")

# payload 里允许被替换的文件（永远不会碰 plugin_main.py 等作者代码）
REPLACEABLE = ("xlz_sdk.py", "xlz_constants.py")

# 空壳必须有这个导出，否则说明拿错了 DLL（例如拿成了运行时 xlz_pyruntime.dll）
PROBE_EXPORT = b"XLZ_Bridge_GetVersion"


class UpgradeError(Exception):
    pass


def resolve_asset(name, explicit, dirs, what):
    """找新版空壳 / 新版 xlz_sdk.py：显式 --xx 优先，其次脚本旁边，最后 SDK 源码树。"""
    if explicit:
        p = pathlib.Path(explicit)
        if p.is_file():
            return p
        raise UpgradeError("指定的%s不存在: %s" % (what, p))
    for d in dirs:
        p = d / name
        if p.is_file():
            return p
    raise UpgradeError(
        "找不到%s（%s）。\n"
        "       已找过: %s\n"
        "       办法：把 %s 一起放到脚本旁边，或者用 --%s 指定完整路径。"
        % (what, name, "；".join(str(d) for d in dirs), name,
           "shell" if "空壳" in what else ("constants" if "constants" in name else "sdk")))


def read_layout(dll_path):
    """返回 (data, shell_size, payload_zip_bytes)"""
    data = pathlib.Path(dll_path).read_bytes()
    if len(data) < FOOTER_SIZE:
        raise UpgradeError("文件太短，不像打过 payload 的插件 DLL: %s" % dll_path)
    footer = data[-FOOTER_SIZE:]
    if footer[:8] != MAGIC:
        raise UpgradeError(
            "找不到 footer 魔数 —— 这个 DLL 不是本 SDK 打的包（或是纯空壳）: %s" % dll_path)
    version, offset, length, _reserved = struct.unpack("<IQQI", footer[8:])
    if version != 1:
        raise UpgradeError("footer 版本不支持: %d（本工具只认 1）" % version)
    end = offset + length
    if offset <= 0 or end > len(data) - FOOTER_SIZE:
        raise UpgradeError(
            "footer 记录的 payload 区间越界: offset=%d len=%d 文件大小=%d"
            % (offset, length, len(data)))
    return data, offset, data[offset:end]


def shell_ok(shell_path):
    """粗略但够用的检查：新空壳里必须能找到 v2 导出的名字。"""
    blob = pathlib.Path(shell_path).read_bytes()
    if PROBE_EXPORT not in blob:
        raise UpgradeError(
            "这个空壳里找不到 %s，不是本 SDK 的空壳: %s"
            % (PROBE_EXPORT.decode("ascii"), shell_path))
    return blob


def rebuild_payload(payload, replacements):
    """按原顺序重建 zip，只替换 replacements 里列出的同名条目。"""
    src = zipfile.ZipFile(io.BytesIO(payload))
    if src.testzip() is not None:
        raise UpgradeError("原 payload zip 已损坏，拒绝在坏文件上继续: %s" % src.testzip())

    out = io.BytesIO()
    replaced = []
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as dst:
        for info in src.infolist():
            name = info.filename
            if info.is_dir():
                dst.writestr(name, b"")
                continue
            if name in replacements:
                dst.writestr(name, replacements[name])
                replaced.append(name)
            else:
                dst.writestr(name, src.read(name))
    return out.getvalue(), replaced


def build_footer(payload_len, shell_len):
    return MAGIC + struct.pack("<IQQI", 1, shell_len, payload_len, 0)


def upgrade(dll_path, out_path, shell_path, sdk_src, const_src, swap_shell, swap_python):
    data, shell_size, payload = read_layout(dll_path)
    old_shell = data[:shell_size]

    replacements = {}
    if swap_python:
        names = {i.filename for i in zipfile.ZipFile(io.BytesIO(payload)).infolist()}
        if "xlz_sdk.py" in names:
            replacements["xlz_sdk.py"] = sdk_src.read_bytes()
        if "xlz_constants.py" in names and const_src is not None and const_src.exists():
            replacements["xlz_constants.py"] = const_src.read_bytes()
        if not replacements:
            raise UpgradeError(
                "payload 里没有 xlz_sdk.py —— 这不是本 SDK 的 Python 插件包: %s" % dll_path)

    new_payload, replaced = rebuild_payload(payload, replacements)
    new_shell = shell_ok(shell_path) if swap_shell else old_shell

    blob = new_shell + new_payload + build_footer(len(new_payload), len(new_shell))

    # 落盘前自检：能从新 blob 里再读回 footer + zip
    tmp = pathlib.Path(str(out_path) + ".tmp")
    tmp.write_bytes(blob)
    try:
        check = zipfile.ZipFile(io.BytesIO(read_layout(tmp)[2]))
        if check.testzip() is not None:
            raise UpgradeError("重建后的 payload 校验失败")
    except Exception:
        tmp.unlink(missing_ok=True)
        raise

    if pathlib.Path(dll_path).resolve() == pathlib.Path(out_path).resolve():
        bak = pathlib.Path(str(dll_path) + ".bak")
        if not bak.exists():
            shutil.copy2(dll_path, bak)
    try:
        tmp.replace(out_path)
    except OSError as exc:
        tmp.unlink(missing_ok=True)
        raise UpgradeError(
            "写不进去（%s）。多半是框架还开着，这个 DLL 正被进程占用 —— "
            "关掉小栗子/适配器再跑一次即可。" % exc)
    return {"shell": len(new_shell), "payload": len(new_payload),
            "replaced": replaced, "old_shell": len(old_shell), "total": len(blob)}


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="给已发布的 Python 插件 DLL 换新空壳 + 新版 xlz_sdk.py（原地升级，自动备份）")
    ap.add_argument("dll", help="插件 DLL 路径（例如 XLZ_GroupManager_Python.dll）")
    ap.add_argument("--out", help="输出路径（默认原地覆盖，先备份成 .bak）")
    ap.add_argument("--shell", help="新空壳 DLL（默认找脚本旁边的 XiaoLiZiVM_PythonCompat.dll）")
    ap.add_argument("--sdk", help="新版 xlz_sdk.py（默认找脚本旁边的 payload/xlz_sdk.py）")
    ap.add_argument("--constants", help="新版 xlz_constants.py（同上，可选）")
    ap.add_argument("--no-shell", action="store_true", help="只换 Python 侧文件，不动空壳")
    ap.add_argument("--no-python", action="store_true", help="只换空壳，不动 payload")
    ap.add_argument("--list", action="store_true", help="只列出 payload 内容，不改文件")
    args = ap.parse_args(argv)

    dll = pathlib.Path(args.dll)
    if not dll.is_file():
        print("[错误] 找不到文件: %s" % dll, file=sys.stderr)
        return 2

    try:
        _data, shell_size, payload = read_layout(dll)
        if args.list:
            print("%s  （空壳 %d 字节，payload %d 字节）"
                  % (dll.name, shell_size, len(payload)))
            for info in zipfile.ZipFile(io.BytesIO(payload)).infolist():
                print("   %-34s %8d 字节" % (info.filename, info.file_size))
            return 0

        out = pathlib.Path(args.out) if args.out else dll
        shell_path = None
        if not args.no_shell:
            shell_path = resolve_asset("XiaoLiZiVM_PythonCompat.dll", args.shell,
                                       SHELL_DIRS, "新空壳 DLL")
        sdk_src = const_src = None
        if not args.no_python:
            sdk_src = resolve_asset("xlz_sdk.py", args.sdk, PAYLOAD_DIRS, "新版 xlz_sdk.py")
            try:
                const_src = resolve_asset("xlz_constants.py", args.constants,
                                          PAYLOAD_DIRS, "新版 xlz_constants.py")
            except UpgradeError:
                const_src = None        # 常量表是可选的：插件里没有就不换
        res = upgrade(dll, out, shell_path, sdk_src, const_src,
                      not args.no_shell, not args.no_python)
    except UpgradeError as exc:
        print("[错误] %s" % exc, file=sys.stderr)
        return 1
    except OSError as exc:
        print("[错误] 读写文件失败: %s" % exc, file=sys.stderr)
        return 1

    print("[完成] %s" % out)
    print("       空壳  %d -> %d 字节" % (res["old_shell"], res["shell"]))
    print("       payload %d 字节，共替换 %d 个文件" % (res["payload"], len(res["replaced"])))
    for name in res["replaced"]:
        print("         - %s" % name)
    if out == dll:
        print("       原文件已备份为 %s.bak" % dll.name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
