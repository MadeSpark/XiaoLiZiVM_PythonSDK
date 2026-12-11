#define XLZSDK_EXPORTS

#include "../CppSDK/include/xlz_appinfo.h"
#include "../CppSDK/include/xlz_api_wrappers.h"
#include "../CppSDK/include/xlz_encoding.h"
#include "../CppSDK/include/xlz_event_utf8.h"
#include "../CppSDK/include/xlz_events.h"
#include "../CppSDK/include/xlz_exports.h"
#include "../CppSDK/include/xlz_sdk.h"
#include "../CppSDK/include/xlz_zh_names_utf8.h"
#include "xlz_api_signatures.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// 字段命名见 开发SDK/SDK字段命名规范.md
// 线程模型：本桥接层对「自由线程」友好——临时字符串池/返回缓冲均为 thread_local，
//           事件回调默认不互相串行；可选异步派发（XLZ_Bridge_SetAsync）把事件排队到工作线程执行。

static bool g_debugEnabled = false; // 调试开关：默认关闭；需要时手动改为 true
static bool g_debugLogCleared = false;

static void DebugLog(const std::string& msg)
{
	if(!g_debugEnabled) return;
	if(!g_debugLogCleared){
		g_debugLogCleared = true;
		::DeleteFileW(L"debug.log"); // 首次调用时清除旧日志
	}
	std::ofstream f("debug.log", std::ios::app);
	if(!f) return;
	SYSTEMTIME st{}; ::GetLocalTime(&st);
	f << "[" << st.wYear << "-" << st.wMonth << "-" << st.wDay << " "
	  << st.wHour << ":" << st.wMinute << ":" << st.wSecond << "." << st.wMilliseconds << "] "
	  << msg << "\n";
}

static void ForceLog(const std::string& msg)
{
	// 强制写日志，不受 g_debugEnabled 控制，用于恢复状态时的诊断
	std::ofstream f("debug.log", std::ios::app);
	if(!f) return;
	SYSTEMTIME st{}; ::GetLocalTime(&st);
	f << "[" << st.wYear << "-" << st.wMonth << "-" << st.wDay << " "
	  << st.wHour << ":" << st.wMinute << ":" << st.wSecond << "." << st.wMilliseconds << "] "
	  << msg << "\n";
}

static xlz::Sdk g_sdk;
static std::string g_appInfoJsonAcp;
static std::string g_dllPathUtf8;
static std::string g_dllDirUtf8;
static std::string g_pyPayloadDirUtf8;
static std::string g_pyRuntimeDirUtf8;
static std::string g_pyModuleName;

// ── 线程安全：临时 usc2/ansi 字符串池与最近一次返回缓冲都按线程隔离 ──
// 用 deque 保证 push_back 后已有元素的地址稳定（vector 扩容会让 SSO 短串指针失效）。
static thread_local std::deque<std::string> g_tempUsc2AnsiPool;
static thread_local std::string g_lastUtf8Ret;

// 只保护「未就绪时从状态文件恢复」以及模块卸载这类稀有的状态变更
static std::mutex g_stateMutex;

// ── 可选异步派发（工作线程 + 队列） ──
struct AsyncJob
{
	std::string func;
	std::string dictLiteral;
};

static std::mutex g_asyncMutex;
static std::condition_variable g_asyncCv;
static std::deque<AsyncJob> g_asyncQueue;
static std::thread g_asyncWorker;
static std::atomic<bool> g_asyncEnabled{false};
static std::atomic<bool> g_asyncStop{false};

using XLZ_PyInitialize_t = int(__stdcall*)();
using PyRun_SimpleString_t = int(*)(const char*);
using PyGILState_STATE = int;
using PyGILState_Ensure_t = PyGILState_STATE(*)();
using PyGILState_Release_t = void(*)(PyGILState_STATE);
static XLZ_PyInitialize_t g_XLZ_PyInitialize = nullptr;
static PyRun_SimpleString_t g_PyRun_SimpleString = nullptr;
static PyGILState_Ensure_t g_PyGILState_Ensure = nullptr;
static PyGILState_Release_t g_PyGILState_Release = nullptr;

static std::string Utf8ToAcpLossy(const std::string& s)
{
	int wn = ::MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
	if(wn<=0) return {};
	std::wstring w(wn,0); ::MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),w.data(),wn);
	int bn = ::WideCharToMultiByte(CP_ACP,0,w.data(),wn,nullptr,0,nullptr,nullptr);
	if(bn<=0) return {};
	std::string o(bn,0); ::WideCharToMultiByte(CP_ACP,0,w.data(),wn,o.data(),bn,nullptr,nullptr);
	return o;
}

static std::string AcpToUtf8(const char* a)
{
	if(!a) return {};
	int wn=::MultiByteToWideChar(CP_ACP,0,a,-1,nullptr,0); if(wn<=1) return {};
	std::wstring w(wn,0); ::MultiByteToWideChar(CP_ACP,0,a,-1,w.data(),wn);
	int un=::WideCharToMultiByte(CP_UTF8,0,w.c_str(),-1,nullptr,0,nullptr,nullptr); if(un<=1) return {};
	std::string o(un-1,0); ::WideCharToMultiByte(CP_UTF8,0,w.c_str(),-1,o.data(),un,nullptr,nullptr);
	return o;
}

static std::wstring U8W(const std::string& s)
{
	int n=::MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0); if(n<=0) return {};
	std::wstring w(n,0); ::MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),w.data(),n); return w;
}

static std::string WU8(const wchar_t* w)
{
	if(!w) return {};
	int n=::WideCharToMultiByte(CP_UTF8,0,w,-1,nullptr,0,nullptr,nullptr); if(n<=1) return {};
	std::string o(n-1,0); ::WideCharToMultiByte(CP_UTF8,0,w,-1,o.data(),n,nullptr,nullptr); return o;
}

static std::string EscapePy(const std::string& s)
{
	std::string o; o.reserve(s.size()+8);
	for(char c:s){
		if(c=='\\'||c=='\'') o+='\\';
		if(c=='\n'){o+="\\n";continue;} if(c=='\r'){o+="\\r";continue;}
		o+=c;
	}
	return o;
}

// JSON 字符串转义：事件数据经 json.loads 进解释器，绝不进入源码字面量
static std::string EscapeJson(const std::string& s)
{
	std::string o; o.reserve(s.size() + 16);
	for (char c : s) {
		const unsigned char u = static_cast<unsigned char>(c);
		if (c == '"' || c == '\\') { o += '\\'; o += c; }
		else if (c == '\n') o += "\\n";
		else if (c == '\r') o += "\\r";
		else if (c == '\t') o += "\\t";
		else if (u < 0x20) {
			static const char* H = "0123456789abcdef";
			o += "\\u00"; o += H[(u >> 4) & 0xF]; o += H[u & 0xF];
		}
		else o += c;
	}
	return o;
}

static std::string EscapeFlatText(const std::string& s)
{
	std::string o; o.reserve(s.size()+8);
	for(char c:s){
		if(c=='\\') o+="\\\\";
		else if(c=='\n') o+="\\n";
		else if(c=='\r') o+="\\r";
		else o+=c;
	}
	return o;
}

static std::string UnescapeFlatText(const std::string& s)
{
	std::string o; o.reserve(s.size());
	for(size_t i=0;i<s.size();++i){
		const char c=s[i];
		if(c!='\\' || i+1>=s.size()){
			o+=c;
			continue;
		}
		const char n=s[i+1];
		if(n=='n'){ o+='\n'; ++i; }
		else if(n=='r'){ o+='\r'; ++i; }
		else if(n=='\\'){ o+='\\'; ++i; }
		else o+=c;
	}
	return o;
}

static std::vector<std::string> Split(const std::string& s,char sep)
{
	std::vector<std::string> o; std::string c;
	for(char ch:s){if(ch==sep){o.push_back(c);c.clear();}else c+=ch;} o.push_back(c); return o;
}

static void TrimRightAsciiWhitespace(std::string& s)
{
	while(!s.empty()){
		const unsigned char c = static_cast<unsigned char>(s.back());
		if(c==' ' || c=='\t' || c=='\r' || c=='\n') s.pop_back();
		else break;
	}
}

static void NormalizeReturnedUtf8(const char* api, std::string& s)
{
	TrimRightAsciiWhitespace(s);
	if(!api || s.empty()) return;
	if(std::strcmp(api, xlz::kApiName_GetPluginDataDirectory_Utf8)!=0) return;

	bool hasTrailingSlash = false;
	while(!s.empty() && (s.back()=='\\' || s.back()=='/')){
		hasTrailingSlash = true;
		s.pop_back();
	}
	TrimRightAsciiWhitespace(s);
	if(hasTrailingSlash) s.push_back('\\');
}

static bool ResolveSelfPath()
{
	wchar_t p[MAX_PATH]={}; HMODULE h=nullptr;
	if(!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,(LPCWSTR)&ResolveSelfPath,&h)) { DebugLog("ResolveSelfPath: GetModuleHandleExW failed"); return false; }
	if(!::GetModuleFileNameW(h,p,MAX_PATH)) { DebugLog("ResolveSelfPath: GetModuleFileNameW failed"); return false; }
	g_dllPathUtf8=WU8(p);
	auto pos=g_dllPathUtf8.find_last_of("\\/");
	g_dllDirUtf8=(pos==std::string::npos)?"":g_dllPathUtf8.substr(0,pos);
	DebugLog(std::string("ResolveSelfPath dll=")+g_dllPathUtf8);
	return !g_dllDirUtf8.empty();
}

// ── 最近一次桥接错误（thread_local，供 Python 侧读取）──────────────
// 错误码与 xlz_sdk.py 的 E_* 常量一一对应。
#define XLZ_E_OK                     0u
#define XLZ_E_NO_API_ADDRESS         1u
#define XLZ_E_ARG_LAYOUT             2u
#define XLZ_E_HOST_ACCESS_VIOLATION  3u
#define XLZ_E_HOST_EXCEPTION         4u
#define XLZ_E_BAD_ARGS_STRING        5u
#define XLZ_E_EMPTY_RETURN           6u
#define XLZ_E_INVALID_ARG            7u

static thread_local unsigned int g_lastErrCode = XLZ_E_OK;
static thread_local std::string g_lastErrText;

static void SetLastErr(unsigned int code, const std::string& text)
{
	g_lastErrCode = code;
	g_lastErrText = text;
}

// ── 参数串解析（v1 "s:abc" 与 v2 "s3:abc" 都接受）──────────────────
// 宽度类: l=8字节  i/b/p/s=4字节
struct ParsedArg
{
	char code;
	std::string text;
};

static bool ParseArgsString(const char* s, std::vector<ParsedArg>& out, std::string& err)
{
	out.clear();
	if(s == nullptr || *s == 0) return true;
	const char* p = s;
	while(*p != 0)
	{
		const char* colon = std::strchr(p, ':');
		if(colon == nullptr)
		{
			err = std::string("参数串缺少 ':'，位置: ") + p;
			return false;
		}
		const std::string tag(p, colon - p);
		char code = 0;
		// v2 写法把长度放在标记里：s3:abc（3 是 UTF-8 字节数）
		unsigned long len = 0;
		bool lengthPrefixed = false;
		if(tag.size() > 1 && tag[0] == 's')
		{
			bool digits = true;
			for(size_t k = 1; k < tag.size(); ++k)
			{
				if(tag[k] < '0' || tag[k] > '9') { digits = false; break; }
			}
			if(digits)
			{
				code = 's';
				len = std::strtoul(tag.c_str() + 1, nullptr, 10);
				lengthPrefixed = true;
			}
		}
		if(code == 0)
		{
			if(tag == "s") code = 's';
			else if(tag == "p") code = 'p';
			else if(tag == "b") code = 'b';
			else if(tag == "i32" || tag == "u32") code = 'i';
			else if(tag == "i64" || tag == "u64") code = 'l';
			else
			{
				err = "未知参数标记: " + tag;
				return false;
			}
		}
		p = colon + 1;

		// 兼容旧的 "s:3:abc" 双冒号写法
		if(code == 's' && !lengthPrefixed && *p >= '0' && *p <= '9')
		{
			char* endp = nullptr;
			const unsigned long l2 = std::strtoul(p, &endp, 10);
			if(endp != nullptr && *endp == ':')
			{
				len = l2;
				p = endp + 1;
				lengthPrefixed = true;
			}
		}

		if(lengthPrefixed)
		{
			out.push_back(ParsedArg{code, std::string(p, len)});
			p += len;
		}
		else
		{
			const char* bar = std::strchr(p, '|');
			const size_t n = bar ? static_cast<size_t>(bar - p) : std::strlen(p);
			out.push_back(ParsedArg{code, std::string(p, n)});
			p += n;
		}

		if(*p == '|') ++p;
		else if(*p != 0)
		{
			err = std::string("参数串长度前缀与实际内容不符，剩余: ") + p;
			return false;
		}
	}
	return true;
}

static int WidthOfCode(char c)
{
	// 与 xlz_api_signatures.h 的宽度码一致
	return (c == 'L') ? 8 : 4;
}

static int WidthOfParsed(char c)
{
	return (c == 'l') ? 8 : 4;
}

// 按 类模块_corn.txt 的签名校验宽度，然后压栈（pluginkey 永远在最前）
static bool PackArgsForApi(const char* api, const char* s, std::vector<uint32_t>& out, std::string& err)
{
	std::vector<ParsedArg> items;
	if(!ParseArgsString(s, items, err)) return false;

	const xlz::ApiSig* sig = xlz::FindApiSig(api);
	if(sig != nullptr)
	{
		const size_t want = std::strlen(sig->args);
		if(items.size() != want)
		{
			err = "参数个数不符: 类模块声明 " + std::to_string(want) + " 个(" + sig->args
				+ ")，收到 " + std::to_string(items.size()) + " 个";
			return false;
		}
		for(size_t i = 0; i < want; ++i)
		{
			const int w = WidthOfCode(sig->args[i]);
			const int g = WidthOfParsed(items[i].code);
			if(w != g)
			{
				err = "第 " + std::to_string(i + 1) + " 个参数宽度不符: 声明 "
					+ std::string(1, sig->args[i]) + "(" + std::to_string(w) + "字节)，收到 "
					+ std::to_string(g) + " 字节";
				return false;
			}
		}
	}

	if(g_tempUsc2AnsiPool.size() > 1024) g_tempUsc2AnsiPool.clear(); // 防长跑内存膨胀

	xlz::ArgPacker p;
	p.PushPtr(g_sdk.PluginKey().c_str());
	for(const ParsedArg& it : items)
	{
		switch(it.code)
		{
		case 'l': p.PushU64(static_cast<uint64_t>(std::strtoull(it.text.c_str(), nullptr, 10))); break;
		case 'i': p.PushU32(static_cast<uint32_t>(std::strtoll(it.text.c_str(), nullptr, 10))); break;
		case 'b': p.PushU32((it.text == "1" || it.text == "true") ? 1u : 0u); break;
		case 'p': p.PushPtr(reinterpret_cast<const void*>(static_cast<uintptr_t>(std::strtoull(it.text.c_str(), nullptr, 10)))); break;
		case 's':
			g_tempUsc2AnsiPool.push_back(xlz::Utf8ToUsc2Ansi(it.text.c_str()));
			p.PushPtr(g_tempUsc2AnsiPool.back().c_str());
			break;
		default: err = "内部错误: 未处理的宽度类"; return false;
		}
	}
	out = p.Data();
	return true;
}

// ── SEH 保护：宿主 API 内部崩溃不再炸掉整个框架 ─────────────────────
// 约束：__try 所在函数不能有需要析构的局部对象（C2712），
//       因此这里只做裸调用，返回值转换放到调用方完成。
// 取证：除了异常码，还要拿到「读/写、被访问的地址、出错指令」，否则
//       只知道「宿主动了手」却不知道动的是哪，无法定位责任方。
struct SehInfo
{
	unsigned int code;       // ExceptionCode
	unsigned int accessKind; // ExceptionInformation[0]: 0=读 1=写 8=DEP
	unsigned int faultAddr;  // ExceptionInformation[1]: 触发异常的地址
	unsigned int eip;        // 出错指令地址（谁在访存）
};

static const char* RawCallPtrGuarded(uintptr_t addr, const std::vector<uint32_t>& packed, SehInfo* seh)
{
	*seh = SehInfo();
	__try
	{
		return static_cast<const char*>(xlz::StdCallInvoker::CallPtr(addr, packed));
	}
	__except(seh->code = static_cast<unsigned int>(::GetExceptionCode()),
		seh->accessKind = static_cast<unsigned int>(GetExceptionInformation()->ExceptionRecord->ExceptionInformation[0]),
		seh->faultAddr = static_cast<unsigned int>(GetExceptionInformation()->ExceptionRecord->ExceptionInformation[1]),
		seh->eip = static_cast<unsigned int>(GetExceptionInformation()->ContextRecord->Eip),
		EXCEPTION_EXECUTE_HANDLER)
	{
		return nullptr;
	}
}

static unsigned int RawCallU32Guarded(uintptr_t addr, const std::vector<uint32_t>& packed, SehInfo* seh)
{
	*seh = SehInfo();
	__try
	{
		return xlz::StdCallInvoker::CallU32(addr, packed);
	}
	__except(seh->code = static_cast<unsigned int>(::GetExceptionCode()),
		seh->accessKind = static_cast<unsigned int>(GetExceptionInformation()->ExceptionRecord->ExceptionInformation[0]),
		seh->faultAddr = static_cast<unsigned int>(GetExceptionInformation()->ExceptionRecord->ExceptionInformation[1]),
		seh->eip = static_cast<unsigned int>(GetExceptionInformation()->ContextRecord->Eip),
		EXCEPTION_EXECUTE_HANDLER)
	{
		return 0;
	}
}

static void RawCallVoidGuarded(uintptr_t addr, const std::vector<uint32_t>& packed, SehInfo* seh)
{
	*seh = SehInfo();
	__try
	{
		xlz::StdCallInvoker::CallVoid(addr, packed);
	}
	__except(seh->code = static_cast<unsigned int>(::GetExceptionCode()),
		seh->accessKind = static_cast<unsigned int>(GetExceptionInformation()->ExceptionRecord->ExceptionInformation[0]),
		seh->faultAddr = static_cast<unsigned int>(GetExceptionInformation()->ExceptionRecord->ExceptionInformation[1]),
		seh->eip = static_cast<unsigned int>(GetExceptionInformation()->ContextRecord->Eip),
		EXCEPTION_EXECUTE_HANDLER)
	{
	}
}

static std::string ExceptionName(unsigned int code)
{
	switch(code)
	{
	case EXCEPTION_ACCESS_VIOLATION: return "EXCEPTION_ACCESS_VIOLATION";
	case EXCEPTION_STACK_OVERFLOW: return "EXCEPTION_STACK_OVERFLOW";
	case EXCEPTION_INT_DIVIDE_BY_ZERO: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
	case EXCEPTION_ILLEGAL_INSTRUCTION: return "EXCEPTION_ILLEGAL_INSTRUCTION";
	case EXCEPTION_PRIV_INSTRUCTION: return "EXCEPTION_PRIV_INSTRUCTION";
	case EXCEPTION_IN_PAGE_ERROR: return "EXCEPTION_IN_PAGE_ERROR";
	default: return "SEH";
	}
}

static std::string Hex(unsigned int v)
{
	char b[16] = {};
	std::snprintf(b, sizeof(b), "0x%08X", v);
	return b;
}

// 把 SEH 拆成人能读的一行：访问类型 + 触发地址 + 出错指令 + 归属模块
static std::string DescribeSeh(const SehInfo& seh)
{
	const char* kind = "?";
	switch(seh.accessKind)
	{
	case 0: kind = "read"; break;
	case 1: kind = "write"; break;
	case 8: kind = "dep"; break;
	default: kind = "exec"; break;
	}
	std::string out = std::string("access=") + kind + " fault=" + Hex(seh.faultAddr)
		+ " eip=" + Hex(seh.eip);
	HMODULE hm = nullptr;
	if(::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(static_cast<uintptr_t>(seh.eip)), &hm) && hm != nullptr)
	{
		wchar_t path[MAX_PATH] = {};
		const DWORD n = ::GetModuleFileNameW(hm, path, MAX_PATH);
		std::wstring w(path, n);
		const size_t slash = w.find_last_of(L"\\/");
		const std::wstring base = (slash == std::wstring::npos) ? w : w.substr(slash + 1);
		const unsigned int rva = seh.eip - static_cast<unsigned int>(reinterpret_cast<uintptr_t>(hm));
		std::string baseUtf8;
		if(!base.empty())
		{
			const int need = ::WideCharToMultiByte(CP_UTF8, 0, base.c_str(), static_cast<int>(base.size()), nullptr, 0, nullptr, nullptr);
			if(need > 0)
			{
				baseUtf8.resize(static_cast<size_t>(need));
				::WideCharToMultiByte(CP_UTF8, 0, base.c_str(), static_cast<int>(base.size()), &baseUtf8[0], need, nullptr, nullptr);
			}
		}
		out += " mod=" + baseUtf8 + "+" + Hex(rva);
	}
	else
	{
		out += " mod=<unknown>";
	}
	return out;
}

static std::string ReadAllText(const std::string& p)
{
	FILE* fp=nullptr;
	_wfopen_s(&fp, U8W(p).c_str(), L"rb");
	if(!fp) return {};
	std::string out;
	char buf[4096];
	for(;;){
		size_t n=fread(buf,1,sizeof(buf),fp);
		if(n>0) out.append(buf,n);
		if(n<sizeof(buf)) break;
	}
	fclose(fp);
	return out;
}

static std::string SanitizePathPart(std::string s)
{
	for(char& c:s){
		if(c=='<'||c=='>'||c==':'||c=='"'||c=='/'||c=='\\'||c=='|'||c=='?'||c=='*') c='_';
	}
	if(s.empty()) s="_";
	return s;
}

static bool EnsureDirRecursive(const std::string& pathUtf8)
{
	if(pathUtf8.empty()) return false;
	std::string cur;
	for(char ch: pathUtf8){
		cur.push_back(ch);
		if(ch=='\\' || ch=='/'){
			if(cur.size()<=3) continue; // skip "C:\"
			::CreateDirectoryW(U8W(cur).c_str(),nullptr);
		}
	}
	return ::CreateDirectoryW(U8W(pathUtf8).c_str(),nullptr) || GetLastError()==ERROR_ALREADY_EXISTS;
}

// ===== Payload footer =====
static constexpr uint8_t kMagic[8]={'X','L','Z','P','Y','Z','I','P'};
struct PayloadFooter{uint32_t version;uint64_t offset;uint64_t size;uint32_t reserved;};

static bool RunPy(const std::string& code);
static int PyCallEventWithReturn(const std::string& func, const std::string& dictLiteral);

static bool ReadPayloadFooter(const std::string& dll,PayloadFooter& f)
{
	FILE* fp=nullptr;
	_wfopen_s(&fp, U8W(dll).c_str(), L"rb");
	if(!fp){ DebugLog("ReadPayloadFooter: open dll failed"); return false; }
	if(_fseeki64(fp,0,SEEK_END)!=0){ fclose(fp); DebugLog("ReadPayloadFooter: seek end failed"); return false; }
	const uint64_t sz=(uint64_t)_ftelli64(fp);
	DebugLog(std::string("ReadPayloadFooter size=")+std::to_string(sz));
	if(sz<32){ fclose(fp); return false; }
	if(_fseeki64(fp,(long long)(sz-32),SEEK_SET)!=0){ fclose(fp); DebugLog("ReadPayloadFooter: seek footer failed"); return false; }
	uint8_t mg[8]={0};
	if(fread(mg,1,8,fp)!=8){ fclose(fp); DebugLog("ReadPayloadFooter: read magic failed"); return false; }
	if(std::memcmp(mg,kMagic,8)!=0){ fclose(fp); DebugLog("ReadPayloadFooter: magic mismatch"); return false; }
	if(fread(&f.version,1,4,fp)!=4 || fread(&f.offset,1,8,fp)!=8 || fread(&f.size,1,8,fp)!=8 || fread(&f.reserved,1,4,fp)!=4){
		fclose(fp); DebugLog("ReadPayloadFooter: read body failed"); return false;
	}
	fclose(fp);
	DebugLog(std::string("ReadPayloadFooter ok version=")+std::to_string(f.version)+", offset="+std::to_string(f.offset)+", size="+std::to_string(f.size));
	return true;
}

static std::string PayloadHash(const std::string& dll,const PayloadFooter& f)
{
	FILE* fp=nullptr;
	_wfopen_s(&fp, U8W(dll).c_str(), L"rb");
	if(!fp) return "00000000";
	if(_fseeki64(fp,(long long)f.offset,SEEK_SET)!=0){ fclose(fp); return "00000000"; }
	uint32_t h=0x811c9dc5u;
	std::vector<char> buf(4096);
	uint64_t left=f.size;
	while(left>0){
		size_t need=(size_t)((left<buf.size())?left:buf.size());
		size_t n=fread(buf.data(),1,need,fp);
		if(n==0) break;
		for(size_t i=0;i<n;i++){ h^=(uint8_t)buf[i]; h*=0x01000193u; }
		left-=n;
	}
	fclose(fp);
	char out[12]; sprintf_s(out,"%08x",h); return out;
}

static void CleanupOldPayloadDirs(const std::string& pk,const std::string& keepHash)
{
	const std::string root="main\\work_python_plugin_tmp\\"+pk;
	std::ostringstream py;
	py << "import os,shutil\n";
	py << "_root=r'" << EscapePy(root) << "'\n";
	py << "_keep=r'" << EscapePy(keepHash) << "'\n";
	py << "if os.path.isdir(_root):\n";
	py << "    for _n in os.listdir(_root):\n";
	py << "        _p=os.path.join(_root,_n)\n";
	py << "        if _n!=_keep and os.path.isdir(_p):\n";
	py << "            try: shutil.rmtree(_p, ignore_errors=True)\n";
	py << "            except Exception: pass\n";
	RunPy(py.str());
}

static std::string HashString32Hex(const std::string& s)
{
	uint32_t h=0x811c9dc5u;
	for(unsigned char c: s){ h^=c; h*=0x01000193u; }
	char buf[12]; sprintf_s(buf, "%08x", h); return buf;
}

static std::string BuildSafePluginDirKey(const char* pluginkey)
{
	std::string raw = AcpToUtf8(pluginkey);
	if(raw.empty()) return "_";
	// 某些框架版本会把 apidata 误当作 pluginkey 传入，这里降级为 hash
	if(raw.size() > 64 || raw.find("_输出日志__") != std::string::npos || raw.find(",") != std::string::npos)
		return std::string("k_") + HashString32Hex(raw);
	raw = SanitizePathPart(raw);
	if(raw.size() > 48) raw.resize(48);
	return raw;
}

static bool RunPy(const std::string& code)
{
	if(!g_PyRun_SimpleString) { ForceLog("RunPy failed: PyRun_SimpleString null"); return false; }
	if(!g_PyGILState_Ensure || !g_PyGILState_Release){ ForceLog("RunPy failed: GIL funcs null"); return false; }
	// 3.14t 自由线程构建中 PyGILState_Check() 恒返回 1，不能据此跳过 Ensure：
	// 宿主线程未附着 Python 线程状态时直接 PyRun_SimpleString 会崩溃。
	// PyGILState_Ensure/Release 在 GIL 构建与自由线程构建下都可安全重入。
	const PyGILState_STATE st = g_PyGILState_Ensure();
	const int r = g_PyRun_SimpleString(code.c_str());
	g_PyGILState_Release(st);
	const bool ok = (r==0);
	if(!ok) ForceLog(std::string("RunPy failed rc=")+std::to_string(r));
	return ok;
}

static bool ExtractPayload(const std::string& dll,const PayloadFooter& f,const std::string& dir)
{
	FILE* fp=nullptr;
	_wfopen_s(&fp, U8W(dll).c_str(), L"rb");
	if(!fp){ DebugLog("ExtractPayload: open dll failed"); return false; }
	if(_fseeki64(fp,(long long)f.offset,SEEK_SET)!=0){ fclose(fp); DebugLog("ExtractPayload: seek offset failed"); return false; }
	std::vector<char> buf((size_t)f.size);
	if(fread(buf.data(),1,(size_t)f.size,fp)!=(size_t)f.size){ fclose(fp); DebugLog("ExtractPayload: read payload failed"); return false; }
	fclose(fp);

	const std::string tmp=dir+"\\_tmp_.zip";
	FILE* ofp=nullptr;
	_wfopen_s(&ofp, U8W(tmp).c_str(), L"wb");
	if(!ofp){ DebugLog("ExtractPayload: open tmp zip failed"); return false; }
	if(fwrite(buf.data(),1,(size_t)f.size,ofp)!=(size_t)f.size){ fclose(ofp); DebugLog("ExtractPayload: write tmp zip failed"); return false; }
	fclose(ofp);

	std::ostringstream py;
	py<<"import zipfile,os\n";
	py<<"_z=zipfile.ZipFile(r'";
	py<<EscapePy(tmp)<<"')\n";
	py<<"_z.extractall(r'";
	py<<EscapePy(dir)<<"')\n";
	py<<"_z.close()\nos.remove(r'";
	py<<EscapePy(tmp)<<"')\n";
	return RunPy(py.str());
}

static bool InitPythonBridge()
{
	if(!ResolveSelfPath()) return false;
	HMODULE hRt=::LoadLibraryW(L"xlz_pyruntime.dll"); if(!hRt){ DebugLog("InitPythonBridge: load xlz_pyruntime.dll failed"); return false; }
	g_XLZ_PyInitialize=(XLZ_PyInitialize_t)::GetProcAddress(hRt,"XLZ_PyInitialize");
	int pyInitRet = 0;
	if(g_XLZ_PyInitialize){
		pyInitRet = g_XLZ_PyInitialize();
	}
	DebugLog(std::string("InitPythonBridge: XLZ_PyInitialize ret=")+std::to_string(pyInitRet));
	HMODULE hPy=::GetModuleHandleW(L"python314t.dll");
	if(!hPy) hPy=::LoadLibraryW(L"python314t.dll");
	if(!hPy){ DebugLog("InitPythonBridge: python314t.dll not loaded"); return false; }
	wchar_t pyPathW[MAX_PATH] = {};
	if(::GetModuleFileNameW(hPy, pyPathW, MAX_PATH)){
		std::string pyPathUtf8 = WU8(pyPathW);
		auto p = pyPathUtf8.find_last_of("\\/");
		g_pyRuntimeDirUtf8 = (p==std::string::npos)?std::string():pyPathUtf8.substr(0,p);
		DebugLog(std::string("InitPythonBridge: python dir=")+g_pyRuntimeDirUtf8);
	}
	g_PyRun_SimpleString=(PyRun_SimpleString_t)::GetProcAddress(hPy,"PyRun_SimpleString");
	g_PyGILState_Ensure=(PyGILState_Ensure_t)::GetProcAddress(hPy,"PyGILState_Ensure");
	g_PyGILState_Release=(PyGILState_Release_t)::GetProcAddress(hPy,"PyGILState_Release");
	const bool ok = g_PyRun_SimpleString!=nullptr && g_PyGILState_Ensure!=nullptr && g_PyGILState_Release!=nullptr;
	// GIL 释放由 xlz_pyruntime 在 Py_Initialize 后统一完成（3.14t 自由线程构建同样调用
	// PyEval_SaveThread，但不依赖 GIL 是否启用）。此处不再重复释放：
	// 3.14t 下 PyGILState_Check() 恒为 1，重复 PyEval_SaveThread 会把线程状态置空并崩溃。
	DebugLog(std::string("InitPythonBridge done ok=") + (ok?"1":"0"));
	return ok;
}

static bool SetupPayload(const char* pluginkey)
{
	const std::string pk=BuildSafePluginDirKey(pluginkey);
	DebugLog(std::string("SetupPayload pluginkey_key=")+pk);
	PayloadFooter footer;
	if(!ReadPayloadFooter(g_dllPathUtf8,footer)){
		g_pyPayloadDirUtf8=g_dllDirUtf8+"\\py_payload";
		g_pyModuleName = "xlz_plugin_main_" + pk + "_fallback";
		DebugLog(std::string("SetupPayload no footer, fallback dir=")+g_pyPayloadDirUtf8);
		return true;
	}
	const std::string hash=PayloadHash(g_dllPathUtf8,footer);
	g_pyModuleName = "xlz_plugin_main_" + pk + "_" + hash;
	const std::string tmpDir="main\\work_python_plugin_tmp\\"+pk+"\\"+hash;
	const std::string done=tmpDir+"\\.xlz_ok";
	DebugLog(std::string("SetupPayload target dir=")+tmpDir);
	if(::GetFileAttributesW(U8W(done).c_str())!=INVALID_FILE_ATTRIBUTES){
		g_pyPayloadDirUtf8=tmpDir; DebugLog("SetupPayload already extracted");
		CleanupOldPayloadDirs(pk, hash);
		return true;
	}
	if(!EnsureDirRecursive(tmpDir)){ DebugLog("SetupPayload EnsureDirRecursive failed"); return false; }
	if(!ExtractPayload(g_dllPathUtf8,footer,tmpDir)){ DebugLog("SetupPayload ExtractPayload failed"); return false; }
	{std::ofstream f(done);f<<"ok";}
	g_pyPayloadDirUtf8=tmpDir;
	CleanupOldPayloadDirs(pk, hash);
	DebugLog(std::string("SetupPayload success dir=")+g_pyPayloadDirUtf8);
	return true;
}

// ===== Python 桥接导出 =====
XLZ_API void XLZ_CALL XLZ_Bridge_ResetTempStrings(){g_tempUsc2AnsiPool.clear();}

XLZ_API const char* XLZ_CALL XLZ_Bridge_Utf8ToUsc2AnsiPtr(const char* u)
{
	g_tempUsc2AnsiPool.push_back(xlz::Utf8ToUsc2Ansi(u?u:""));
	return g_tempUsc2AnsiPool.back().c_str();
}

XLZ_API void XLZ_CALL XLZ_Bridge_OutputLog(const char* m)
{
	xlz::OutputLog(g_sdk,m?m:"");
}

XLZ_API const char* XLZ_CALL XLZ_Bridge_SendGroupMessage(long long myUin,long long groupUin,const char* messageUtf8,int anonymous)
{
	g_lastUtf8Ret=xlz::SendGroupMessage(g_sdk,(int64_t)myUin,(int64_t)groupUin,messageUtf8?messageUtf8:"",anonymous!=0);
	return g_lastUtf8Ret.c_str();
}

// ── 协议/诊断导出（v2）────────────────────────────────────────────
// 版本号高 16 位为协议主版本，低 16 位为修订号。
#define XLZ_BRIDGE_PROTOCOL_VERSION 0x00020000u

XLZ_API unsigned int XLZ_CALL XLZ_Bridge_GetVersion()
{
	return XLZ_BRIDGE_PROTOCOL_VERSION;
}

XLZ_API unsigned int XLZ_CALL XLZ_Bridge_GetLastErrorCode()
{
	return g_lastErrCode;
}

XLZ_API const char* XLZ_CALL XLZ_Bridge_GetLastErrorText()
{
	return g_lastErrText.c_str();
}

XLZ_API void XLZ_CALL XLZ_Bridge_SetDebug(int enabled)
{
	g_debugEnabled = (enabled != 0);
	ForceLog(std::string("XLZ_Bridge_SetDebug: ") + (enabled ? "1" : "0"));
}

// 宿主 apidata 里是否登记了该 API（= 当前插件是否被授权）
XLZ_API int XLZ_CALL XLZ_Bridge_HasApi(const char* api)
{
	if(api == nullptr || *api == 0) return 0;
	return g_sdk.Resolver().GetAddress(api) != 0 ? 1 : 0;
}

// 离线校验：不真正调用宿主，只检查参数串能否按签名成功压栈
XLZ_API const char* XLZ_CALL XLZ_Bridge_ValidateCall(const char* api,const char* args)
{
	static thread_local std::string err;
	std::vector<uint32_t> packed;
	err.clear();
	const unsigned int savedCode = g_lastErrCode;
	const std::string savedText = g_lastErrText;
	if(!PackArgsForApi(api ? api : "", args, packed, err))
	{
		g_lastErrCode = savedCode;
		g_lastErrText = savedText;
		return err.c_str();
	}
	g_lastErrCode = savedCode;
	g_lastErrText = savedText;
	return nullptr;
}

// ── 三种调用形态 ──────────────────────────────────────────────────
XLZ_API const char* XLZ_CALL XLZ_Bridge_CallApiReturnUtf8(const char* api,const char* args)
{
	const char* apiName = api ? api : "";
	g_lastUtf8Ret.clear();
	SetLastErr(XLZ_E_OK, "");

	std::vector<uint32_t> packed;
	std::string err;
	if(!PackArgsForApi(apiName, args, packed, err))
	{
		SetLastErr(XLZ_E_ARG_LAYOUT, err);
		ForceLog(std::string("[桥接] 参数宽度校验失败 api=") + apiName + " : " + err
			+ " | args=" + (args ? args : ""));
		return g_lastUtf8Ret.c_str();
	}
	const uintptr_t addr = g_sdk.Resolver().GetAddress(apiName);
	if(addr == 0)
	{
		SetLastErr(XLZ_E_NO_API_ADDRESS, std::string("apidata 中没有 ") + apiName);
		ForceLog(std::string("[桥接] 未注册的 API(无权限/版本不支持): ") + apiName);
		return g_lastUtf8Ret.c_str();
	}

	const DWORD t0 = ::GetTickCount();
	SehInfo seh;
	const char* p = RawCallPtrGuarded(addr, packed, &seh);
	const DWORD dt = ::GetTickCount() - t0;

	if(seh.code != 0)
	{
		const std::string detail = DescribeSeh(seh);
		SetLastErr((seh.code == EXCEPTION_ACCESS_VIOLATION) ? XLZ_E_HOST_ACCESS_VIOLATION : XLZ_E_HOST_EXCEPTION,
			ExceptionName(seh.code) + " (" + Hex(seh.code) + ") " + detail);
		ForceLog(std::string("[桥接] 宿主 API 异常 api=") + apiName + " exc=" + Hex(seh.code) + " " + detail
			+ " addr=" + Hex(static_cast<unsigned int>(addr)) + " 耗时=" + std::to_string(dt) + "ms"
			+ " args=" + (args ? args : ""));
		return g_lastUtf8Ret.c_str();
	}
	if(p == nullptr)
	{
		// 调用本身没崩，宿主返回了空指针：适配器 empty response 一类
		SetLastErr(XLZ_E_EMPTY_RETURN, std::string("宿主返回空指针: ") + apiName);
		DebugLog(std::string("[桥接] 空返回 api=") + apiName + " 耗时=" + std::to_string(dt) + "ms");
		return g_lastUtf8Ret.c_str();
	}
	g_lastUtf8Ret = xlz::Usc2AnsiToUtf8(p);
	NormalizeReturnedUtf8(apiName, g_lastUtf8Ret);
	DebugLog(std::string("[桥接] OK api=") + apiName + " addr=" + Hex(static_cast<unsigned int>(addr))
		+ " 耗时=" + std::to_string(dt) + "ms args=" + (args ? args : "")
		+ " ret=" + g_lastUtf8Ret);
	return g_lastUtf8Ret.c_str();
}

XLZ_API unsigned int XLZ_CALL XLZ_Bridge_CallApiReturnU32(const char* api,const char* args)
{
	const char* apiName = api ? api : "";
	SetLastErr(XLZ_E_OK, "");

	std::vector<uint32_t> packed;
	std::string err;
	if(!PackArgsForApi(apiName, args, packed, err))
	{
		SetLastErr(XLZ_E_ARG_LAYOUT, err);
		ForceLog(std::string("[桥接] 参数宽度校验失败 api=") + apiName + " : " + err
			+ " | args=" + (args ? args : ""));
		return 0;
	}
	const uintptr_t addr = g_sdk.Resolver().GetAddress(apiName);
	if(addr == 0)
	{
		SetLastErr(XLZ_E_NO_API_ADDRESS, std::string("apidata 中没有 ") + apiName);
		ForceLog(std::string("[桥接] 未注册的 API(无权限/版本不支持): ") + apiName);
		return 0;
	}

	SehInfo seh;
	const unsigned int r = RawCallU32Guarded(addr, packed, &seh);
	if(seh.code != 0)
	{
		const std::string detail = DescribeSeh(seh);
		SetLastErr((seh.code == EXCEPTION_ACCESS_VIOLATION) ? XLZ_E_HOST_ACCESS_VIOLATION : XLZ_E_HOST_EXCEPTION,
			ExceptionName(seh.code) + " (" + Hex(seh.code) + ") " + detail);
		ForceLog(std::string("[桥接] 宿主 API 异常 api=") + apiName + " exc=" + Hex(seh.code) + " " + detail
			+ " args=" + (args ? args : ""));
		return 0;
	}
	return r;
}

XLZ_API void XLZ_CALL XLZ_Bridge_CallApiVoid(const char* api,const char* args)
{
	const char* apiName = api ? api : "";
	SetLastErr(XLZ_E_OK, "");

	std::vector<uint32_t> packed;
	std::string err;
	if(!PackArgsForApi(apiName, args, packed, err))
	{
		SetLastErr(XLZ_E_ARG_LAYOUT, err);
		ForceLog(std::string("[桥接] 参数宽度校验失败 api=") + apiName + " : " + err);
		return;
	}
	const uintptr_t addr = g_sdk.Resolver().GetAddress(apiName);
	if(addr == 0)
	{
		SetLastErr(XLZ_E_NO_API_ADDRESS, std::string("apidata 中没有 ") + apiName);
		ForceLog(std::string("[桥接] 未注册的 API(无权限/版本不支持): ") + apiName);
		return;
	}

	SehInfo seh;
	RawCallVoidGuarded(addr, packed, &seh);
	if(seh.code != 0)
	{
		const std::string detail = DescribeSeh(seh);
		SetLastErr((seh.code == EXCEPTION_ACCESS_VIOLATION) ? XLZ_E_HOST_ACCESS_VIOLATION : XLZ_E_HOST_EXCEPTION,
			ExceptionName(seh.code) + " (" + Hex(seh.code) + ") " + detail);
		ForceLog(std::string("[桥接] 宿主 API 异常 api=") + apiName + " exc=" + Hex(seh.code) + " " + detail);
	}
}

// 专用图片上传接口：在C++层持有图片数据，避免Python GC问题
XLZ_API const char* XLZ_CALL XLZ_Bridge_UploadGroupImage(long long myUin, long long groupUin, int isFlash, const void* picData, int picSize)
{
	g_lastUtf8Ret.clear();
	SetLastErr(XLZ_E_OK, "");
	if(picData == nullptr || picSize <= 0)
	{
		SetLastErr(XLZ_E_INVALID_ARG, "图片数据为空");
		ForceLog(std::string("[桥接] UploadGroupImage 图片数据为空 size=") + std::to_string(picSize));
		return g_lastUtf8Ret.c_str();
	}
	DebugLog(std::string("XLZ_Bridge_UploadGroupImage: myUin=")+std::to_string(myUin)+", groupUin="+std::to_string(groupUin)+", size="+std::to_string(picSize));
	// 在C++层复制一份数据，确保框架读取时数据有效
	std::vector<char> buf(static_cast<const char*>(picData), static_cast<const char*>(picData)+picSize);
	g_lastUtf8Ret = xlz::UploadGroupImage(g_sdk, myUin, groupUin, isFlash!=0, buf.data(), (uint32_t)picSize);
	DebugLog(std::string("XLZ_Bridge_UploadGroupImage: ret=")+g_lastUtf8Ret);
	return g_lastUtf8Ret.c_str();
}

// 开关异步事件派发：1=事件排队到工作线程执行（回调立即返回 0，不再拦截后续插件）
XLZ_API void XLZ_CALL XLZ_Bridge_SetAsync(int enabled)
{
	g_asyncEnabled.store(enabled!=0);
	ForceLog(std::string("XLZ_Bridge_SetAsync: ")+(enabled!=0?"1":"0"));
}

// ===== 事件转发（空壳，全部转 Python）=====
static bool IsNoArgCallback(const std::string& func)
{
	return func=="on_enable"
		|| func=="on_disable"
		|| func=="on_uninstall"
		|| func=="on_setting";
}

static int PyCallEventWithReturn(const std::string& func, const std::string& dictLiteral)
{
	if(g_pyPayloadDirUtf8.empty() || g_pyModuleName.empty()){
		ForceLog(std::string("PyCallEventWithReturn: not ready, func=")+func);
		std::lock_guard<std::mutex> lock(g_stateMutex);
		if(g_pyPayloadDirUtf8.empty() || g_pyModuleName.empty()){
			// 用当前DLL自身路径定位状态文件，不依赖可能为空的全局变量
			wchar_t selfW[MAX_PATH]={};
			HMODULE hSelf=nullptr;
			::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCWSTR)&PyCallEventWithReturn,&hSelf);
			if(hSelf) ::GetModuleFileNameW(hSelf,selfW,MAX_PATH);
			const std::string selfPath = WU8(selfW);
			const std::string selfDir = selfPath.substr(0, selfPath.find_last_of("\\/"));
			ForceLog(std::string("PyCallEventWithReturn: self dll=")+selfPath);
			// 扫描 selfDir 下所有 .xlz_pystate_*.txt 文件
			std::string foundState;
			{
				const std::wstring pat = U8W(selfDir) + L"\\.xlz_pystate_*.txt";
				WIN32_FIND_DATAW fd{};
				HANDLE h=::FindFirstFileW(pat.c_str(),&fd);
				if(h!=INVALID_HANDLE_VALUE){
					foundState = selfDir + "\\" + WU8(fd.cFileName);
					::FindClose(h);
				}
			}
			ForceLog(std::string("PyCallEventWithReturn: state file=")+foundState);
			if(!foundState.empty()){
				std::ifstream sf(U8W(foundState).c_str());
				if(sf){
					std::string payloadDir, moduleName, apiData, pluginKey;
					std::getline(sf, payloadDir);
					std::getline(sf, moduleName);
					std::getline(sf, apiData);
					std::getline(sf, pluginKey);
					ForceLog(std::string("PyCallEventWithReturn: state payloadDir=")+payloadDir+", module="+moduleName);
					if(!payloadDir.empty() && !moduleName.empty()){
						g_pyPayloadDirUtf8 = payloadDir;
						g_pyModuleName = moduleName;
						g_dllPathUtf8 = selfPath;
						g_dllDirUtf8 = selfDir;
						if(!apiData.empty()) g_sdk.Initialize(apiData.c_str(), pluginKey.c_str());
						if(!InitPythonBridge()) { ForceLog("PyCallEventWithReturn: restore InitPythonBridge failed"); return 0; }
						ForceLog("PyCallEventWithReturn: restored state from file ok");
					}
				} else {
					ForceLog("PyCallEventWithReturn: state file open failed");
				}
			}
		}
		if(g_pyPayloadDirUtf8.empty() || g_pyModuleName.empty()){
			ForceLog("PyCallEventWithReturn: still not ready, giving up");
			return 0;
		}
	}
	ForceLog(std::string("PyCallEventWithReturn: executing func=")+func+", PyRun="+(g_PyRun_SimpleString?"ok":"NULL"));
	// 返回值 / 事件数据文件按线程隔离，避免并发事件互相覆盖
	const std::string tid = std::to_string(::GetCurrentThreadId());
	const std::string retFile = g_pyPayloadDirUtf8 + "\\_xlz_ret_" + tid + ".txt";
	// 事件数据一律走「文件 + json.loads」，绝不拼进 Python 源码：
	// CPython 3.14 自由线程版会把源码里的字符串字面量内部化并永久驻留，每个事件约 8.2 KB 不释放；
	// json.loads 产生的是普通可回收对象（实测 0.00 KB/次）。
	const std::string evFile = g_pyPayloadDirUtf8 + "\\_xlz_ev_" + tid + ".json";
	const bool hasData = !IsNoArgCallback(func);
	bool useFile = false;
	if(hasData){
		try{
			std::ofstream ef(U8W(evFile).c_str(), std::ios::binary | std::ios::trunc);
			if(ef){
				ef.write(dictLiteral.data(), (std::streamsize)dictLiteral.size());
				ef.flush();
				ef.close();
				std::error_code ec;
				const auto sz = std::filesystem::file_size(U8W(evFile), ec);
				useFile = !ec && sz == dictLiteral.size();
			}
		}catch(...){ useFile = false; }
		if(!useFile){
			// 极端情况（目录只读 / 磁盘满）退回到旧的源码字面量方式：事件不能丢，
			// 只是这一次派发会重新走「字面量会被内部化」的老路。
			ForceLog("PyCallEventWithReturn: event file write failed, fallback to inline literal");
		}
	}
	std::ostringstream py;
	py << "import sys, os, importlib.util, json\n";
	py << "def _xlz_call_" << EscapePy(g_pyModuleName) << "():\n";
	py << "    _base=r'" << EscapePy(g_pyPayloadDirUtf8) << "'\n";
	py << "    _dll_dir=r'" << EscapePy(g_dllDirUtf8) << "'\n";
	py << "    _py_dir=r'" << EscapePy(g_pyRuntimeDirUtf8) << "'\n";
	py << "    _py_dlls=_py_dir + r'\\DLLs'\n";
	py << "    for _p in (_base, _base + r'\\py_payload', _dll_dir, _py_dir, _py_dlls):\n";
	py << "        if _p and _p not in sys.path: sys.path.insert(0,_p)\n";
	py << "    _mod=r'" << EscapePy(g_pyModuleName) << "'\n";
	py << "    _pm_path=os.path.join(_base,'plugin_main.py')\n";
	py << "    if not os.path.isfile(_pm_path): _pm_path=os.path.join(_base,'py_payload','plugin_main.py')\n";
	py << "    if _mod in sys.modules:\n";
	py << "        _pm=sys.modules[_mod]\n";
	py << "    else:\n";
	py << "        _sp=importlib.util.spec_from_file_location(_mod,_pm_path)\n";
	py << "        _pm=importlib.util.module_from_spec(_sp)\n";
	py << "        sys.modules[_mod]=_pm\n";
	py << "        _sp.loader.exec_module(_pm)\n";
	py << "    _ret=0\n";
	py << "    try:\n";
	if(useFile){
		py << "        try:\n";
		py << "            with open(r'" << EscapePy(evFile) << "','rb') as _f: _data=json.loads(_f.read().decode('utf-8','replace'))\n";
		py << "        except Exception:\n";
		py << "            _data={}\n";
		py << "        _ret=getattr(_pm,'" << func << "',lambda e:0)(_data)\n";
	}else if(hasData){
		py << "        _ret=getattr(_pm,'" << func << "',lambda e:0)(" << dictLiteral << ")\n";
	}else{
		py << "        _ret=getattr(_pm,'" << func << "',lambda:0)()\n";
	}
	py << "        _ret=int(_ret) if _ret is not None else 0\n";
	py << "    except Exception:\n";
	py << "        import traceback\n";
	py << "        open('debug.log','a',encoding='utf-8').write('[event] '+traceback.format_exc()+'\\n')\n";
	py << "    open(r'" << EscapePy(retFile) << "','w').write(str(_ret))\n";
	py << "    return _ret\n";
	py << "_xlz_call_" << EscapePy(g_pyModuleName) << "()\n";
	if(!RunPy(py.str())){ if(useFile) ::DeleteFileW(U8W(evFile).c_str()); return 0; }
	std::string ret_str;
	try{
		std::ifstream f(U8W(retFile).c_str());
		if(f) std::getline(f, ret_str);
	}catch(...){}
	::DeleteFileW(U8W(retFile).c_str());
	if(useFile) ::DeleteFileW(U8W(evFile).c_str());
	return ret_str.empty() ? 0 : std::stoi(ret_str);
}

static void PyCallEvent(const std::string& func, const std::string& dictLiteral)
{
	PyCallEventWithReturn(func, dictLiteral);
}

static void AsyncWorkerLoop()
{
	ForceLog("AsyncWorkerLoop: started");
	for(;;){
		AsyncJob job;
		{
			std::unique_lock<std::mutex> lk(g_asyncMutex);
			g_asyncCv.wait(lk, []{ return g_asyncStop.load() || !g_asyncQueue.empty(); });
			if(g_asyncStop.load() && g_asyncQueue.empty()) break;
			job = std::move(g_asyncQueue.front());
			g_asyncQueue.pop_front();
		}
		PyCallEventWithReturn(job.func, job.dictLiteral);
	}
	ForceLog("AsyncWorkerLoop: stopped");
}

static void EnsureAsyncWorker()
{
	if(!g_asyncWorker.joinable()){
		g_asyncStop.store(false);
		g_asyncWorker = std::thread(AsyncWorkerLoop);
	}
}

static void StopAsyncWorker()
{
	// 若在异步工作线程内调用（例如 Python 线程触发了卸载），不能 join 自己
	if(!g_asyncWorker.joinable()) return;
	if(g_asyncWorker.get_id() == std::this_thread::get_id()) return;
	g_asyncStop.store(true);
	g_asyncCv.notify_all();
	g_asyncWorker.join();
	{
		std::lock_guard<std::mutex> lk(g_asyncMutex);
		g_asyncQueue.clear();
	}
}

// 事件派发入口：异步开启时入队并立即返回 0；否则同步执行并返回 handle 结果
static int DispatchEvent(const std::string& func, const std::string& dictLiteral)
{
	if(g_asyncEnabled.load()){
		EnsureAsyncWorker();
		{
			std::lock_guard<std::mutex> lk(g_asyncMutex);
			g_asyncQueue.push_back(AsyncJob{func, dictLiteral});
		}
		g_asyncCv.notify_one();
		return 0;
	}
	return PyCallEventWithReturn(func, dictLiteral);
}

XLZ_API int XLZ_CALL RecviceGroupMesg(void* data)
{
	const auto* ev=reinterpret_cast<const xlz::GroupMessageEvent*>(data);
	if(!ev){ DebugLog("RecviceGroupMesg: null data"); return 0; }
	const std::string msg = xlz::GetGroupMessageContentUtf8(*ev);
	DebugLog(std::string("RecviceGroupMesg: group=")+std::to_string((long long)ev->MessageGroupUin)+", sender="+std::to_string((long long)ev->SenderUin)+", msg="+msg);
	std::ostringstream d;
	d << "{\"my_uin\":" << ev->MyUin
	  << ",\"group_uin\":" << ev->MessageGroupUin
	  << ",\"sender_uin\":" << ev->SenderUin
	  << ",\"message_req\":" << ev->MessageReq
	  << ",\"message_receive_time\":" << ev->MessageReceiveTime
	  << ",\"message_send_time\":" << ev->MessageSendTime
	  << ",\"message_random\":" << ev->MessageRandom
	  << ",\"message_clip\":" << ev->MessageClip
	  << ",\"message_clip_count\":" << ev->MessageClipCount
	  << ",\"message_clip_id\":" << ev->MessageClipId
	  << ",\"message_type\":" << ev->MessageType
	  << ",\"bubble_id\":" << ev->BubbleId
	  << ",\"group_chat_level\":" << ev->GroupChatLevel
	  << ",\"pendant_id\":" << ev->PendantId
	  << ",\"anonymous_id\":" << ev->AnonymousId
	  << ",\"font_id\":" << ev->FontId
	  << ",\"message\":\"" << EscapeJson(msg) << "\"";
	d << ",\"group_name\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->GroupName?ev->GroupName:"")) << "\"";
	d << ",\"card\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->Card?ev->Card:"")) << "\"";
	d << ",\"sender_title\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->SenderTitle?ev->SenderTitle:"")) << "\"";
	d << ",\"reply_message\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->ReplyMessage?ev->ReplyMessage:"")) << "\"";
	d << ",\"anonymous_nickname\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->AnonymousNickname?ev->AnonymousNickname:"")) << "\"";
	d << ",\"reserved_parameters\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->ReservedParameters?ev->ReservedParameters:"")) << "\"";
	d << "}";
	return DispatchEvent("on_group_message", d.str());
}

XLZ_API int XLZ_CALL RecvicePrivateMsg(void* data)
{
	const auto* ev=reinterpret_cast<const xlz::PrivateMessageEvent*>(data);
	if(!ev){ DebugLog("RecvicePrivateMsg: null data"); return 0; }
	DebugLog(std::string("RecvicePrivateMsg: sender=")+std::to_string((long long)ev->SenderUin));
	std::ostringstream d;
	d << "{\"my_uin\":" << ev->MyUin
	  << ",\"sender_uin\":" << ev->SenderUin
	  << ",\"message_req\":" << ev->MessageReq
	  << ",\"message_seq\":" << ev->MessageSeq
	  << ",\"message_receive_time\":" << ev->MessageReceiveTime
	  << ",\"message_group_uin\":" << ev->MessageGroupUin
	  << ",\"message_send_time\":" << ev->MessageSendTime
	  << ",\"message_random\":" << ev->MessageRandom
	  << ",\"message_clip\":" << ev->MessageClip
	  << ",\"message_clip_count\":" << ev->MessageClipCount
	  << ",\"message_clip_id\":" << ev->MessageClipId
	  << ",\"bubble_id\":" << ev->BubbleId
	  << ",\"message_type\":" << ev->MessageType
	  << ",\"message_sub_type\":" << ev->MessageSubType
	  << ",\"message_sub_temporary_type\":" << ev->MessageSubTemporaryType
	  << ",\"red_envelope_type\":" << ev->RedEnvelopeType
	  << ",\"source_event_uin\":" << ev->SourceEventUin
	  << ",\"msg_group_id\":" << ev->MsgGroupId
	  << ",\"message\":\"" << EscapeJson(xlz::GetPrivateMessageContentUtf8(*ev)) << "\"";
	d << ",\"source_event_uin_name\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->SourceEventUinName?ev->SourceEventUinName:"")) << "\"";
	d << ",\"file_id\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->FileId?ev->FileId:"")) << "\"";
	d << ",\"file_md5\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->FileMd5?ev->FileMd5:"")) << "\"";
	d << ",\"file_name\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->FileName?ev->FileName:"")) << "\"";
	d << "}";
	return DispatchEvent("on_private_message", d.str());
}

XLZ_API int XLZ_CALL RecviceEventCallBack(void* data)
{
	const auto* ev=reinterpret_cast<const xlz::EventTypeBase*>(data);
	if(!ev) return 0;
	std::ostringstream d;
	d << "{\"my_uin\":" << ev->MyUin
	  << ",\"event_type\":" << ev->EventType
	  << ",\"event_sub_type\":" << ev->EventSubType
	  << ",\"trigger_uin\":" << ev->TriggerUin
	  << ",\"source_group_uin\":" << ev->SourceGroupUin
	  << ",\"operate_uin\":" << ev->OperateUin
	  << ",\"message_seq\":" << ev->MessageSeq
	  << ",\"message_time\":" << ev->MessageTime
	  << ",\"message\":\"" << EscapeJson(xlz::GetEventMessageContentUtf8(*ev)) << "\"";
	d << ",\"group_name\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->GroupName?ev->GroupName:"")) << "\"";
	d << ",\"operate_uin_name\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->OperateUinName?ev->OperateUinName:"")) << "\"";
	d << ",\"trigger_uin_name\":\"" << EscapeJson(xlz::Usc2AnsiToUtf8(ev->TriggerUinName?ev->TriggerUinName:"")) << "\"";
	d << "}";
	return DispatchEvent("on_event_message", d.str());
}

XLZ_API int XLZ_CALL RotbotAppEnable(){return PyCallEventWithReturn("on_enable","{}");}
XLZ_API int XLZ_CALL AppSetting(){PyCallEvent("on_setting","{}");return 0;}
XLZ_API void XLZ_CALL AppUninstall(){
	PyCallEvent("on_uninstall","{}");
	StopAsyncWorker();
	std::lock_guard<std::mutex> lock(g_stateMutex);
	if(!g_pyModuleName.empty() && g_PyRun_SimpleString){
		std::ostringstream py;
		py << "import sys\n";
		py << "_mod=r'" << EscapePy(g_pyModuleName) << "'\n";
		py << "if _mod in sys.modules:\n";
		py << "    del sys.modules[_mod]\n";
		RunPy(py.str());
	}
	g_pyModuleName.clear();
	g_pyPayloadDirUtf8.clear();
}
XLZ_API void XLZ_CALL AppDisabled(){PyCallEvent("on_disable","{}");StopAsyncWorker();}
XLZ_API void XLZ_CALL GetSMSVerificationCode(long long qq,void* phone){(void)qq;(void)phone;}
XLZ_API void XLZ_CALL SliderRecognition(long long qq,void* url){(void)qq;(void)url;}

XLZ_API const char* XLZ_CALL apprun(const char* pluginkey,const char* apidata)
{
	DebugLog("===== apprun enter =====");

	auto looksLikeApiData = [](const char* s)->bool{
		if(!s) return false;
		if(std::strchr(s,'{')==nullptr || std::strchr(s,':')==nullptr) return false;
		if(std::strstr(s,"output")!=nullptr) return false;
		if(std::strstr(s,"_输出日志__")!=nullptr) return true;
		return true;
	};
	const char* apiDataJson=nullptr;
	const char* pluginKeyRaw=nullptr;
	const size_t len1=pluginkey?std::strlen(pluginkey):0;
	const size_t len2=apidata?std::strlen(apidata):0;
	if(!looksLikeApiData(pluginkey) && looksLikeApiData(apidata)) { pluginKeyRaw=pluginkey; apiDataJson=apidata; }
	else if(looksLikeApiData(pluginkey) && !looksLikeApiData(apidata)) { pluginKeyRaw=apidata; apiDataJson=pluginkey; }
	else if(len2>=len1) { pluginKeyRaw=pluginkey; apiDataJson=apidata; }
	else { pluginKeyRaw=apidata; apiDataJson=pluginkey; }

	DebugLog(std::string("apprun normalized key len=")+std::to_string(pluginKeyRaw?std::strlen(pluginKeyRaw):0)+", api len="+std::to_string(apiDataJson?std::strlen(apiDataJson):0));

	g_sdk.Initialize(apiDataJson,pluginKeyRaw);
	if(!InitPythonBridge()){
		DebugLog("apprun: InitPythonBridge failed");
		if(g_debugEnabled) xlz::OutputLog(g_sdk,"[PythonCompat] Python bridge init failed");
		return "{}";
	}
	if(!SetupPayload(pluginKeyRaw)){
		DebugLog("apprun: SetupPayload failed");
		if(g_debugEnabled) xlz::OutputLog(g_sdk,"[PythonCompat] Payload setup failed");
		return "{}";
	}

	const std::string infoFile=g_pyPayloadDirUtf8+"\\.xlz_appinfo.txt";
	DebugLog(std::string("apprun payload dir=")+g_pyPayloadDirUtf8);
	DebugLog(std::string("apprun info file=")+infoFile);
	DebugLog(std::string("apprun module name=")+g_pyModuleName);
	DebugLog(std::string("apprun dll path=")+g_dllPathUtf8);
	std::ostringstream py;
	py << "import sys,traceback\n";
	py << "_base=r'" << EscapePy(g_pyPayloadDirUtf8) << "'\n";
	py << "_dll_dir=r'" << EscapePy(g_dllDirUtf8) << "'\n";
	py << "_py_dir=r'" << EscapePy(g_pyRuntimeDirUtf8) << "'\n";
	py << "_py_dlls=_py_dir + r'\\DLLs'\n";
	py << "for _p in (_base, _base + r'\\py_payload', _dll_dir, _py_dir, _py_dlls):\n";
	py << "    if _p and _p not in sys.path: sys.path.insert(0,_p)\n";
	py << "import os\n";
	py << "import importlib.util\n";
	py << "if 'xlz_sdk' in sys.modules: del sys.modules['xlz_sdk']\n";
	py << "_mod=r'" << EscapePy(g_pyModuleName) << "'\n";
	py << "if _mod in sys.modules: del sys.modules[_mod]\n";
	py << "# 清除所有旧的同 pluginkey 模块缓存，防止积累\n";
	py << "_pfx='xlz_plugin_main_" << EscapePy(BuildSafePluginDirKey(pluginKeyRaw)) << "_'\n";
	py << "_removed=[_k for _k in list(sys.modules.keys()) if _k.startswith(_pfx)]\n";
	py << "for _k in _removed: del sys.modules[_k]\n";
	py << "open('debug.log','a',encoding='utf-8').write('[apprun] cleared old module cache: '+str(_removed)+'\\n') if _removed else None\n";
	py << "os.environ['PATH'] = _dll_dir + ';' + _py_dir + ';' + _py_dlls + ';' + os.environ.get('PATH','')\n";
	py << "try:\n";
	py << "    os.add_dll_directory(_dll_dir)\n";
	py << "    os.add_dll_directory(_py_dir)\n";
	py << "    os.add_dll_directory(_py_dlls)\n";
	py << "except Exception:\n";
	py << "    pass\n";
	py << "try:\n";
	py << "    _mod=r'" << EscapePy(g_pyModuleName) << "'\n";
	py << "    _pm_path=os.path.join(_base,'plugin_main.py')\n";
	py << "    if not os.path.isfile(_pm_path): _pm_path=os.path.join(_base,'py_payload','plugin_main.py')\n";
	py << "    if _mod in sys.modules:\n";
	py << "        _pm=sys.modules[_mod]\n";
	py << "    else:\n";
	py << "        _sp=importlib.util.spec_from_file_location(_mod,_pm_path)\n";
	py << "        _pm=importlib.util.module_from_spec(_sp)\n";
	py << "        sys.modules[_mod]=_pm\n";
	py << "        _sp.loader.exec_module(_pm)\n";
	py << "    _ctx={'pluginkey':'" << EscapePy(AcpToUtf8(pluginKeyRaw)) << "','dll_path':r'" << EscapePy(g_dllPathUtf8) << "'}\n";
	py << "    _info=_pm.apprun(_ctx)\n";
	py << "    def _flat(_v):\n";
	py << "        return str(_v or '').replace('\\\\','\\\\\\\\').replace('\\r','\\\\r').replace('\\n','\\\\n')\n";
	py << "    open(r'" << EscapePy(infoFile) << "','w',encoding='utf-8').write('\\n'.join([\n";
	py << "f\"app_name={_flat(_info.get('app_name',''))}\",\n";
	py << "f\"author={_flat(_info.get('author',''))}\",\n";
	py << "f\"app_version={_flat(_info.get('app_version',''))}\",\n";
	py << "f\"description={_flat(_info.get('description',''))}\",\n";
	py << "f\"permissions={','.join(_info.get('permissions') or [])}\"\n";
	py << "]))\n";
	py << "except Exception:\n";
	py << "    open('debug.log','a',encoding='utf-8').write('[python] '+traceback.format_exc()+'\\n')\n";
	py << "    raise\n";
	if(!RunPy(py.str())){
		DebugLog("apprun: RunPy plugin_main.apprun failed");
		if(g_debugEnabled) xlz::OutputLog(g_sdk,"[PythonCompat] plugin_main.apprun execute failed");
		return "{}";
	}

	std::string name,author,version,desc,perms;
	const std::string txt=ReadAllText(infoFile);
	DebugLog(std::string("apprun info file bytes=")+std::to_string(txt.size()));
	if(!txt.empty()){
		std::istringstream in(txt);
		for(std::string line;std::getline(in,line);){
			auto p=line.find('='); if(p==std::string::npos) continue;
			auto k=line.substr(0,p),v=line.substr(p+1);
			if(k=="app_name") name=v;
			else if(k=="author") author=v;
			else if(k=="app_version") version=v;
			else if(k=="description") desc=UnescapeFlatText(v);
			else if(k=="permissions") perms=v;
		}
	}

	if(name.empty() || author.empty() || version.empty()){
		DebugLog(std::string("apprun missing fields name=")+name+", author="+author+", version="+version);
		if(g_debugEnabled) xlz::OutputLog(g_sdk,"[PythonCompat] app_name/author/app_version is empty");
		return "{}";
	}

	xlz::AppInfoBuilder info;
	info.SetAppName(name.c_str());
	info.SetAuthor(author.c_str());
	info.SetAppVersion(version.c_str());
	info.SetDescription(desc.c_str());
	info.SetPluginEnabledAddress((uintptr_t)&RotbotAppEnable);
	info.SetPrivateMessageAddress((uintptr_t)&RecvicePrivateMsg);
	info.SetGroupMessageAddress((uintptr_t)&RecviceGroupMesg);
	info.SetEventMessageAddress((uintptr_t)&RecviceEventCallBack);
	info.SetPluginSettingAddress((uintptr_t)&AppSetting);
	info.SetPluginUninstallAddress((uintptr_t)&AppUninstall);
	info.SetPluginDisabledAddress((uintptr_t)&AppDisabled);
	info.SetSmsCodeHandlerAddress((uintptr_t)&GetSMSVerificationCode);
	info.SetSliderHandlerAddress((uintptr_t)&SliderRecognition);
	info.RequestPermissionByName(xlz::kApiName_OutputLog_Utf8,"debug log");
	info.RequestPermissionByName(xlz::kApiName_SendGroupMessage_Utf8,"send group message");
	info.RequestPermissionByName(xlz::kApiName_UploadGroupImage_Utf8,"upload group image");

	// 根据 Python 返回的 permissions 动态申请权限
	if(!perms.empty()){
		// 建立中文权限名到 kApiName 的映射
		static const struct { const char* zh; const char* api; } kPermMap[] = {
			{"\xE8\xBE\x93\xE5\x87\xBA\xE6\x97\xA5\xE5\xBF\x97", xlz::kApiName_OutputLog_Utf8},
			{"\xE5\x8F\x91\xE9\x80\x81\xE5\xA5\xBD\xE5\x8F\x8B\xE6\xB6\x88\xE6\x81\xAF", xlz::kApiName_SendFriendMessage_Utf8},
			{"\xE5\x8F\x91\xE9\x80\x81\xE7\xBE\xA4\xE6\xB6\x88\xE6\x81\xAF", xlz::kApiName_SendGroupMessage_Utf8},
			{"\xE5\x8F\x96\xE6\xA1\x86\xE6\x9E\xB6\x51\x51", xlz::kApiName_GetFrameworkQQ_Utf8},
			{"\xE5\x8F\x96\xE7\xBE\xA4\xE5\x88\x97\xE8\xA1\xA8", xlz::kApiName_GetGroupList_Utf8},
			{"\xE5\x8F\x96\xE7\xBE\xA4\xE6\x88\x90\xE5\x91\x98\xE5\x88\x97\xE8\xA1\xA8", xlz::kApiName_GetGroupMemberList_Utf8},
			{"\xE5\x8F\x91\xE9\x80\x81\xE7\xBE\xA4\xE4\xB8\xB4\xE6\x97\xB6\xE6\xB6\x88\xE6\x81\xAF", xlz::kApiName_SendGroupTemporaryMessage_Utf8},
			{"\xE5\x8F\x91\xE9\x80\x81\xE7\xBE\xA4json\xE6\xB6\x88\xE6\x81\xAF", xlz::kApiName_SendGroupJsonMessage_Utf8},
			{"\xE4\xB8\x8A\xE4\xBC\xA0\xE5\xA5\xBD\xE5\x8F\x8B\xE5\x9B\xBE\xE7\x89\x87", xlz::kApiName_UploadFriendImage_Utf8},
			{"\xE4\xB8\x8A\xE4\xBC\xA0\xE7\xBE\xA4\xE5\x9B\xBE\xE7\x89\x87", xlz::kApiName_UploadGroupImage_Utf8},
			{"\xE4\xB8\x8A\xE4\xBC\xA0\xE5\xA5\xBD\xE5\x8F\x8B\xE8\xAF\xAD\xE9\x9F\xB3", xlz::kApiName_UploadFriendAudio_Utf8},
			{"\xE4\xB8\x8A\xE4\xBC\xA0\xE7\xBE\xA4\xE8\xAF\xAD\xE9\x9F\xB3", xlz::kApiName_UploadGroupAudio_Utf8},
			{"\xE4\xB8\x8A\xE4\xBC\xA0\xE7\xBE\xA4\xE6\x96\x87\xE4\xBB\xB6", xlz::kApiName_UploadGroupFile_Utf8},
			{"\xE7\xBE\xA4\xE8\x81\x8A\xE6\x89\x93\xE5\x8D\xA1", xlz::kApiName_GroupCheckIn_Utf8},
			{"\xE5\x88\x86\xE4\xBA\xAB\xE9\x9F\xB3\xE4\xB9\x90", xlz::kApiName_ShareMusic_Utf8},
			{"\xE5\x8F\x96\xE5\xA5\xBD\xE5\x8F\x8B\xE6\x96\x87\xE4\xBB\xB6\xE4\xB8\x8B\xE8\xBD\xBD\xE5\x9C\xB0\xE5\x9D\x80", xlz::kApiName_GetFriendFileDownloadUrl_Utf8},
			{"\xE6\x92\xA4\xE5\x9B\x9E\xE6\xB6\x88\xE6\x81\xAF_\xE7\xBE\xA4\xE8\x81\x8A", xlz::kApiName_RecallGroupMessage_Utf8},
			{"\xE7\xA6\x81\xE8\xA8\x80\xE7\xBE\xA4\xE6\x88\x90\xE5\x91\x98", xlz::kApiName_MuteGroupMember_Utf8},
			{"\xE5\x88\xA0\xE9\x99\xA4\xE7\xBE\xA4\xE6\x88\x90\xE5\x91\x98", xlz::kApiName_RemoveGroupMember_Utf8},
			{"\xE5\xA4\x84\xE7\x90\x86\xE5\xA5\xBD\xE5\x8F\x8B\xE9\xAA\x8C\xE8\xAF\x81\xE4\xBA\x8B\xE4\xBB\xB6", xlz::kApiName_HandleFriendVerificationEvent_Utf8},
			{"\xE5\xA4\x84\xE7\x90\x86\xE7\xBE\xA4\xE9\xAA\x8C\xE8\xAF\x81\xE4\xBA\x8B\xE4\xBB\xB6", xlz::kApiName_HandleGroupVerificationEvent_Utf8},
			{"\xE5\x8F\x96\xE7\xAE\xA1\xE7\x90\x86\xE5\xB1\x82\xE5\x88\x97\xE8\xA1\xA8", xlz::kApiName_GetAdministratorList_Utf8},
			{"\xE5\x8F\x96\xE5\x9B\xBE\xE7\x89\x87\xE4\xB8\x8B\xE8\xBD\xBD\xE5\x9C\xB0\xE5\x9D\x80", xlz::kApiName_GetImageDownloadUrl_Utf8},
			{"\xE5\xBC\xBA\xE5\x88\xB6\xE5\x8F\x96\xE6\x98\xB5\xE7\xA7\xB0", xlz::kApiName_GetNicknameForce_Utf8},
			{"\xE5\x8F\x96\xE6\x98\xB5\xE7\xA7\xB0_\xE4\xBB\x8E\xE7\xBC\x93\xE5\xAD\x98", xlz::kApiName_GetNicknameFromCache_Utf8},
			{"\xE5\x85\xA8\xE5\x91\x98\xE7\xA6\x81\xE8\xA8\x80", xlz::kApiName_MuteAll_Utf8},
			{"QQ\xE7\x82\xB9\xE8\xB5\x9E", xlz::kApiName_QQLike_Utf8},
			{"\xE5\x8F\x96\xE7\xBE\xA4\xE5\x90\x8D\xE7\x89\x87", xlz::kApiName_GetGroupCard_Utf8},
			{"\xE8\xAE\xBE\xE7\xBD\xAE\xE7\xBE\xA4\xE5\x90\x8D\xE7\x89\x87", xlz::kApiName_SetGroupCard_Utf8},
			{"\xE6\x8F\x90\xE5\x8F\x96\xE5\x9B\xBE\xE7\x89\x87\xE6\x96\x87\xE5\xAD\x97", xlz::kApiName_ExtractTextFromImage_Utf8},
			{"\xE8\xB0\x83\xE7\x94\xA8\xE6\x8C\x87\xE5\xAE\x9AOneBot\xE6\x8E\xA5\xE5\x8F\xA3", xlz::kApiName_CallOneBotInterface_Utf8},
			{"\xE5\x8F\x96\xE7\xBE\xA4\xE6\x88\x90\xE5\x91\x98\xE4\xBF\xA1\xE6\x81\xAF", xlz::kApiName_GetGroupMemberInfo_Utf8},
			{"\xE5\x8F\x96\xE6\x8F\x92\xE4\xBB\xB6\xE6\x95\xB0\xE6\x8D\xAE\xE7\x9B\xAE\xE5\xBD\x95", xlz::kApiName_GetPluginDataDirectory_Utf8},
			{"\xE9\x87\x8D\xE8\xBD\xBD\xE8\x87\xAA\xE8\xBA\xAB", xlz::kApiName_ReloadItSelf_Utf8},
			{nullptr, nullptr}
		};
		for(const auto& perm : Split(perms, ',')){
			const std::string p = [](std::string s){
				while(!s.empty() && (s.front()==' '||s.front()=='\t')) s.erase(s.begin());
				while(!s.empty() && (s.back()==' '||s.back()=='\t')) s.pop_back();
				return s;
			}(perm);
			if(p.empty()) continue;
			bool found = false;
			for(int i = 0; kPermMap[i].zh != nullptr; ++i){
				if(p == kPermMap[i].zh){
					info.RequestPermissionByName(kPermMap[i].api, p.c_str());
					found = true;
					break;
				}
			}
			if(!found){
				// 未知权限名直接用原字符串申请
				info.RequestPermissionByName(p.c_str(), p.c_str());
			}
		}
	}

	g_appInfoJsonAcp=Utf8ToAcpLossy(info.BuildJsonUtf8());
	// 持久化状态，供事件回调实例恢复
	{
		const std::string stateFile = g_dllDirUtf8 + "\\.xlz_pystate_" + BuildSafePluginDirKey(g_dllPathUtf8.c_str()) + ".txt";
		std::ofstream sf(U8W(stateFile).c_str());
		if(sf){
			sf << g_pyPayloadDirUtf8 << "\n";
			sf << g_pyModuleName << "\n";
			sf << (apiDataJson?apiDataJson:"") << "\n";
			sf << (pluginKeyRaw?pluginKeyRaw:"") << "\n";
		}
	}
	DebugLog(std::string("apprun success, appinfo bytes=")+std::to_string(g_appInfoJsonAcp.size()));
	return g_appInfoJsonAcp.c_str();
}
