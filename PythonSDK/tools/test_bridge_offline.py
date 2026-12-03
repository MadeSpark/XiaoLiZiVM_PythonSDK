# -*- coding: utf-8 -*-
"""离线自检：不需要框架宿主，直接加载 compat 外壳 DLL 校验全部封装。

覆盖三件事：
  1. 外壳协议版本是 2，诊断导出齐全；
  2. xlz_sdk.py 里每个 API 封装压出来的参数串，都能通过外壳的宽度校验
     （宽度/个数与 类模块_corn.txt 不一致时，这里会报错并指出是哪个 API）；
  3. v1 参数串仍然被接受（向后兼容），带 | 和 : 的字符串走长度前缀不串位。

用法：
    python tools/test_bridge_offline.py [DLL路径]
不传 DLL 路径时用 bin\\Release\\XiaoLiZiVM_PythonCompat.dll。
"""
import inspect
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PY_ROOT = os.path.dirname(HERE)
SDK_ROOT = os.path.dirname(PY_ROOT)
DEFAULT_DLL = os.path.join(PY_ROOT, "bin", "Release", "XiaoLiZiVM_PythonCompat.dll")
sys.path.insert(0, os.path.join(PY_ROOT, "Demo_TemplatePlugin"))

import xlz_sdk  # noqa: E402

FAILED = []


def fail(msg):
    FAILED.append(msg)
    print("  [FAIL] " + msg)


NUM_SUFFIX = ("_id", "_uin", "_type", "_count", "_size", "_seq", "_uin_",
              "uin", "type", "count", "size", "seq", "index", "num")
TEXT_SUFFIX = ("_utf8", "_url", "_text", "_msg", "_message", "_json", "_path",
               "_content", "_data", "_str", "message", "text", "content",
               "json", "url", "data", "path", "str")


def dummy_for(name):
    n = name.lower()
    if "ptr" in n:
        return None                      # 交给封装自己分配临时缓冲
    if "pic" in n or "bytes" in n:
        return b"\x00"
    if n.startswith("is_") or n in ("anonymous", "no_wait", "force", "enabled"):
        return True
    if n.endswith(NUM_SUFFIX):
        return 1
    if n.endswith(TEXT_SUFFIX):
        return "x"
    return 1


SKIP = {"output_log", "send_group_message", "upload_group_image", "set_async",
        "reset_temp_strings", "set_debug", "has_api", "validate_call"}


def main():
    dll = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_DLL
    if not os.path.exists(dll):
        print("找不到 DLL: " + dll)
        return 2
    print("外壳: " + dll)
    bridge = xlz_sdk.Bridge(dll)
    print("协议版本: %d" % bridge.protocol)
    if bridge.protocol < 2:
        fail("外壳协议版本是 %d，需要 2（DLL 太旧或没重新编译）" % bridge.protocol)
        return 1

    for attr in ("_validate", "_has_api", "_get_err_code", "_set_debug"):
        if getattr(bridge, attr) is None:
            fail("缺少导出 " + attr)

    # ── 1. 逐个封装：压栈必须通过外壳的宽度校验 ──────────────────
    limit = xlz_sdk.E_NO_API_ADDRESS
    print("\n[1] 逐个封装校验（期望错误码 = %d 未注册地址，说明参数串本身合格）" % limit)
    total = 0
    for name, member in sorted(vars(xlz_sdk.Bridge).items()):
        if name.startswith("_") or name in SKIP:
            continue
        if not callable(member):
            continue
        try:
            sig = inspect.signature(member)
            args = []
            for pname, p in list(sig.parameters.items())[1:]:
                if p.default is not inspect.Parameter.empty:
                    continue
                args.append(dummy_for(pname))
        except (TypeError, ValueError):
            continue
        total += 1
        try:
            getattr(bridge, name)(*args)
        except xlz_sdk.XLZApiError as e:
            fail("%s 抛错: %s" % (name, e))
            continue
        except Exception as e:  # noqa: BLE001
            fail("%s 异常: %r" % (name, e))
            continue
        code = bridge.last_error_code
        if code != limit:
            fail("%s -> code=%d (%s) %s" % (name, code,
                                            xlz_sdk._ERROR_TEXT.get(code, "?"),
                                            bridge.last_error_text))
    print("  共 %d 个封装，失败 %d 个" % (total, len(FAILED)))

    # ── 2. 宽度映射：int 按声明宽度编码（D1 的回归测试）──────────
    print("\n[2] 声明宽度映射")
    packed = bridge._pack("撤回消息_群聊", (1, 2, 3, 4))
    want = "i64:1|i64:2|i64:3|i32:4"
    print("  _pack(撤回消息_群聊) = " + packed)
    if packed != want:
        fail("撤回消息_群聊 编码应为 %s，实际 %s" % (want, packed))
    if bridge.validate_call("撤回消息_群聊", 1, 2, 3, 4) is not None:
        fail("撤回消息_群聊 校验未通过: %s" % bridge.validate_call("撤回消息_群聊", 1, 2, 3, 4))

    # ── 3. 个数不符必须报错（D1 的另一种形态）───────────────────
    print("\n[3] 参数个数校验")
    err = bridge.validate_call("取框架QQ", 1)
    print("  validate_call(取框架QQ, 1) = %r" % (err,))
    if not err or "个数" not in err:
        fail("参数个数不符时应该报错，实际 %r" % (err,))
    if bridge.validate_call("取框架QQ") is not None:
        fail("取框架QQ 无参校验未通过")

    # ── 4. 字符串里的 | 和 : 不能串位 ─────────────────────────
    print("\n[4] 特殊字符")
    tricky = "a|b:c" + "中" * 3
    packed = bridge._pack("取群名片", (1, 2, 3))
    print("  普通串: " + packed)
    err = bridge.validate_call("创建网络文件路径", 1, tricky)
    print("  validate_call(创建网络文件路径, 1, %r) = %r" % (tricky, err))
    if err is not None:
        fail("含 | 和 : 的字符串校验失败: %s" % err)

    # ── 5. v1 参数串（老插件可能还在用）仍然被接受 ──────────────
    print("\n[5] v1 兼容")
    api = "创建网络文件路径".encode("utf-8")
    err = bridge._validate(api, b"i64:1|s:abc")
    print("  v1 'i64:1|s:abc' -> %r" % (err,))
    if err is not None:
        fail("v1 参数串不再被接受: %r" % (err,))
    err = bridge._validate(api, b"s:abc|i64:1")
    print("  v1 宽度错位 's:abc|i64:1' -> %s"
          % (err.decode("utf-8", "replace") if isinstance(err, bytes) else err))
    if err is None:
        fail("宽度错位的 v1 参数串应该被拒绝")

    print("\n结果: " + ("全部通过" if not FAILED else "%d 项失败" % len(FAILED)))
    return 0 if not FAILED else 1


if __name__ == "__main__":
    sys.exit(main())
