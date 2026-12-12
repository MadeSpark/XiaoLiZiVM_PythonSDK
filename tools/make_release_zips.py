# -*- coding: utf-8 -*-
"""打包 GitHub 发行版的两个 zip（规范见 docs/发行版规范.md）。

用法（在 SDK 根目录）：

    python tools/make_release_zips.py --date 2026-12-12 --out ../../发布包/py-v2.2

产出：

    XiaoLiZiVM_PythonSDK_Releases_<date>.zip   作者成品包：Releases 目录 12 个文件，zip 根下直接是 README.md / template / tools
    XiaoLiZiVM_PythonSDK_source_<date>.zip     源码包：git archive HEAD，剔除第三方依赖二进制
    RELEASE_MANIFEST.json                      两个包的字节数 / SHA256 / 条目数，发版时贴进 release 说明

源码包必须剔除依赖：Pillow 的 PIL 目录与 dist-info 目录共 240 个文件、约 25.9 MB，
README.md 已写清怎么装（cp314t 轮子），用户构建 Demo 时自己下载即可。
"""

from __future__ import annotations

import argparse
import datetime
import hashlib
import io
import json
import pathlib
import subprocess
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
RELEASES = ROOT / "Releases"

DEP_DIRS = ("PIL",)
DEP_SUFFIXES = (".dist-info",)
FORBIDDEN = (".git", "Releases", "_dist", "__pycache__", ".vs", ".idea")


def log(msg):
    print(msg, flush=True)


def parts(name):
    return name.split("/")


def is_dep(name):
    return any(p in DEP_DIRS or p.endswith(DEP_SUFFIXES) for p in parts(name)[:-1])


def is_forbidden(name):
    return any(p in FORBIDDEN for p in parts(name))


def sha256(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def info_for(name, stamp):
    zi = zipfile.ZipInfo(name, date_time=stamp)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.external_attr = 0o644 << 16
    return zi


def zip_dir(src, dst, stamp):
    files = sorted(p for p in src.rglob("*") if p.is_file())
    raw = 0
    with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for p in files:
            zf.writestr(info_for(p.relative_to(src).as_posix(), stamp), p.read_bytes())
            raw += p.stat().st_size
    return len(files), raw


def zip_source(dst, stamp):
    blob = subprocess.run(["git", "-C", str(ROOT), "archive", "--format=zip", "HEAD"],
                          capture_output=True, check=True).stdout
    src = zipfile.ZipFile(io.BytesIO(blob))
    kept = dropped = dropped_bytes = 0
    with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for info in src.infolist():
            if info.is_dir():
                continue
            name = info.filename
            if is_forbidden(name):
                raise SystemExit("源码包里出现禁止的路径：" + name)
            if is_dep(name):
                dropped += 1
                dropped_bytes += info.file_size
                continue
            zf.writestr(info_for(name, stamp), src.read(name))
            kept += 1
    return kept, dropped, dropped_bytes


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--date", default=datetime.date.today().isoformat())
    ap.add_argument("--out", default="")
    args = ap.parse_args()
    out = pathlib.Path(args.out).resolve() if args.out else ROOT / "_dist"
    out.mkdir(parents=True, exist_ok=True)

    if not RELEASES.is_dir():
        raise SystemExit("缺少 Releases 目录，先跑 python tools/rebuild_all.py --releases-only")
    shell = RELEASES / "tools" / "XiaoLiZiVM_PythonCompat.dll"
    if not shell.is_file():
        raise SystemExit("缺少 Releases/tools/XiaoLiZiVM_PythonCompat.dll")
    readme = (RELEASES / "README.md").read_text(encoding="utf-8")
    if str(shell.stat().st_size) not in readme:
        raise SystemExit("Releases/README.md 与空壳大小不一致，先跑 rebuild_all.py --releases-only")

    # 固定条目时间戳，保证同样的内容 + 同样的日期 → 同样的字节（manifest 的 sha256 才有意义）
    y, m, d = (int(x) for x in args.date.split("-"))
    stamp = (y, m, d, 0, 0, 0)

    rel_zip = out / ("XiaoLiZiVM_PythonSDK_Releases_" + args.date + ".zip")
    src_zip = out / ("XiaoLiZiVM_PythonSDK_source_" + args.date + ".zip")
    rel_count, rel_raw = zip_dir(RELEASES, rel_zip, stamp)
    kept, dropped, dropped_bytes = zip_source(src_zip, stamp)

    with zipfile.ZipFile(src_zip) as zf:
        bad = [n for n in zf.namelist() if is_dep(n)]
    if bad:
        raise SystemExit("源码包仍含依赖：" + str(bad[:3]))

    manifest = {
        "date": args.date,
        "shell": {"size": shell.stat().st_size, "sha256": sha256(shell)},
        "releases": {"file": rel_zip.name, "size": rel_zip.stat().st_size,
                     "sha256": sha256(rel_zip), "entries": rel_count, "uncompressed": rel_raw},
        "source": {"file": src_zip.name, "size": src_zip.stat().st_size,
                   "sha256": sha256(src_zip), "entries": kept,
                   "dependency_entries_dropped": dropped,
                   "dependency_bytes_dropped": dropped_bytes},
    }
    (out / "RELEASE_MANIFEST.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")

    log("[Releases] " + rel_zip.name + "  " + str(manifest["releases"]["size"]) + " 字节  条目 " + str(rel_count))
    log("           空壳 " + str(shell.stat().st_size) + " 字节  SHA256 " + manifest["shell"]["sha256"][:16].upper())
    log("[source  ] " + src_zip.name + "  " + str(manifest["source"]["size"]) + " 字节  条目 " + str(kept)
        + "（剔除依赖 " + str(dropped) + " 个 / " + str(dropped_bytes) + " 字节）")
    log("[manifest] " + str(out / "RELEASE_MANIFEST.json"))
    log("")
    log("上传：gh release upload <tag> " + rel_zip.name + " " + src_zip.name)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
