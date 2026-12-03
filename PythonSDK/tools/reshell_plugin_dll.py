# -*- coding: utf-8 -*-
"""给「已经打好的」插件 DLL 换掉里面的 C++ 空壳，payload 原样保留。

为什么需要这个工具
------------------
XiaoLiZiVM_PythonCompat.dll 的每一次修复（例如 reading 0x00000000 的修复）都住在
C++ 空壳里，而每个插件 DLL 都是「空壳 + Python payload zip + 32 字节 footer」。
插件源码丢了、或者不想为了换空壳重编一次 payload 的时候，可以把旧 DLL 里的 zip
原样挖出来，接在新空壳后面 —— 效果和重新打包完全一致。

用法
----
    python reshell_plugin_dll.py 我的插件.dll                        # 原地换壳（自动备份 .bak）
    python reshell_plugin_dll.py 我的插件.dll --out 新插件.dll        # 另存
    python reshell_plugin_dll.py 我的插件.dll --shell 别的空壳.dll
    python reshell_plugin_dll.py 我的插件.dll --list                 # 只列出 payload 内容

安全性
------
换壳前会校验 footer 魔数、payload 偏移/长度、以及 zip 能否完整读出；
任何一项不对就直接报错退出，绝不产出半个坏 DLL。
"""

import argparse
import io
import pathlib
import shutil
import struct
import sys
import zipfile

MAGIC = b"XLZPYZIP"
FOOTER_SIZE = 32                      # MAGIC(8) + VERSION(u32) + offset(u64) + len(u64) + reserved(u32)

HERE = pathlib.Path(__file__).resolve().parent
DEFAULT_SHELL = HERE.parent / "bin" / "Release" / "XiaoLiZiVM_PythonCompat.dll"


class ReshellError(Exception):
    pass


def read_footer(dll_path):
    data = pathlib.Path(dll_path).read_bytes()
    if len(data) < FOOTER_SIZE:
        raise ReshellError("文件太短，不像打过 payload 的插件 DLL: %s" % dll_path)
    footer = data[-FOOTER_SIZE:]
    if footer[:8] != MAGIC:
        raise ReshellError(
            "找不到 footer 魔数（该 DLL 不是本 SDK 打的包，或尾部被改过）: %s" % dll_path)
    version, offset, length, _reserved = struct.unpack("<IQQI", footer[8:])
    if version != 1:
        raise ReshellError("footer 版本不支持: %d（本工具只认 1）" % version)
    end = offset + length
    if offset <= 0 or end > len(data) - FOOTER_SIZE:
        raise ReshellError(
            "footer 记录的 payload 区间越界: offset=%d len=%d 文件大小=%d"
            % (offset, length, len(data)))
    return data, data[offset:end]


def verify_zip(payload):
    try:
        with zipfile.ZipFile(io.BytesIO(payload)) as zf:
            bad = zf.testzip()
            if bad is not None:
                raise ReshellError("payload zip 里 %s 校验失败" % bad)
            return zf.namelist()
    except zipfile.BadZipFile as e:
        raise ReshellError("payload 不是有效 zip: %s" % e)


def main():
    ap = argparse.ArgumentParser(description="替换插件 DLL 里的 C++ 空壳，保留 Python payload")
    ap.add_argument("plugin_dll", help="已经打好的插件 DLL")
    ap.add_argument("--shell", default=str(DEFAULT_SHELL), help="新的 C++ 空壳 DLL（默认用 bin\\Release）")
    ap.add_argument("--out", help="输出路径（默认原地替换，并留一份 .bak）")
    ap.add_argument("--list", action="store_true", help="只列出 payload 里的文件，不改任何东西")
    args = ap.parse_args()

    plugin = pathlib.Path(args.plugin_dll).resolve()
    shell = pathlib.Path(args.shell).resolve()
    if not plugin.exists():
        raise SystemExit("插件 DLL 不存在: %s" % plugin)

    old_data, payload = read_footer(plugin)
    names = verify_zip(payload)

    if args.list:
        print("payload 文件数: %d，共 %d 字节" % (len(names), len(payload)))
        for n in names:
            print("   ", n)
        return 0

    if not shell.exists():
        raise SystemExit("空壳 DLL 不存在: %s" % shell)
    if shell.stat().st_size >= len(old_data) and shell.samefile(plugin):
        raise SystemExit("空壳和插件是同一个文件，拒绝原地套壳")

    new_shell = shell.read_bytes()
    if new_shell[:2] != b"MZ":
        raise SystemExit("指定的空壳不是 PE 文件: %s" % shell)
    if MAGIC in new_shell[-FOOTER_SIZE:] and new_shell.endswith(MAGIC):
        raise SystemExit("指定的空壳自己已经带 payload 了，请用纯净的空壳 DLL")

    out = pathlib.Path(args.out).resolve() if args.out else plugin
    in_place = (out == plugin)

    footer = MAGIC + struct.pack("<IQQI", 1, len(new_shell), len(payload), 0)
    blob = new_shell + payload + footer

    if in_place:
        backup = plugin.with_suffix(plugin.suffix + ".bak")
        shutil.copy2(plugin, backup)
        print("已备份:", backup)

    tmp = out.with_name(out.name + ".tmp")
    tmp.write_bytes(blob)
    tmp.replace(out)

    print("换壳完成:", out)
    print("  新空壳:", shell, "(%d 字节)" % len(new_shell))
    print("  payload:", len(payload), "字节 /", len(names), "个文件")
    print("  产物大小:", len(blob), "字节（原 %d 字节）" % len(old_data))
    return 0


if __name__ == "__main__":
    sys.exit(main())
