# -*- coding: utf-8 -*-
r"""
小栗子虚拟机 Python 插件 SDK —— 与 XiaoLiZiVM_PythonCompat.dll 的桥接层

协议版本
--------
v1（旧外壳）: 参数串 "类型:值|类型:值"，外壳不校验宽度。
v2（2026-12 起）:
    * 新增 XLZ_Bridge_GetVersion / GetLastErrorCode / GetLastErrorText /
      ValidateCall / HasApi / SetDebug 导出；
    * 外壳按 类模块_corn.txt 的签名二次校验参数宽度，宽度不符直接拒绝调用
      （绝不再带着错位的栈去 call 宿主 API —— 那正是 reading 0x00000000 的来源）；
    * 外壳用 SEH 兜住宿主 API 的访问违例，把异常码写进 last error；
    * 文本参数用 "s<字节数>:<内容>" 长度前缀，内容里含 | 或 \ 也不会错位。

本文件对 v1 外壳保持兼容：探测不到新导出时自动降级，行为与旧版一致。
"""

import ctypes
import threading
from concurrent.futures import ThreadPoolExecutor

BRIDGE_PROTOCOL_VERSION = 2

# ── 错误码（与 plugin.cpp 的 XLZ_E_* 保持一致）──
E_OK = 0
E_NO_API_ADDRESS = 1      # apidata 里没有该 API 的地址（无权限/框架版本不支持）
E_ARG_LAYOUT = 2          # 参数宽度或个数与 类模块_corn.txt 不符
E_HOST_ACCESS_VIOLATION = 3  # 宿主 API 内部访问违例（已被 SEH 捕获）
E_HOST_EXCEPTION = 4      # 宿主 API 抛出的其它 SEH 异常
E_BAD_ARGS_STRING = 5     # 参数串本身无法解析
E_EMPTY_RETURN = 6        # 调用成功但返回空（多见于适配器 empty response）
E_INVALID_ARG = 7         # Python 侧入参非法（越界/类型不符）

_ERROR_TEXT = {
    E_OK: "成功",
    E_NO_API_ADDRESS: "宿主 apidata 中没有该 API 的地址（无权限或框架版本不支持）",
    E_ARG_LAYOUT: "参数宽度/个数与 类模块_corn.txt 不符",
    E_HOST_ACCESS_VIOLATION: "宿主 API 内部访问违例（已捕获，未崩溃）",
    E_HOST_EXCEPTION: "宿主 API 抛出 SEH 异常（已捕获）",
    E_BAD_ARGS_STRING: "参数串无法解析",
    E_EMPTY_RETURN: "调用成功但返回为空",
    E_INVALID_ARG: "入参非法",
}


class XLZApiError(RuntimeError):
    """桥接层错误。code 见 E_* 常量。"""

    def __init__(self, api, code, detail=""):
        self.api = api
        self.code = code
        self.detail = detail
        msg = "%s: %s (code=%d)" % (api or "<sdk>", _ERROR_TEXT.get(code, "未知错误"), code)
        if detail:
            msg += " " + detail
        super().__init__(msg)


class Ptr:
    """显式指针参数：原样按 4 字节压栈（用于 参考/数组/字节集 等出参）。"""

    __slots__ = ("value",)

    def __init__(self, value=0):
        self.value = int(value or 0)

    def __int__(self):
        return self.value

    def __repr__(self):
        return "Ptr(0x%X)" % (self.value & 0xFFFFFFFF)


def _is_ptr(v):
    return isinstance(v, (Ptr, ctypes.c_void_p))


def _ptr_value(v):
    if isinstance(v, Ptr):
        return v.value
    if isinstance(v, ctypes.c_void_p):
        return int(v.value or 0)
    if v is None:
        return 0
    return int(v)


# ── 线程池（可选，供插件把阻塞调用挪出回调线程）──
_EXECUTOR = None
_EXECUTOR_LOCK = threading.Lock()


def _get_executor():
    global _EXECUTOR
    if _EXECUTOR is None:
        with _EXECUTOR_LOCK:
            if _EXECUTOR is None:
                _EXECUTOR = ThreadPoolExecutor(max_workers=8, thread_name_prefix="xlz-worker")
    return _EXECUTOR


def run_in_thread(fn, *args, **kwargs):
    """把阻塞型 API 调用丢到工作线程，返回 concurrent.futures.Future。"""
    return _get_executor().submit(fn, *args, **kwargs)


def spawn(fn, *args, **kwargs):
    """兼容旧名，等价 run_in_thread。"""
    return run_in_thread(fn, *args, **kwargs)


def shutdown_threads(wait=True):
    global _EXECUTOR
    with _EXECUTOR_LOCK:
        if _EXECUTOR is not None:
            _EXECUTOR.shutdown(wait=wait)
            _EXECUTOR = None


# <<SIG_BEGIN 由 tools/gen_signatures.py 生成，取自 类模块_corn.txt，勿手改 --------
_SIGS = {
    "发送好友消息":         ("LLSPP", "S"),  # L56
    "取框架QQ":          ("", "S"),  # L407
    "取群列表":           ("LP", "I"),  # L423
    "取群成员列表":         ("LLP", "I"),  # L432
    "发送群临时消息":        ("LLLSPP", "S"),  # L79
    "发送群json消息":      ("LLSB", "S"),  # L154
    "上传好友图片":         ("LLBPIIBS", "S"),  # L165
    "上传好友语音":         ("LLISPI", "S"),  # L203
    "上传群语音":          ("LLISPI", "S"),  # L220
    "上传群文件":          ("LLSS", "S"),  # L734
    "取管理层列表":         ("LL", "S"),  # L453
    "取群名片":           ("LLL", "S"),  # L462
    "设置群名片":          ("LLLS", "S"),  # L346
    "取昵称_从缓存":        ("S", "S"),  # L357
    "强制取昵称":          ("LS", "S"),  # L365
    "取好友文件下载地址":      ("LSS", "S"),  # L1808
    "取图片下载地址":        ("SLL", "S"),  # L847
    "撤回消息_群聊":        ("LLLI", "B"),  # L650
    "禁言群成员":          ("LLLI", "B"),  # L511
    "删除群成员":          ("LLLB", "B"),  # L500
    "处理好友验证事件":       ("LLLI", "V"),  # L717
    "处理群验证事件":        ("LLLLIIS", "V"),  # L705
    "全员禁言":           ("LLB", "B"),  # L550
    "QQ点赞":           ("LL", "S"),  # L838
    "群聊打卡":           ("LL", "S"),  # L1659
    "分享音乐":           ("LLSSSSSII", "B"),  # L973
    "提取图片文字":         ("LSP", "B"),  # L1866
    "调用指定OneBot接口":   ("LSB", "S"),  # L4607
    "取群成员信息":         ("LLLP", "S"),  # L1520
    "取插件数据目录":        ("", "S"),  # L831
    "重载自身":           ("S", "V"),  # L1466
    "取插件自身版本号":       ("", "S"),  # L4426
    "取框架主窗口句柄":       ("", "I"),  # L2644
    "取QQ头像":          ("LB", "S"),  # L2533
    "取插件文件名":         ("", "S"),  # L1876
    "取框架版本":          ("", "S"),  # L1513
    "创建网络文件路径":       ("LS", "S"),  # L4617
    "取当前OneBot客户端类型": ("L", "S"),  # L4626
}
# <<SIG_END>>


class Bridge:
    """桥接对象：一个实例对应一个已加载的 compat 外壳 DLL。

    线程说明：外壳里的临时字符串池与返回值都是 thread_local 的，
    所以多线程同时调用是安全的；但 self.last_error_* 是实例级共享字段，
    多线程并发时只反映「最近一次」结果。
    """

    def __init__(self, dll_path):
        self._dll = ctypes.WinDLL(dll_path)
        self._tls = threading.local()
        self.last_error_code = E_OK
        self.last_error_text = ""
        self.last_error_api = ""
        # True 时调用失败直接抛 XLZApiError；默认 False 保持旧行为（返回 "" / 0）
        self.strict = False
        self._err_seen = {}
        self._in_complain = False

        d = self._dll
        d.XLZ_Bridge_OutputLog.argtypes = [ctypes.c_char_p]
        d.XLZ_Bridge_OutputLog.restype = None
        d.XLZ_Bridge_SendGroupMessage.argtypes = [ctypes.c_longlong, ctypes.c_longlong,
                                                  ctypes.c_char_p, ctypes.c_int]
        d.XLZ_Bridge_SendGroupMessage.restype = ctypes.c_int
        d.XLZ_Bridge_CallApiReturnUtf8.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        d.XLZ_Bridge_CallApiReturnUtf8.restype = ctypes.c_char_p
        d.XLZ_Bridge_CallApiReturnU32.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        d.XLZ_Bridge_CallApiReturnU32.restype = ctypes.c_uint32
        d.XLZ_Bridge_CallApiVoid.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        d.XLZ_Bridge_CallApiVoid.restype = None
        d.XLZ_Bridge_ResetTempStrings.argtypes = []
        d.XLZ_Bridge_ResetTempStrings.restype = None
        d.XLZ_Bridge_UploadGroupImage.argtypes = [ctypes.c_longlong, ctypes.c_longlong,
                                                  ctypes.c_int, ctypes.c_void_p, ctypes.c_int]
        d.XLZ_Bridge_UploadGroupImage.restype = ctypes.c_char_p
        d.XLZ_Bridge_SetAsync.argtypes = [ctypes.c_int]
        d.XLZ_Bridge_SetAsync.restype = None

        # v2 导出（旧外壳没有，优雅降级）
        self.protocol = 1
        self._get_err_code = getattr(d, "XLZ_Bridge_GetLastErrorCode", None)
        self._get_err_text = getattr(d, "XLZ_Bridge_GetLastErrorText", None)
        self._validate = getattr(d, "XLZ_Bridge_ValidateCall", None)
        self._has_api = getattr(d, "XLZ_Bridge_HasApi", None)
        self._set_debug = getattr(d, "XLZ_Bridge_SetDebug", None)
        if self._get_err_code is not None:
            self._get_err_code.argtypes = []
            self._get_err_code.restype = ctypes.c_uint32
        if self._get_err_text is not None:
            self._get_err_text.argtypes = []
            self._get_err_text.restype = ctypes.c_char_p
        if self._validate is not None:
            self._validate.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
            self._validate.restype = ctypes.c_char_p
        if self._has_api is not None:
            self._has_api.argtypes = [ctypes.c_char_p]
            self._has_api.restype = ctypes.c_int
        if self._set_debug is not None:
            self._set_debug.argtypes = [ctypes.c_int]
            self._set_debug.restype = None
        ver = getattr(d, "XLZ_Bridge_GetVersion", None)
        if ver is not None:
            ver.argtypes = []
            ver.restype = ctypes.c_uint32
            self.protocol = int(ver()) >> 16

    # ── 基础 ──────────────────────────────────────────────
    @staticmethod
    def _enc(s):
        if isinstance(s, bytes):
            return s
        return (s or "").encode("utf-8")

    def set_debug(self, enabled):
        """打开外壳的 debug.log（每次调用记录 API/参数宽度/地址/耗时/异常码）。"""
        if self._set_debug is not None:
            self._set_debug(1 if enabled else 0)
            return True
        return False

    def has_api(self, api):
        """宿主 apidata 里是否有该 API（等价于「当前插件有没有这个权限」）。"""
        if self._has_api is None:
            return None
        return bool(self._has_api(self._enc(api)))

    def validate_call(self, api, *args):
        """离线校验参数宽度，返回 None 表示通过，否则返回错误描述字符串。

        不抛异常——校验接口本来就是为了「先看看会不会出错」。
        """
        if self._validate is None:
            return None
        try:
            payload = self._pack(api, args)
        except XLZApiError as e:
            return str(e)
        err = self._validate(self._enc(api), self._enc(payload))
        return err.decode("utf-8", "replace") if err else None

    def _keep_buf(self, buf):
        lst = getattr(self._tls, "keep", None)
        if lst is None:
            lst = []
            self._tls.keep = lst
        lst.append(buf)
        return buf

    def _scratch(self, size=64):
        """分配一块随调用存活的临时缓冲区，返回其地址（用于 参考/数组 出参）。"""
        buf = self._keep_buf(ctypes.create_string_buffer(size))
        return ctypes.cast(buf, ctypes.c_void_p).value

    def _reset_keep(self):
        self._tls.keep = []

    def _read_error(self, api):
        if self._get_err_code is None:
            return
        self.last_error_api = api
        self.last_error_code = int(self._get_err_code())
        txt = ""
        if self._get_err_text is not None:
            t = self._get_err_text()
            if t:
                txt = t.decode("utf-8", "replace")
        self.last_error_text = txt

    def _complain(self, api):
        """失败时按 (api, code) 限流写框架日志，避免静默失败。"""
        code = self.last_error_code
        if code == E_OK or self._in_complain:
            return
        key = (api, code)
        n = self._err_seen.get(key, 0) + 1
        self._err_seen[key] = n
        if n > 3 and n % 100 != 1:
            return
        self._in_complain = True
        try:
            msg = "[XLZ SDK] %s 调用失败: %s (code=%d) %s" % (
                api, _ERROR_TEXT.get(code, "未知错误"), code, self.last_error_text)
            self._dll.XLZ_Bridge_OutputLog(msg.strip().encode("utf-8"))
        except Exception:
            pass
        finally:
            self._in_complain = False

    def _fail(self, api):
        if self.strict and self.last_error_code != E_OK:
            raise XLZApiError(api, self.last_error_code, self.last_error_text)

    # ── 参数打包（宽度感知）─────────────────────────────
    def _encode_one(self, code, a, api, idx):
        if code == "S":
            if a is None:
                return "p:0"
            if isinstance(a, str):
                b = a.encode("utf-8")
                return "s%d:%s" % (len(b), a)
            return "p:%d" % (_ptr_value(a) & 0xFFFFFFFF)
        if code == "P":
            if isinstance(a, (bytes, bytearray)):
                buf = self._keep_buf(ctypes.create_string_buffer(bytes(a), len(a)))
                return "p:%d" % (ctypes.cast(buf, ctypes.c_void_p).value & 0xFFFFFFFF)
            if isinstance(a, str):
                b = a.encode("utf-8")
                return "s%d:%s" % (len(b), a)
            return "p:%d" % (_ptr_value(a) & 0xFFFFFFFF)
        if code == "I":
            v = int(a)
            if not (-0x80000000 <= v <= 0x7FFFFFFF):
                raise XLZApiError(api, E_INVALID_ARG,
                                  "第 %d 个参数 %r 超出 整数型 范围（4 字节）" % (idx + 1, a))
            return "i32:%d" % (v & 0xFFFFFFFF if v < 0 else v)
        if code == "B":
            return "b:%d" % (1 if a else 0)
        if code == "L":
            v = int(a)
            if not (-0x8000000000000000 <= v <= 0x7FFFFFFFFFFFFFFF):
                raise XLZApiError(api, E_INVALID_ARG,
                                  "第 %d 个参数 %r 超出 长整数型 范围（8 字节）" % (idx + 1, a))
            return "i64:%d" % v
        raise XLZApiError(api, E_ARG_LAYOUT, "未知宽度码 %r" % (code,))

    @staticmethod
    def _infer(a):
        if isinstance(a, (Ptr, ctypes.c_void_p)):
            return "P"
        if isinstance(a, bool):
            return "B"
        if isinstance(a, str):
            return "S"
        if isinstance(a, (bytes, bytearray)) or a is None:
            return "P"
        if isinstance(a, int):
            return "I" if -0x80000000 <= a <= 0x7FFFFFFF else "L"
        raise XLZApiError("", E_INVALID_ARG, "不支持的参数类型 %r" % (type(a),))

    def _pack(self, api, args):
        codes = _sig_codes(api)
        if codes is None:
            # 未收录的 API：按值域推断（i32 优先），需要 8 字节请显式传
            #   ("i64", v) 形式的元组
            parts = []
            for i, a in enumerate(args):
                if isinstance(a, tuple) and len(a) == 2 and a[0] in ("i32", "i64", "b", "p", "s"):
                    parts.append(self._encode_one({"i64": "L", "i32": "I"}.get(a[0], a[0].upper()), a[1], api, i))
                else:
                    parts.append(self._encode_one(self._infer(a), a, api, i))
            return "|".join(parts)
        if len(args) != len(codes):
            raise XLZApiError(api, E_ARG_LAYOUT,
                              "参数个数不符：易语言声明 %d 个(%s)，Python 传了 %d 个"
                              % (len(codes), codes, len(args)))
        return "|".join(self._encode_one(codes[i], args[i], api, i) for i in range(len(codes)))

    # ── 三种调用形态 ────────────────────────────────────
    def _call_utf8(self, api, *args):
        self._reset_keep()
        self.last_error_code = E_OK
        self.last_error_text = ""
        payload = self._pack(api, args)
        try:
            p = self._dll.XLZ_Bridge_CallApiReturnUtf8(self._enc(api), self._enc(payload))
            self._read_error(api)
        finally:
            self._reset_keep()
        self._complain(api)
        self._fail(api)
        if not p:
            return ""
        return p.decode("utf-8", "replace")

    def _call_u32(self, api, *args):
        self._reset_keep()
        self.last_error_code = E_OK
        self.last_error_text = ""
        payload = self._pack(api, args)
        try:
            r = self._dll.XLZ_Bridge_CallApiReturnU32(self._enc(api), self._enc(payload))
            self._read_error(api)
        finally:
            self._reset_keep()
        self._complain(api)
        self._fail(api)
        return int(r)

    def _call_void(self, api, *args):
        self._reset_keep()
        self.last_error_code = E_OK
        self.last_error_text = ""
        payload = self._pack(api, args)
        try:
            self._dll.XLZ_Bridge_CallApiVoid(self._enc(api), self._enc(payload))
            self._read_error(api)
        finally:
            self._reset_keep()
        self._complain(api)
        self._fail(api)

    def reset_temp_strings(self):
        self._dll.XLZ_Bridge_ResetTempStrings()

    def set_async(self, enabled):
        """True 时宿主调用走插件内置工作线程（避免阻塞框架回调线程）。"""
        self._dll.XLZ_Bridge_SetAsync(1 if enabled else 0)

    # ── 直接由外壳实现的两个高频接口 ─────────────────────
    def output_log(self, text_utf8):
        """输出日志（直接走外壳，不经过 apidata）。"""
        self._dll.XLZ_Bridge_OutputLog(self._enc(text_utf8))

    def send_group_message(self, my_uin, group_uin, message_utf8, anonymous=False):
        """发送群消息（外壳专用导出，参数固定 4 个）。"""
        self.last_error_code = E_OK
        r = self._dll.XLZ_Bridge_SendGroupMessage(int(my_uin), int(group_uin),
                                                  self._enc(message_utf8), 1 if anonymous else 0)
        self._read_error("发送群消息")
        self._fail("发送群消息")
        return int(r)

    def upload_group_image(self, my_uin, group_uin, is_flash, pic_bytes):
        """上传群图片（外壳专用导出）。pic_bytes 必须是 bytes。"""
        data = bytes(pic_bytes)
        self.last_error_code = E_OK
        p = self._dll.XLZ_Bridge_UploadGroupImage(int(my_uin), int(group_uin),
                                                  1 if is_flash else 0,
                                                  ctypes.cast(ctypes.c_char_p(data), ctypes.c_void_p)
                                                  if data else None,
                                                  len(data))
        self._read_error("上传群图片")
        self._fail("上传群图片")
        return p.decode("utf-8", "replace") if p else ""

    # ── apidata 接口（签名来自 类模块_corn.txt）──────────
    # 发送好友消息, 文本型, 公开
    #   长整数型 my_uin, 长整数型 friend_uin, 文本型 message,
    #   长整数型[参考 可空] random, 整数型[参考 可空] req
    def send_private_message(self, my_uin, friend_uin, message_utf8,
                             message_random=None, message_req=None):
        if message_random is None:
            message_random = self._scratch(8)
        if message_req is None:
            message_req = self._scratch(4)
        try:
            return self._call_utf8("发送好友消息", my_uin, friend_uin, message_utf8,
                                   message_random, message_req)
        finally:
            self._reset_keep()

    # 取框架QQ, 文本型, 公开（无业务参数；返回 JSON 文本）
    def get_framework_qq(self):
        return self._call_utf8("取框架QQ")

    # 取群列表, 整数型, 公开（blocks 是 群信息[参考 数组] 出参）
    def get_group_list(self, my_uin, blocks_ptr=None):
        if blocks_ptr is None:
            blocks_ptr = self._scratch(64)
        try:
            return self._call_u32("取群列表", my_uin, blocks_ptr)
        finally:
            self._reset_keep()

    # 取群成员列表, 整数型, 公开
    def get_group_member_list(self, my_uin, group_uin, blocks_ptr=None):
        if blocks_ptr is None:
            blocks_ptr = self._scratch(64)
        try:
            return self._call_u32("取群成员列表", my_uin, group_uin, blocks_ptr)
        finally:
            self._reset_keep()

    # 发送群临时消息, 文本型, 公开
    def send_group_temporary_message(self, my_uin, group_uin, other_uin, content_utf8,
                                     out_random_ptr=None, out_req_ptr=None):
        if out_random_ptr is None:
            out_random_ptr = self._scratch(8)
        if out_req_ptr is None:
            out_req_ptr = self._scratch(4)
        try:
            return self._call_utf8("发送群临时消息", my_uin, group_uin, other_uin,
                                   content_utf8, out_random_ptr, out_req_ptr)
        finally:
            self._reset_keep()

    # 发送群json消息, 文本型, 公开
    def send_group_json_message(self, my_uin, group_uin, json_utf8, anonymous=False):
        return self._call_utf8("发送群json消息", my_uin, group_uin, json_utf8, anonymous)

    # 上传好友图片, 文本型, 公开
    #   长整数型, 长整数型, 逻辑型, 字节集, 整数型[可空], 整数型[可空], 逻辑型[可空], 文本型[可空]
    def upload_friend_image(self, my_uin, friend_uin, is_flash, pic_bytes,
                            pic_width=0, pic_height=0, animated=False, preview_text_utf8=""):
        return self._call_utf8("上传好友图片", my_uin, friend_uin, is_flash, bytes(pic_bytes),
                               pic_width, pic_height, animated, preview_text_utf8)

    # 上传好友语音, 文本型, 公开
    #   长整数型, 长整数型, 整数型, 文本型, 字节集, 整数型
    def upload_friend_audio(self, my_uin, friend_uin, audio_type, audio_text_utf8,
                            audio_bytes, duration_seconds=0):
        return self._call_utf8("上传好友语音", my_uin, friend_uin, audio_type, audio_text_utf8,
                               bytes(audio_bytes), duration_seconds)

    # 上传群语音, 文本型, 公开
    def upload_group_audio(self, my_uin, group_uin, audio_type, audio_text_utf8,
                           audio_bytes, duration_seconds=0):
        return self._call_utf8("上传群语音", my_uin, group_uin, audio_type, audio_text_utf8,
                               bytes(audio_bytes), duration_seconds)

    # 上传群文件, 文本型, 公开
    def upload_group_file(self, my_uin, group_uin, file_path_utf8, folder_utf8=""):
        return self._call_utf8("上传群文件", my_uin, group_uin, file_path_utf8, folder_utf8)

    # 取管理层列表, 文本型, 公开
    def get_administrator_list(self, my_uin, group_uin):
        return self._call_utf8("取管理层列表", my_uin, group_uin)

    # 取群名片, 文本型, 公开
    def get_group_card(self, my_uin, group_uin, other_uin):
        return self._call_utf8("取群名片", my_uin, group_uin, other_uin)

    # 设置群名片, 文本型, 公开
    def set_group_card(self, my_uin, group_uin, other_uin, card_utf8):
        return self._call_utf8("设置群名片", my_uin, group_uin, other_uin, card_utf8)

    # 取昵称_从缓存, 文本型, 公开
    def get_nickname_from_cache(self, other_uin_text_utf8):
        return self._call_utf8("取昵称_从缓存", other_uin_text_utf8)

    # 强制取昵称, 文本型, 公开
    def get_nickname_force(self, my_uin, other_uin_text_utf8):
        return self._call_utf8("强制取昵称", my_uin, other_uin_text_utf8)

    # 取好友文件下载地址, 文本型, 公开
    def get_friend_file_download_url(self, my_uin, file_id_utf8, file_name_utf8):
        return self._call_utf8("取好友文件下载地址", my_uin, file_id_utf8, file_name_utf8)

    # 取图片下载地址, 文本型, 公开
    def get_image_download_url(self, image_code_utf8, my_uin, group_uin):
        return self._call_utf8("取图片下载地址", image_code_utf8, my_uin, group_uin)

    # 撤回消息_群聊, 逻辑型, 公开
    def recall_group_message(self, my_uin, group_uin, message_random, message_req):
        return self._call_u32("撤回消息_群聊", my_uin, group_uin, message_random, message_req)

    # 禁言群成员, 逻辑型, 公开
    def mute_group_member(self, my_uin, group_uin, member_uin, duration_seconds):
        return self._call_u32("禁言群成员", my_uin, group_uin, member_uin, duration_seconds)

    # 删除群成员, 逻辑型, 公开
    def remove_group_member(self, my_uin, group_uin, member_uin, refuse_next_join):
        return self._call_u32("删除群成员", my_uin, group_uin, member_uin, refuse_next_join)

    # 处理好友验证事件, 空, 公开
    def handle_friend_verification_event(self, my_uin, trigger_uin, message_seq, operate_type):
        self._call_void("处理好友验证事件", my_uin, trigger_uin, message_seq, operate_type)

    # 处理群验证事件, 空, 公开
    def handle_group_verification_event(self, my_uin, source_group_uin, trigger_uin, message_seq,
                                        operate_type, event_type, refuse_reason_utf8=""):
        self._call_void("处理群验证事件", my_uin, source_group_uin, trigger_uin, message_seq,
                        operate_type, event_type, refuse_reason_utf8)

    # 全员禁言, 逻辑型, 公开
    def mute_all(self, my_uin, group_uin, enabled):
        return self._call_u32("全员禁言", my_uin, group_uin, enabled)

    # QQ点赞, 文本型, 公开
    def qq_like(self, my_uin, other_uin):
        return self._call_utf8("QQ点赞", my_uin, other_uin)

    # 群聊打卡, 文本型, 公开
    def group_check_in(self, my_uin, group_uin):
        return self._call_utf8("群聊打卡", my_uin, group_uin)

    # 分享音乐, 逻辑型, 公开
    def share_music(self, my_uin, target, music_name_utf8, artist_name_utf8,
                    jump_url_utf8, cover_url_utf8, file_url_utf8="",
                    app_type=0, share_type=0):
        return self._call_u32("分享音乐", my_uin, target, music_name_utf8, artist_name_utf8,
                              jump_url_utf8, cover_url_utf8, file_url_utf8, app_type, share_type)

    # 提取图片文字, 逻辑型, 公开（第三个参数是 文本型[参考] 出参）
    def extract_text_from_image(self, my_uin, image_url_utf8, out_text_ptr=None):
        if out_text_ptr is None:
            out_text_ptr = self._scratch(260)
        try:
            return self._call_u32("提取图片文字", my_uin, image_url_utf8, out_text_ptr)
        finally:
            self._reset_keep()

    # 调用指定OneBot接口, 文本型, 公开
    #   长整数型 my_uin, 文本型 send_data, 逻辑型[可空] no_wait
    def call_onebot_interface(self, my_uin, send_data_utf8, no_wait=False):
        if int(my_uin) <= 0:
            self.last_error_code = E_INVALID_ARG
            self.last_error_text = "my_uin 必须大于 0（先用 get_framework_qq() 取到机器人 QQ）"
            self.last_error_api = "调用指定OneBot接口"
            self._complain("调用指定OneBot接口")
            self._fail("调用指定OneBot接口")
            return ""
        return self._call_utf8("调用指定OneBot接口", my_uin, send_data_utf8, no_wait)

    # 取群成员信息, 文本型, 公开（out_data 是 群成员信息V2[参考] 出参）
    def get_group_member_info(self, my_uin, group_uin, other_uin, out_data_ptr=None):
        if out_data_ptr is None:
            out_data_ptr = self._scratch(128)
        try:
            return self._call_utf8("取群成员信息", my_uin, group_uin, other_uin, out_data_ptr)
        finally:
            self._reset_keep()

    # 取插件数据目录, 文本型, 公开
    def get_plugin_data_directory(self):
        return self._call_utf8("取插件数据目录").rstrip()

    # 重载自身, 空, 公开
    def reload_itself(self, new_dll_path_utf8="empty"):
        self._call_void("重载自身", new_dll_path_utf8)

    # 取插件自身版本号, 文本型, 公开
    def get_plugin_self_version(self):
        return self._call_utf8("取插件自身版本号")

    # 取框架主窗口句柄, 整数型, 公开
    def get_framework_main_window_handle(self):
        return self._call_u32("取框架主窗口句柄")

    # 取QQ头像, 文本型, 公开
    def get_qq_avatar(self, other_uin, is_group=False):
        return self._call_utf8("取QQ头像", other_uin, is_group)

    # 取插件文件名, 文本型, 公开
    def get_plugin_file_name(self):
        return self._call_utf8("取插件文件名")

    # 取框架版本, 文本型, 公开
    def get_framework_version(self):
        return self._call_utf8("取框架版本")

    # 创建网络文件路径, 文本型, 公开
    def create_network_file_path(self, my_uin, url_utf8):
        return self._call_utf8("创建网络文件路径", my_uin, url_utf8)

    # 取当前OneBot客户端类型, 文本型, 公开（旧版按整数型取值，实为文本）
    def get_current_onebot_client_type(self, my_uin):
        return self._call_utf8("取当前OneBot客户端类型", my_uin)


# ── 模块级辅助 ────────────────────────────────────────────
def _sig_codes(api):
    """取该 API 的参数宽度码串；未收录返回 None（走值域推断）。"""
    s = _SIGS.get(api)
    return s[0] if s else None
