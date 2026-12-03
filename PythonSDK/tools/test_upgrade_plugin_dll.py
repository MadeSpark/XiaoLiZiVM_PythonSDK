# -*- coding: utf-8 -*-
"""upgrade_plugin_dll.py 的自测：造一个「老 payload + 老空壳」的假插件，升级后逐项断言。"""
import ctypes, io, pathlib, struct, sys, zipfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import upgrade_plugin_dll as U

SDK = HERE.parent
DEMO = SDK / "bin" / "Release" / "关键词回复_Python.dll"
TEST = HERE / "_up_test2.dll"
TEMPLATE_SDK = SDK / "Demo_TemplatePlugin" / "xlz_sdk.py"


def make_degraded(src, dst):
    """把 payload 里的 xlz_sdk.py 换成一个老版占位，模拟「已经发布出去的旧插件」。"""
    data, shell_size, payload = U.read_layout(src)
    old = U.read_layout(src)[2]
    src_zip = zipfile.ZipFile(io.BytesIO(old))
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for info in src_zip.infolist():
            if info.filename == "xlz_sdk.py":
                z.writestr(info.filename, b"# OLD SDK v1 stub\n")
            else:
                z.writestr(info.filename, src_zip.read(info.filename))
    p = out.getvalue()
    dst.write_bytes(data[:shell_size] + p + U.build_footer(len(p), shell_size))


def payload_of(path):
    return U.read_layout(path)[2]


def main():
    assert DEMO.is_file(), DEMO
    make_degraded(DEMO, TEST)
    before = {i.filename: zipfile.ZipFile(io.BytesIO(payload_of(TEST))).read(i.filename)
              for i in zipfile.ZipFile(io.BytesIO(payload_of(TEST))).infolist()}
    assert before["xlz_sdk.py"] == b"# OLD SDK v1 stub\n", "造的假插件不对"

    rc = U.main([str(TEST)])
    print("[1] 升级返回码:", rc)
    assert rc == 0

    after = {i.filename: zipfile.ZipFile(io.BytesIO(payload_of(TEST))).read(i.filename)
             for i in zipfile.ZipFile(io.BytesIO(payload_of(TEST))).infolist()}
    print("[2] xlz_sdk.py 已换成新版:", after["xlz_sdk.py"] == TEMPLATE_SDK.read_bytes())
    print("    plugin_main.py 未被改动 :", after["plugin_main.py"] == before["plugin_main.py"])
    assert after["xlz_sdk.py"] == TEMPLATE_SDK.read_bytes()
    assert after["plugin_main.py"] == before["plugin_main.py"]

    import subprocess
    KW = dict(capture_output=True, text=True, encoding="utf-8", errors="replace")
    probe = ("import ctypes,sys;"
             "d=ctypes.WinDLL(sys.argv[1]);"
             "print(d.XLZ_Bridge_GetVersion())")
    ver = int(subprocess.run([sys.executable, "-c", probe, str(TEST)],
                             **KW, check=True).stdout.strip())
    print("[3] 升级后 DLL 能加载，协议版本: 0x%08X (主版本 %d)" % (ver, ver >> 16))
    assert (ver >> 16) == 2

    bak = pathlib.Path(str(TEST) + ".bak")
    bak_payload = {i.filename: zipfile.ZipFile(io.BytesIO(payload_of(bak))).read(i.filename)
                   for i in zipfile.ZipFile(io.BytesIO(payload_of(bak))).infolist()}
    print("[4] 备份里仍是老 payload:", bak_payload["xlz_sdk.py"] == b"# OLD SDK v1 stub\n")
    assert bak_payload["xlz_sdk.py"] == b"# OLD SDK v1 stub\n"

    # 二次运行不应破坏第一次的备份
    rc2 = U.main([str(TEST)])
    assert rc2 == 0
    bak2 = {i.filename: zipfile.ZipFile(io.BytesIO(payload_of(bak))).read(i.filename)
            for i in zipfile.ZipFile(io.BytesIO(payload_of(bak))).infolist()}
    print("[5] 二次升级保留了最早的备份:", bak2["xlz_sdk.py"] == b"# OLD SDK v1 stub\n")
    assert bak2["xlz_sdk.py"] == b"# OLD SDK v1 stub\n"

    # [6] 换进去的 xlz_sdk.py 真的按签名推导宽度了（老版会把 4 个参数全当 i64）
    child = (
        "import io,sys,tempfile,zipfile;"
        "sys.path.insert(0,sys.argv[2]);"
        "import upgrade_plugin_dll as U;"
        "d=tempfile.mkdtemp();"
        "zipfile.ZipFile(io.BytesIO(U.read_layout(sys.argv[1])[2])).extractall(d);"
        "sys.path.insert(0,d);"
        "import xlz_sdk;"
        "b=xlz_sdk.Bridge(sys.argv[1]);"
        "print(b.protocol);"
        "print(b._pack('撤回消息_群聊',(1,2,3,4)))"
    )
    got = subprocess.run([sys.executable, "-c", child, str(TEST), str(HERE)],
                         **KW, check=True).stdout.strip().splitlines()
    print("[6] payload 里 xlz_sdk 的协议/宽度推导:", got)
    assert int(got[0]) == 2, got
    assert got[1] == "i64:1|i64:2|i64:3|i32:4", got[1]

    # [7] 把 tools/ + template/ 整体拷到别处（就是 Releases\ 的布局）也能用
    import shutil, tempfile
    reloc = pathlib.Path(tempfile.mkdtemp(prefix="xlz_reloc_"))
    bare = pathlib.Path(tempfile.mkdtemp(prefix="xlz_bare_"))
    try:
        (reloc / "tools").mkdir()
        (reloc / "template").mkdir()
        for name in ("upgrade_plugin_dll.py", "upgrade_plugin_dll.ps1", "一键修复插件DLL.bat"):
            shutil.copy2(HERE / name, reloc / "tools" / name)
        shutil.copy2(SDK / "bin" / "Release" / "XiaoLiZiVM_PythonCompat.dll",
                     reloc / "tools" / "XiaoLiZiVM_PythonCompat.dll")
        for name in ("xlz_sdk.py", "xlz_constants.py"):
            shutil.copy2(SDK / "Demo_TemplatePlugin" / name, reloc / "template" / name)

        dll = reloc / "plugins" / "Old.dll"
        dll.parent.mkdir()
        make_degraded(DEMO, dll)
        r7 = subprocess.run([sys.executable, str(reloc / "tools" / "upgrade_plugin_dll.py"), str(dll)],
                            **KW)
        print("[7] 工具拷到别处（Releases 布局）后升级返回码:", r7.returncode)
        assert r7.returncode == 0, r7.stdout + r7.stderr
        new7 = {i.filename: zipfile.ZipFile(io.BytesIO(payload_of(dll))).read(i.filename)
                for i in zipfile.ZipFile(io.BytesIO(payload_of(dll))).infolist()}
        assert new7["xlz_sdk.py"] == TEMPLATE_SDK.read_bytes(), "拷走以后换进去的不是新版"

        # [8] 只拷 tools/、不带 template/ —— 必须给中文的「怎么修」提示，而不是 traceback
        for name in ("upgrade_plugin_dll.py", "XiaoLiZiVM_PythonCompat.dll"):
            shutil.copy2(reloc / "tools" / name, bare / name)
        dll8 = bare / "Old.dll"
        make_degraded(DEMO, dll8)
        r8 = subprocess.run([sys.executable, str(bare / "upgrade_plugin_dll.py"), str(dll8)],
                            **KW)
        ok8 = r8.returncode == 1 and "找不到新版" in r8.stderr and "Traceback" not in r8.stderr
        print("[8] 只拷 tools/ 时的报错是否友好:", ok8)
        if not ok8:
            print(r8.stdout, r8.stderr)
        assert ok8
    finally:
        shutil.rmtree(reloc, ignore_errors=True)
        shutil.rmtree(bare, ignore_errors=True)

    print("\n结果: 全部通过")
    return 0


if __name__ == "__main__":
    try:
        code = main()
    finally:
        for p in (TEST, pathlib.Path(str(TEST) + ".bak"), pathlib.Path(str(TEST) + ".tmp")):
            p.unlink(missing_ok=True)
    sys.exit(code)
