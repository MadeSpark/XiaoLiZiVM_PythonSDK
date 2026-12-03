#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""根据《类模块_corn.txt》生成/校验 PythonSDK 的参数宽度签名表。

背景（2026-12 修复）:
  xlz_sdk.py 旧版把所有 Python int 都打包成 i64（8 字节），
  而 SDK 里大量参数是 整数型/逻辑型/文本型/参考（4 字节），
  导致 stdcall 栈错位 → 宿主 API 内部读到野指针 → 0x00000000 访问违例。

本脚本以易语言「类模块」声明为唯一事实来源，生成两份制品：
  1) PythonSDK/xlz_api_signatures.h    —— 给 compat 外壳做二次校验
  2) xlz_sdk.py 中 <<SIG_BEGIN ... SIG_END>> 之间的 _SIGS 表

用法:
  python tools/gen_signatures.py            # 校验（有漂移则退出码 1）
  python tools/gen_signatures.py --write     # 覆盖写入
  python tools/gen_signatures.py --print     # 只打印解析结果
"""
from __future__ import annotations

import argparse
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))      # ...\PythonSDK\tools
PY_ROOT = os.path.dirname(HERE)                       # ...\PythonSDK
SDK_ROOT = os.path.dirname(PY_ROOT)                   # ...\XiaoLiZiVM_PythonSDK
CORN_TXT = os.path.join(SDK_ROOT, "1_SDK及模板", "cornsdk6.0.7_免打包版", "类模块_corn.txt")
PY_SDK = os.path.join(PY_ROOT, "Demo_TemplatePlugin", "xlz_sdk.py")
OUT_H = os.path.join(PY_ROOT, "xlz_api_signatures.h")

SIG_BEGIN = "# <<SIG_BEGIN"
SIG_END = "# <<SIG_END"

# 易语言类型 → 打包宽度码
#   L = 长整数型  (8 字节, 两个 DWORD)
#   I = 整数型    (4 字节)
#   B = 逻辑型    (4 字节)
#   S = 文本型    (4 字节指针)
#   P = 参考/数组/字节集/自定义数据类型 (4 字节指针)
WIDTH_BY_TYPE = {
    "长整数型": "L",
    "整数型": "I",
    "逻辑型": "B",
    "文本型": "S",
    "字节集": "P",
    "小数型": "I",
    "双精度小数型": "L",
    "短整数型": "I",
    "字节型": "I",
    "日期时间型": "L",
    "子程序指针": "P",
    "指针": "P",
}
RET_BY_TYPE = {
    "文本型": "S",
    "整数型": "I",
    "长整数型": "L",
    "逻辑型": "B",
    "": "V",
}


def code_of(ptype: str, flags: str) -> str:
    # 参考/数组一律按指针(4 字节)传入
    if "参考" in flags or "数组" in flags:
        return "P"
    if ptype in WIDTH_BY_TYPE:
        return WIDTH_BY_TYPE[ptype]
    # 自定义数据类型（群信息/群成员信息...）按结构体地址(4 字节)传入
    return "P"


def parse_corn(path: str) -> dict:
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()
    out = {}
    cur = None
    for i, raw in enumerate(lines):
        t = raw.strip()
        m = re.match(r"^\.子程序\s+([^,]+),\s*([^,]*)(?:,\s*(.*))?$", t)
        if m:
            cur = m.group(1).strip()
            out[cur] = {"line": i + 1, "ret": m.group(2).strip(), "params": []}
            continue
        if cur:
            pm = re.match(r"^\.参数\s+([^,]+),\s*([^,]*)(?:,\s*([^,]*))?(?:,\s*(.*))?$", t)
            if pm:
                out[cur]["params"].append(
                    {"name": pm.group(1).strip(), "type": pm.group(2).strip(), "flags": (pm.group(3) or "").strip()}
                )
            elif re.match(r"^\.(子程序|版本|程序集|数据类型|局部变量)", t):
                cur = None
    return out


def names_used_by_py(path: str) -> list:
    with open(path, "r", encoding="utf-8") as f:
        src = f.read()
    seen = []
    for m in re.finditer(r'_call_(?:utf8|u32|void)\(\s*"([^"]+)"', src):
        n = m.group(1)
        if n not in seen:
            seen.append(n)
    return seen


def build_table() -> list:
    routines = parse_corn(CORN_TXT)
    rows = []
    missing = []
    for name in names_used_by_py(PY_SDK):
        r = routines.get(name)
        if not r:
            missing.append(name)
            continue
        codes = "".join(code_of(p["type"], p["flags"]) for p in r["params"])
        ret = RET_BY_TYPE.get(r["ret"], "V")
        rows.append((name, codes, ret, r["line"]))
    if missing:
        raise SystemExit("类模块_corn.txt 里找不到这些 API：%s" % ", ".join(missing))
    return rows


def render_py_block(rows: list) -> str:
    w = max(len(n) for n, _, _, _ in rows)
    lines = [SIG_BEGIN + " 由 tools/gen_signatures.py 生成，取自 类模块_corn.txt，勿手改 " + "-" * 8]
    lines.append("_SIGS = {")
    for name, codes, ret, line in rows:
        pad = " " * (w - len(name))
        lines.append('    "%s":%s ("%s", "%s"),  # L%d' % (name, pad, codes, ret, line))
    lines.append("}")
    lines.append(SIG_END)
    return "\n".join(lines)


def render_header(rows: list) -> str:
    def esc(s: str) -> str:
        return "".join("\\x%02X" % b for b in s.encode("utf-8"))

    out = []
    out.append("// 由 tools/gen_signatures.py 生成，取自 类模块_corn.txt，勿手改")
    out.append("#pragma once")
    out.append("")
    out.append("namespace xlz")
    out.append("{")
    out.append("\t// 参数宽度码: L=长整数型(8) I=整数型(4) B=逻辑型(4) S=文本型(4) P=参考/数组/指针(4)")
    out.append("\t// 注意：表中不含 pluginkey，桥接层总是先压入 pluginkey。")
    out.append("\tstruct ApiSig")
    out.append("\t{")
    out.append("\t\tconst char* name; // UTF-8 中文 API 名")
    out.append("\t\tconst char* args; // 参数宽度码（不含 pluginkey）")
    out.append("\t\tchar ret;         // V/I/L/B/S")
    out.append("\t};")
    out.append("")
    out.append("\tstatic const ApiSig kApiSigs[] = {")
    for name, codes, ret, line in rows:
        out.append('\t\t{ "%s", "%s", \'%s\' }, // L%d' % (esc(name), codes, ret, line))
    out.append("\t};")
    out.append("\tstatic const int kApiSigCount = %d;" % len(rows))
    out.append("")
    out.append("\t// 按名称查签名（找不到返回 nullptr）")
    out.append("\tinline const ApiSig* FindApiSig(const char* name)")
    out.append("\t{")
    out.append("\t\tif (name == nullptr || *name == 0) return nullptr;")
    out.append("\t\tfor (int i = 0; i < kApiSigCount; ++i)")
    out.append("\t\t{")
    out.append("\t\t\tconst char* a = kApiSigs[i].name;")
    out.append("\t\t\tconst char* b = name;")
    out.append("\t\t\twhile (*a && *a == *b) { ++a; ++b; }")
    out.append("\t\t\tif (*a == 0 && *b == 0) return &kApiSigs[i];")
    out.append("\t\t}")
    out.append("\t\treturn nullptr;")
    out.append("\t}")
    out.append("}")
    out.append("")
    return "\n".join(out)


def splice_py(block: str, write: bool) -> bool:
    with open(PY_SDK, "r", encoding="utf-8") as f:
        src = f.read()
    i = src.find(SIG_BEGIN)
    j = src.find(SIG_END)
    if i < 0 or j < 0:
        raise SystemExit("xlz_sdk.py 缺少 %s / %s 标记" % (SIG_BEGIN, SIG_END))
    j += len(SIG_END)
    new = src[:i] + block + src[j:]
    if new == src:
        return True
    if write:
        with open(PY_SDK, "w", encoding="utf-8", newline="\n") as f:
            f.write(new)
    return False


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--write", action="store_true", help="覆盖写入制品")
    ap.add_argument("--print", dest="do_print", action="store_true", help="打印解析结果")
    args = ap.parse_args()

    rows = build_table()
    if args.do_print:
        for name, codes, ret, line in rows:
            print("%-24s ret=%s args=%s  (L%d)" % (name, ret, codes, line))

    py_block = render_py_block(rows)
    header = render_header(rows)

    py_ok = splice_py(py_block, args.write)

    h_ok = True
    old_h = None
    if os.path.exists(OUT_H):
        with open(OUT_H, "r", encoding="utf-8") as f:
            old_h = f.read()
    h_ok = (old_h == header)
    if not h_ok and args.write:
        with open(OUT_H, "w", encoding="utf-8", newline="\n") as f:
            f.write(header)
        h_ok = True

    total = sum(len(c) for _, c, _, _ in rows)
    print("签名条数: %d, 参数总数: %d" % (len(rows), total))
    print("xlz_sdk.py  _SIGS: %s" % ("一致" if py_ok else ("已更新" if args.write else "不一致")))
    print("xlz_api_signatures.h: %s" % ("一致" if h_ok else ("已更新" if args.write else "不一致")))
    if py_ok and h_ok:
        return 0
    return 0 if args.write else 1


if __name__ == "__main__":
    sys.exit(main())
