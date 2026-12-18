// hidesuwa-chat - lightweight standalone Win32 agent (native UI + WinHTTP chat/tool loop).
#define _WIN32_WINNT 0x0601
#define NOMINMAX
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <commctrl.h>
#include <imm.h>
#include <objbase.h>
#include <gdiplus.h>
#define _RICHEDIT_VER 0x0500
#include <richedit.h>
#include <string>
#include <vector>
#include <thread>
#include <functional>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "json.hpp"

using std::wstring;
using std::string;

static const UINT WM_APP_TRAY = WM_APP + 1;
static const UINT WM_APP_AGENT_DONE = WM_APP + 5;
static const UINT WM_APP_SUMMARY_DONE = WM_APP + 6;
static const UINT WM_APP_SHOW = WM_APP + 4;
static const UINT WM_APP_AGENT_STREAM = WM_APP + 7;

static const int IDC_INPUT = 1001;
static const int IDC_REPLY = 1002;

static const int IDM_TOGGLE = 1;
static const int IDM_NEW = 2;
static const int IDM_EXIT = 4;

static const int ID_HOTKEY = 1;
static const UINT_PTR IDT_HIDE = 1;
static const UINT_PTR IDT_CUE = 2;
static const UINT_PTR IDT_SELSCROLL = 3;

static const wchar_t* kClassName = L"HidesuwaChatBarWindow";
static const wchar_t* kTitle = L"hidesuwa-chat";
static const wchar_t* kPlaceholder = L"."; // empty input placeholder: a single dot
static const wchar_t* kCueNew = L"新会话";
static const wchar_t* kCueKey = L"首次使用：粘贴 API Key 后按回车";

// Wide literals via \u escapes to stay independent of source encoding.
static const wchar_t* TXT_PROCESSING = L"处理中";
static const wchar_t* TXT_COPIED = L"已复制到剪贴板";
static const wchar_t* TXT_UNCOPIED = L"未复制，点击查看回复";
static const wchar_t* TXT_SEND_FAIL = L"发送失败";
static const wchar_t* TXT_MODEL_ERR = L"模型返回了错误";
static const wchar_t* TXT_PI_GONE = L"连接已断开，下次发送会自动重连";
static const wchar_t* TXT_EXT_ERR = L"扩展错误：";
static const wchar_t* TXT_OP_FAIL = L"操作失败：";
static const wchar_t* TXT_UNKNOWN = L"未知错误";
static const wchar_t* TXT_NO_PI = L"未找到 pi，请确认已安装 pi.dev CLI";
static const wchar_t* TXT_SPAWN_FAIL = L"启动 pi 失败：";
static const wchar_t* TXT_SPAWN_PIPE = L"启动 pi 失败：创建管道失败";

// Menu text.
static const wchar_t* TXT_M_TOGGLE = L"显示 / 隐藏";
static const wchar_t* TXT_M_NEW = L"新会话";
static const wchar_t* TXT_M_EXIT = L"退出";

struct Config {
  wstring hotkey = L"Control+Shift+Space";
  bool hideOnBlur = false;
  bool autoCopy = true;
  bool showOnStart = false;
  bool contentProtection = true;
  bool hasWindow = false;
  int winX = 0;
  int winY = 0;
  int winW = 300;
  wstring model = L"deepseek-flash";
  wstring thinking = L"high";
  wstring baseUrl = L"https://api.deepseek.com";
};

struct RectI {
  int l = 0, t = 0, r = 0, b = 0;
};

enum UiState { S_IDLE, S_WORKING, S_COPIED, S_UNCOPIED };

static HINSTANCE g_inst = nullptr;
static HWND g_hwnd = nullptr;
static HWND g_edit = nullptr;
static HWND g_reply = nullptr;
static HFONT g_font = nullptr;
static HFONT g_fontInd = nullptr;
static HBRUSH g_whiteBrush = nullptr;
static UINT g_dpi = 96;

static Config g_cfg;
static UiState g_state = S_IDLE;
static bool g_busy = false;
static bool g_expanded = false;
static bool g_replyScroll = false;
static int g_winW = 300;
static int g_winH = 30;
static int g_barH = 30;
static int g_panelH = 0;
static int g_replyW = 0;
static int g_replyH = 0;
static RectI g_barR, g_indR, g_panelR, g_replyR;
static wstring g_lastReply, g_error;
static bool g_lastOk = false;
static bool g_quitting = false;
static ULONGLONG g_ignoreBlurUntil = 0;
static wstring g_cueOverride;
static ULONGLONG g_cueUntil = 0;

static wstring g_dataRoot, g_stateRoot, g_sessionsDir, g_workspaceDir, g_configPath;
static wstring g_exePath;
static bool g_useAds = false;
static bool g_adsMode = false;
static const wchar_t* kAdsPrefix = L"hidesuwa-ads:"; // logical prefix for state streams inside the exe

// Native agent state (main-thread fields are only touched from the UI thread).
static wstring g_apiKey;
static std::vector<std::string> g_history;
static int g_gen = 0;

struct PendingImage {
  string b64;
  string mime;
};
struct QueuedTask {
  wstring text;
  std::vector<PendingImage> images;
};
static std::vector<PendingImage> g_pendingImages;
static std::vector<QueuedTask> g_queue;

static bool g_trayAdded = false;
static HICON g_trayIcon = nullptr;

// ---------------------------------------------------------------- helpers

static int S(int v) { return MulDiv(v, static_cast<int>(g_dpi), 96); }

static UINT queryDpi(HWND h) {
  typedef UINT(WINAPI * GetDpiForWindowFn)(HWND);
  static GetDpiForWindowFn fn = nullptr;
  static bool init = false;
  if (!init) {
    init = true;
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (u) fn = reinterpret_cast<GetDpiForWindowFn>(reinterpret_cast<void*>(GetProcAddress(u, "GetDpiForWindow")));
  }
  if (fn && h) {
    UINT d = fn(h);
    if (d) return d;
  }
  HDC dc = GetDC(nullptr);
  UINT d = dc ? static_cast<UINT>(GetDeviceCaps(dc, LOGPIXELSX)) : 96;
  if (dc) ReleaseDC(nullptr, dc);
  return d ? d : 96;
}

static wstring utf8ToWide(const string& s) {
  if (s.empty()) return wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) return wstring();
  wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
  return w;
}

static string wideToUtf8(const wstring& w) {
  if (w.empty()) return string();
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return string();
  string s(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
  return s;
}

static bool isSpaceW(wchar_t c) {
  return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x3000 || c == 0xFEFF;
}

static wstring trimW(const wstring& w) {
  size_t a = 0, b = w.size();
  while (a < b && isSpaceW(w[a])) a++;
  while (b > a && isSpaceW(w[b - 1])) b--;
  return w.substr(a, b - a);
}

static string trimA(const string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
  return s.substr(a, b - a);
}

static wstring lowerW(wstring w) {
  for (auto& c : w) c = static_cast<wchar_t>(towlower(c));
  return w;
}

static bool fileExists(const wstring& p) {
  return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static bool isDir(const wstring& p) {
  DWORD a = GetFileAttributesW(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static wstring exeDir() {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
  wstring p(buf, n);
  size_t slash = p.find_last_of(L"\\/");
  return slash == wstring::npos ? L"." : p.substr(0, slash);
}

static wstring joinPath(const wstring& a, const wstring& b) {
  if (a.empty()) return b;
  if (a.back() == L'\\' || a.back() == L'/') return a + b;
  return a + L"\\" + b;
}

static void ensureDir(const wstring& p) {
  if (p.empty()) return;
  wstring cur;
  for (size_t i = 0; i < p.size(); i++) {
    cur.push_back(p[i]);
    if (p[i] == L'\\' || p[i] == L'/') {
      if (cur.size() > 1) CreateDirectoryW(cur.c_str(), nullptr);
    }
  }
  CreateDirectoryW(p.c_str(), nullptr);
}

// In single-exe (ADS) mode, state paths like "hidesuwa-ads:\sessions\latest.json" map
// to NTFS alternate data streams on the exe itself: <exe>:sessions_latest.json.
static wstring physicalPath(const wstring& path) {
  size_t prefixLen = wcslen(kAdsPrefix);
  if (!g_useAds || path.compare(0, prefixLen, kAdsPrefix) != 0) return path;
  wstring name = path.substr(prefixLen);
  size_t i = 0;
  while (i < name.size() && (name[i] == L'\\' || name[i] == L'/')) i++;
  name = name.substr(i);
  for (auto& c : name) {
    if (c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' || c == L'"' || c == L'<' || c == L'>' ||
        c == L'|')
      c = L'_';
  }
  return g_exePath + L":" + name;
}

static bool deleteFileAny(const wstring& path) { return DeleteFileW(physicalPath(path).c_str()) != 0; }

static bool readFileUtf8(const wstring& path, string& out) {
  HANDLE h = CreateFileW(physicalPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD size = GetFileSize(h, nullptr);
  out.clear();
  if (size != INVALID_FILE_SIZE && size > 0) {
    out.resize(size);
    DWORD rd = 0;
    if (ReadFile(h, &out[0], size, &rd, nullptr)) out.resize(rd);
    else out.clear();
  }
  CloseHandle(h);
  if (out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF && static_cast<unsigned char>(out[1]) == 0xBB &&
      static_cast<unsigned char>(out[2]) == 0xBF) {
    out.erase(0, 3);
  }
  return true;
}

static bool writeFileUtf8(const wstring& path, const string& data) {
  if (g_useAds && path.compare(0, wcslen(kAdsPrefix), kAdsPrefix) == 0) {
    wstring phys = physicalPath(path);
    HANDLE h = CreateFileW(phys.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &wr, nullptr);
    CloseHandle(h);
    return ok != 0 && wr == data.size();
  }
  wstring tmp = path + L".tmp";
  HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &wr, nullptr);
  CloseHandle(h);
  if (!ok) {
    DeleteFileW(tmp.c_str());
    return false;
  }
  if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return false;
  return true;
}

// Replace invalid/incomplete UTF-8 bytes with '?': fetched content and truncation may split sequences,
// which would make the API return an invalid unicode code point error if passed straight into JSON.
static string sanitizeUtf8(const string& s) {
  string o;
  o.reserve(s.size());
  const size_t n = s.size();
  size_t i = 0;
  while (i < n) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
      o.push_back(static_cast<char>(c));
      i++;
      continue;
    }
    int need = 0;
    if (c >= 0xC2 && c <= 0xDF) need = 1;
    else if (c >= 0xE0 && c <= 0xEF) need = 2;
    else if (c >= 0xF0 && c <= 0xF4) need = 3;
    else {
      o += "?";
      i++;
      continue;
    }
    if (i + static_cast<size_t>(need) >= n) {
      o += "?";
      break;
    }
    unsigned v = (need == 1) ? (c & 0x1Fu) : (need == 2) ? (c & 0x0Fu) : (c & 0x07u);
    bool ok = true;
    for (int k = 1; k <= need; k++) {
      const unsigned char cc = static_cast<unsigned char>(s[i + k]);
      if ((cc & 0xC0) != 0x80) {
        ok = false;
        break;
      }
      v = (v << 6) | (cc & 0x3Fu);
    }
    if (!ok || (need == 1 && v < 0x80) || (need == 2 && (v < 0x800 || (v >= 0xD800 && v <= 0xDFFF))) ||
        (need == 3 && (v < 0x10000 || v > 0x10FFFF))) {
      o += "?";
      i++;
      continue;
    }
    o.append(s, i, static_cast<size_t>(need) + 1);
    i += static_cast<size_t>(need) + 1;
  }
  return o;
}

static string jsonEscape(const string& s) {
  const string clean = sanitizeUtf8(s);
  string o;
  o.reserve(clean.size() + 16);
  for (unsigned char c : clean) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\b': o += "\\b"; break;
      case '\f': o += "\\f"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          wsprintfA(buf, "\\u%04x", c);
          o += buf;
        } else {
          o.push_back(static_cast<char>(c));
        }
    }
  }
  return o;
}

static bool envEqualsOne(const wchar_t* name) {
  wchar_t buf[16];
  DWORD n = GetEnvironmentVariableW(name, buf, 16);
  return n > 0 && buf[0] == L'1';
}

// ---------------------------------------------------------------- config

static void loadConfig() {
  string txt;
  if (!readFileUtf8(g_configPath, txt)) return;
  jx::Value v;
  if (!jx::parse(txt, v) || v.type != jx::Value::OBJ) return;
  wstring hk = utf8ToWide(v.strVal("hotkey", "Control+Shift+Space"));
  if (!trimW(hk).empty()) g_cfg.hotkey = trimW(hk);
  g_cfg.hideOnBlur = v.boolVal("hideOnBlur", false);
  g_cfg.autoCopy = v.boolVal("autoCopy", true);
  g_cfg.showOnStart = v.boolVal("showOnStart", false);
  g_cfg.contentProtection = v.boolVal("contentProtection", true);
  wstring model = trimW(utf8ToWide(v.strVal("model", "deepseek-flash")));
  if (!model.empty()) g_cfg.model = model;
  wstring thinking = lowerW(trimW(utf8ToWide(v.strVal("thinking", "high"))));
  if (thinking == L"off" || thinking == L"low" || thinking == L"high" || thinking == L"max") g_cfg.thinking = thinking;
  wstring baseUrl = trimW(utf8ToWide(v.strVal("baseUrl", "https://api.deepseek.com")));
  if (!baseUrl.empty()) g_cfg.baseUrl = baseUrl;
  const jx::Value* w = v.find("window");
  if (w && w->type == jx::Value::OBJ) {
    const jx::Value* x = w->find("x");
    const jx::Value* y = w->find("y");
    const jx::Value* wd = w->find("width");
    if (x && x->type == jx::Value::NUM && y && y->type == jx::Value::NUM) {
      g_cfg.hasWindow = true;
      g_cfg.winX = static_cast<int>(x->num);
      g_cfg.winY = static_cast<int>(y->num);
    }
    if (wd && wd->type == jx::Value::NUM) {
      int width = static_cast<int>(wd->num);
      if (width < 160) width = 160;
      if (width > 1200) width = 1200;
      g_cfg.winW = width;
    }
  }
}

static void saveConfig() {
  string out = "{\n";
  out += "  \"hotkey\": \"" + jsonEscape(wideToUtf8(g_cfg.hotkey)) + "\",\n";
  out += string("  \"hideOnBlur\": ") + (g_cfg.hideOnBlur ? "true" : "false") + ",\n";
  out += string("  \"autoCopy\": ") + (g_cfg.autoCopy ? "true" : "false") + ",\n";
  out += string("  \"showOnStart\": ") + (g_cfg.showOnStart ? "true" : "false") + ",\n";
  out += string("  \"contentProtection\": ") + (g_cfg.contentProtection ? "true" : "false") + ",\n";
  out += "  \"model\": \"" + jsonEscape(wideToUtf8(g_cfg.model)) + "\",\n";
  out += "  \"thinking\": \"" + jsonEscape(wideToUtf8(g_cfg.thinking)) + "\",\n";
  out += "  \"baseUrl\": \"" + jsonEscape(wideToUtf8(g_cfg.baseUrl)) + "\"";
  if (g_cfg.hasWindow) {
    out += ",\n  \"window\": { \"x\": " + std::to_string(g_cfg.winX) + ", \"y\": " + std::to_string(g_cfg.winY) +
           ", \"width\": " + std::to_string(g_cfg.winW) + " }";
  }
  out += "\n}\n";
  writeFileUtf8(g_configPath, out);
}

// ---------------------------------------------------------------- clipboard

static bool setClipboardText(const wstring& raw) {
  // The model (and the reply panel) use LF paragraph breaks; paste targets such
  // as Notepad/Word only honour Windows CRLF, so normalise before handing the
  // text to the clipboard.
  wstring text;
  text.reserve(raw.size() + 16);
  for (wchar_t c : raw) {
    if (c == L'\r') continue;
    if (c == L'\n') text += L"\r\n";
    else text += c;
  }
  if (!OpenClipboard(g_hwnd)) return false;
  bool wrote = false;
  if (EmptyClipboard()) {
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (h) {
      void* p = GlobalLock(h);
      if (p) {
        memcpy(p, text.c_str(), bytes);
        GlobalUnlock(h);
        if (SetClipboardData(CF_UNICODETEXT, h)) {
          wrote = true;
        } else {
          GlobalFree(h);
        }
      } else {
        GlobalFree(h);
      }
    }
  }
  CloseClipboard();
  Sleep(20);
  bool ok = wrote;
  if (ok) {
    if (OpenClipboard(g_hwnd)) {
      HANDLE d = GetClipboardData(CF_UNICODETEXT);
      ok = false;
      if (d) {
        const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(d));
        if (p) {
          ok = (text == p);
          GlobalUnlock(d);
        }
      }
      CloseClipboard();
    } else {
      ok = false;
    }
  }
  if (!ok) {
    // Retry once; some clipboard owners release slowly.
    for (int i = 0; i < 4 && !ok; i++) {
      Sleep(40);
      if (OpenClipboard(g_hwnd)) {
        HANDLE d = GetClipboardData(CF_UNICODETEXT);
        ok = false;
        if (d) {
          const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(d));
          if (p) {
            ok = (text == p);
            GlobalUnlock(d);
          }
        }
        CloseClipboard();
      }
    }
  }
  return ok;
}

// ---------------------------------------------------------------- image paste

static void showError(const wstring& text);
static void flashCue(const wstring& text, UINT ms);

static void imgDebug(const string& line) {
  if (!envEqualsOne(L"HIDESUWA_IMG_DEBUG") && !envEqualsOne(L"MEMO_IMG_DEBUG")) return;
  wstring path = g_dataRoot + L"\\img-debug.log";
  HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    DWORD w = 0;
    WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &w, nullptr);
    WriteFile(h, "\n", 1, &w, nullptr);
    CloseHandle(h);
  }
}

static bool ensureGdiplus() {
  static bool tried = false;
  static bool ok = false;
  if (!tried) {
    tried = true;
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    ok = Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok;
  }
  return ok;
}

static string base64Encode(const string& in) {
  static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  string out;
  out.reserve(((in.size() + 2) / 3) * 4);
  size_t i = 0;
  while (i + 2 < in.size()) {
    unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) |
                 static_cast<unsigned char>(in[i + 2]);
    out.push_back(tbl[(v >> 18) & 63]);
    out.push_back(tbl[(v >> 12) & 63]);
    out.push_back(tbl[(v >> 6) & 63]);
    out.push_back(tbl[v & 63]);
    i += 3;
  }
  if (i + 1 == in.size()) {
    unsigned v = static_cast<unsigned char>(in[i]) << 16;
    out.push_back(tbl[(v >> 18) & 63]);
    out.push_back(tbl[(v >> 12) & 63]);
    out.push_back('=');
    out.push_back('=');
  } else if (i + 2 == in.size()) {
    unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8);
    out.push_back(tbl[(v >> 18) & 63]);
    out.push_back(tbl[(v >> 12) & 63]);
    out.push_back(tbl[(v >> 6) & 63]);
    out.push_back('=');
  }
  return out;
}

static bool pngEncoderClsid(CLSID& clsid) {
  UINT num = 0, size = 0;
  Gdiplus::GetImageEncodersSize(&num, &size);
  if (!num || !size) return false;
  std::vector<BYTE> buf(size);
  Gdiplus::ImageCodecInfo* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
  if (Gdiplus::GetImageEncoders(num, size, info) != Gdiplus::Ok) return false;
  for (UINT i = 0; i < num; i++) {
    if (wcscmp(info[i].MimeType, L"image/png") == 0) {
      clsid = info[i].Clsid;
      return true;
    }
  }
  return false;
}

static Gdiplus::Bitmap* bitmapFromBytes(const string& bytes) {
  if (bytes.size() < 8) return nullptr;
  HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
  if (!h) return nullptr;
  void* p = GlobalLock(h);
  if (!p) {
    GlobalFree(h);
    return nullptr;
  }
  memcpy(p, bytes.data(), bytes.size());
  GlobalUnlock(h);
  IStream* st = nullptr;
  if (CreateStreamOnHGlobal(h, TRUE, &st) != S_OK) {
    GlobalFree(h);
    return nullptr;
  }
  Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromStream(st);
  st->Release();
  if (!bmp || bmp->GetLastStatus() != Gdiplus::Ok) {
    delete bmp;
    return nullptr;
  }
  return bmp;
}

static bool bitmapToPngData(Gdiplus::Bitmap* bmp, string& out) {
  if (!bmp) return false;
  int w = bmp->GetWidth(), h = bmp->GetHeight();
  if (w <= 0 || h <= 0) return false;
  Gdiplus::Bitmap* src = bmp;
  Gdiplus::Bitmap* scaled = nullptr;
  const int kMaxEdge = 2048;
  if (w > kMaxEdge || h > kMaxEdge) {
    double k = static_cast<double>(kMaxEdge) / static_cast<double>(w > h ? w : h);
    int nw = static_cast<int>(w * k + 0.5), nh = static_cast<int>(h * k + 0.5);
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;
    scaled = new Gdiplus::Bitmap(nw, nh, PixelFormat32bppARGB);
    if (scaled->GetLastStatus() == Gdiplus::Ok) {
      Gdiplus::Graphics g(scaled);
      g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
      g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
      g.Clear(Gdiplus::Color(0, 0, 0, 0));
      g.DrawImage(bmp, 0, 0, nw, nh);
      src = scaled;
    } else {
      delete scaled;
      scaled = nullptr;
    }
  }
  CLSID clsid;
  bool ok = pngEncoderClsid(clsid);
  if (ok) {
    IStream* st = nullptr;
    if (CreateStreamOnHGlobal(nullptr, TRUE, &st) == S_OK) {
      ok = src->Save(st, &clsid, nullptr) == Gdiplus::Ok;
      if (ok) {
        HGLOBAL hg = nullptr;
        if (SUCCEEDED(GetHGlobalFromStream(st, &hg)) && hg) {
          SIZE_T sz = GlobalSize(hg);
          void* p = GlobalLock(hg);
          if (p && sz) out.assign(static_cast<const char*>(p), sz);
          if (p) GlobalUnlock(hg);
        }
        ok = !out.empty();
      }
      st->Release();
    } else {
      ok = false;
    }
  }
  delete scaled;
  return ok;
}

static bool readFileBinary(const wstring& path, string& out) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                         nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz{};
  if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 128ll * 1024 * 1024) {
    CloseHandle(h);
    return false;
  }
  out.resize(static_cast<size_t>(sz.QuadPart));
  DWORD total = 0;
  bool ok = true;
  while (total < out.size()) {
    DWORD rd = 0;
    if (!ReadFile(h, &out[total], static_cast<DWORD>(out.size() - total), &rd, nullptr) || rd == 0) {
      ok = false;
      break;
    }
    total += rd;
  }
  CloseHandle(h);
  return ok;
}

// Returns true when the paste was consumed as an image (or an image error was shown).
static bool attachImageFromClipboard() {
  imgDebug("enter");
  if (!ensureGdiplus()) { imgDebug("gdiplus failed"); return false; }
  const UINT pngFmt = RegisterClipboardFormatW(L"PNG");
  const bool hasImage = IsClipboardFormatAvailable(CF_DIB) || IsClipboardFormatAvailable(CF_BITMAP) ||
                        IsClipboardFormatAvailable(CF_HDROP) ||
                        (pngFmt && IsClipboardFormatAvailable(pngFmt));
  imgDebug(string("hasImage=") + (hasImage ? "1" : "0") + " dib=" + (IsClipboardFormatAvailable(CF_DIB) ? "1" : "0") +
           " bmp=" + (IsClipboardFormatAvailable(CF_BITMAP) ? "1" : "0") +
           " drop=" + (IsClipboardFormatAvailable(CF_HDROP) ? "1" : "0"));
  if (!hasImage) return false;

  string payload;
  string firstErr;
  wstring filePath;
  bool ok = false;
  if (OpenClipboard(g_hwnd)) {
    // Mixed clipboards (Excel/Word cells) carry both text and an image: keep normal text paste.
    bool hasText = false;
    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
      HANDLE ht = GetClipboardData(CF_UNICODETEXT);
      if (ht) {
        const wchar_t* tp = static_cast<const wchar_t*>(GlobalLock(ht));
        if (tp) {
          hasText = tp[0] != L'\0';
          GlobalUnlock(ht);
        }
      }
    }
    imgDebug(string("clipboard opened, hasText=") + (hasText ? "1" : "0"));
    if (hasText) {
      CloseClipboard();
      return false;
    }

    // 1) PNG clipboard format (browsers / screenshot tools)
    if (pngFmt && IsClipboardFormatAvailable(pngFmt)) {
      HANDLE h = GetClipboardData(pngFmt);
      if (h) {
        SIZE_T n = GlobalSize(h);
        void* p = GlobalLock(h);
        if (p && n > 0 && n <= 64u * 1024u * 1024u) {
          string bytes(static_cast<const char*>(p), n);
          Gdiplus::Bitmap* bmp = bitmapFromBytes(bytes);
          if (bmp) {
            ok = bitmapToPngData(bmp, payload);
            delete bmp;
          }
        }
        if (p) GlobalUnlock(h);
      }
    }

    // 2) DIB -> in-memory BMP -> PNG (screenshots / PrintScreen)
    if (!ok && IsClipboardFormatAvailable(CF_DIB)) {
      HANDLE h = GetClipboardData(CF_DIB);
      if (h) {
        SIZE_T dibSize = GlobalSize(h);
        const BYTE* dib = static_cast<const BYTE*>(GlobalLock(h));
        if (dib && dibSize > sizeof(BITMAPINFOHEADER)) {
          DWORD hdr = *reinterpret_cast<const DWORD*>(dib);
          DWORD bc = 0, comp = 0, used = 0;
          DWORD colorBytes = 0;
          bool core = false;
          if (hdr == sizeof(BITMAPCOREHEADER)) {
            core = true;
            bc = reinterpret_cast<const BITMAPCOREHEADER*>(dib)->bcBitCount;
            colorBytes = bc <= 8 ? (1u << bc) * 3u : 0;
          } else if (hdr >= sizeof(BITMAPINFOHEADER)) {
            const BITMAPINFOHEADER* bi = reinterpret_cast<const BITMAPINFOHEADER*>(dib);
            bc = bi->biBitCount;
            comp = bi->biCompression;
            used = bi->biClrUsed;
            colorBytes = bc <= 8 ? (used ? used : (1u << bc)) * 4u : 0;
          }
          DWORD bitsOffInDib = hdr + colorBytes;
          DWORD offBits = sizeof(BITMAPFILEHEADER) + bitsOffInDib;
          if (hdr == sizeof(BITMAPCOREHEADER) || hdr >= sizeof(BITMAPINFOHEADER)) {
            if (bitsOffInDib < dibSize) {
              string bmpFile(sizeof(BITMAPFILEHEADER) + dibSize, '\0');
              BITMAPFILEHEADER* bf = reinterpret_cast<BITMAPFILEHEADER*>(&bmpFile[0]);
              ZeroMemory(bf, sizeof(*bf));
              bf->bfType = 0x4D42;
              bf->bfOffBits = offBits;
              bf->bfSize = static_cast<DWORD>(bmpFile.size());
              memcpy(&bmpFile[sizeof(BITMAPFILEHEADER)], dib, dibSize);
              // 32bpp BI_RGB screenshots usually carry all-zero alpha; make them opaque.
              if (!core && bc == 32 && comp == BI_RGB) {
                BYTE* px = reinterpret_cast<BYTE*>(&bmpFile[0]) + offBits;
                SIZE_T pxBytes = dibSize - bitsOffInDib;
                bool anyAlpha = false;
                for (SIZE_T i = 3; i < pxBytes; i += 4) {
                  if (px[i] != 0) {
                    anyAlpha = true;
                    break;
                  }
                }
                if (!anyAlpha) {
                  for (SIZE_T i = 3; i < pxBytes; i += 4) px[i] = 0xFF;
                }
              }
              Gdiplus::Bitmap* bmp = bitmapFromBytes(bmpFile);
              if (bmp) {
                ok = bitmapToPngData(bmp, payload);
                delete bmp;
              }
            }
          }
        }
        if (dib) GlobalUnlock(h);
      }
    }

    // 3) CF_BITMAP fallback
    if (!ok && IsClipboardFormatAvailable(CF_BITMAP)) {
      HBITMAP hbm = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
      if (hbm) {
        Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromHBITMAP(hbm, nullptr);
        if (bmp) {
          if (bmp->GetLastStatus() == Gdiplus::Ok) ok = bitmapToPngData(bmp, payload);
          delete bmp;
        }
      }
    }
    imgDebug(string("after image decode ok=") + (ok ? "1" : "0") + " payload=" + std::to_string(payload.size()));

    // 4) Copied image file(s) from Explorer
    if (!ok && IsClipboardFormatAvailable(CF_HDROP)) {
      HDROP drop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
      if (drop) {
        UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
        for (UINT i = 0; i < count && filePath.empty(); i++) {
          wchar_t buf[MAX_PATH * 4];
          if (DragQueryFileW(drop, i, buf, MAX_PATH * 4)) {
            wstring p = buf;
            wstring lp = lowerW(p);
            if (lp.size() > 4) {
              wstring ext = lp.substr(lp.size() - 4);
              if (lp.size() > 5) {
                wstring ext5 = lp.substr(lp.size() - 5);
                if (ext5 == L".jpeg") ext = ext5;
              }
              if (ext == L".png" || ext == L".jpg" || ext == L".bmp" || ext == L".gif") filePath = p;
            }
          }
        }
      }
    }
    CloseClipboard();
  } else {
    return false;
  }

  if (!ok && !filePath.empty()) {
    string bytes;
    if (readFileBinary(filePath, bytes)) {
      Gdiplus::Bitmap* bmp = bitmapFromBytes(bytes);
      if (bmp) {
        ok = bitmapToPngData(bmp, payload);
        delete bmp;
      }
    }
  }

  imgDebug(string("final ok=") + (ok ? "1" : "0") + " payload=" + std::to_string(payload.size()) +
           " file=" + wideToUtf8(filePath));
  if (!ok || payload.empty()) return false;
  if (payload.size() > 12u * 1024u * 1024u) {
    showError(L"图片太大（PNG 编码后超过 12 MB），请裁剪后重试");
    return true;
  }
  if (g_pendingImages.size() >= 4) {
    showError(L"最多只能添加 4 张图片");
    return true;
  }
  PendingImage img;
  img.mime = "image/png";
  img.b64 = base64Encode(payload);
  g_pendingImages.push_back(std::move(img));
  InvalidateRect(g_hwnd, nullptr, FALSE);
  flashCue(L"已添加图片 " + std::to_wstring(g_pendingImages.size()) + L" 张，回车发送", 2500);
  return true;
}

// ---------------------------------------------------------------- embedded API key
// The key is appended to the exe file itself (after the PE image) so that any
// copy method (Explorer, zip, upload/download) keeps it, and the exe stays the
// single file. Layout at EOF: [key bytes XOR 0x5A][uint32 len][8-byte magic].
static const char kKeyOverlayMagic[8] = {'M', 'E', 'M', 'O', 'K', 'E', 'Y', '1'};
static void quitApp();

static wstring selfExePathForOverlay() {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
  return n > 0 ? wstring(buf, n) : wstring();
}

// Reads the key overlay from the given exe. Returns true when a key is present;
// baseOut receives the size of the original PE image (overlay stripped).
static bool readKeyOverlay(const wstring& exePath, wstring* keyOut, unsigned long long* baseOut) {
  if (baseOut) *baseOut = 0;
  if (keyOut) keyOut->clear();
  HANDLE h = CreateFileW(exePath.c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz;
  unsigned long long fileSize = 0;
  bool readOk = GetFileSizeEx(h, &sz) != 0 && sz.QuadPart > 0;
  if (readOk) fileSize = static_cast<unsigned long long>(sz.QuadPart);
  unsigned long long base = fileSize;
  wstring key;
  if (readOk && fileSize > 12) {
    char tail[8] = {};
    uint32_t len = 0;
    DWORD rd = 0;
    LARGE_INTEGER pos;
    pos.QuadPart = static_cast<LONGLONG>(fileSize - 8);
    if (SetFilePointerEx(h, pos, nullptr, FILE_BEGIN) && ReadFile(h, tail, 8, &rd, nullptr) && rd == 8 &&
        memcmp(tail, kKeyOverlayMagic, 8) == 0) {
      pos.QuadPart = static_cast<LONGLONG>(fileSize - 12);
      if (SetFilePointerEx(h, pos, nullptr, FILE_BEGIN) && ReadFile(h, &len, 4, &rd, nullptr) && rd == 4 &&
          len > 0 && len <= 2048 && fileSize >= 12ULL + len) {
        string buf(len, '\0');
        pos.QuadPart = static_cast<LONGLONG>(fileSize - 12 - len);
        if (SetFilePointerEx(h, pos, nullptr, FILE_BEGIN) && ReadFile(h, &buf[0], len, &rd, nullptr) && rd == len) {
          for (auto& c : buf) c = static_cast<char>(c ^ 0x5A);
          wstring w = trimW(utf8ToWide(trimA(buf)));
          if (w.size() >= 8) {
            key = w;
            base = fileSize - 12 - len;
          }
        }
      }
    }
  }
  CloseHandle(h);
  if (baseOut) *baseOut = base;
  if (keyOut) *keyOut = key;
  return !key.empty();
}

static bool selfKeyOverlay(wstring& out) {
  wstring path = g_exePath.empty() ? selfExePathForOverlay() : g_exePath;
  return readKeyOverlay(path, &out, nullptr) && !out.empty();
}

// Copies self to a temp exe (keeps ADS streams), replaces/appends the key overlay,
// starts that temp exe as a takeover helper and quits this process so the helper
// can overwrite the locked original file.
static bool embedKeyAndRestart(const wstring& key) {
  if (g_exePath.empty() || key.empty()) return false;
  wstring k = trimW(key);
  if (k.size() < 8) return false;
  wstring selfPath = g_exePath;
  unsigned long long baseSize = 0;
  readKeyOverlay(selfPath, nullptr, &baseSize);
  if (baseSize == 0) return false;
  wchar_t tbuf[MAX_PATH * 2];
  DWORD tn = GetTempPathW(static_cast<DWORD>(sizeof(tbuf) / sizeof(tbuf[0])), tbuf);
  wstring tmpDir = tn > 0 ? wstring(tbuf, tn) : exeDir();
  wchar_t name[64];
  swprintf(name, 64, L"hidesuwa-embed-%lu.exe", static_cast<unsigned long>(GetCurrentProcessId()));
  wstring tempPath = joinPath(tmpDir, name);
  DeleteFileW(tempPath.c_str());
  if (!CopyFileW(selfPath.c_str(), tempPath.c_str(), FALSE)) return false;
  bool ok = false;
  HANDLE h = CreateFileW(tempPath.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    LARGE_INTEGER pos;
    pos.QuadPart = static_cast<LONGLONG>(baseSize);
    if (SetFilePointerEx(h, pos, nullptr, FILE_BEGIN) && SetEndOfFile(h) &&
        SetFilePointerEx(h, pos, nullptr, FILE_BEGIN)) {
      string payload = wideToUtf8(k);
      for (auto& c : payload) c = static_cast<char>(c ^ 0x5A);
      uint32_t len = static_cast<uint32_t>(payload.size());
      DWORD wr = 0;
      BOOL w1 = WriteFile(h, payload.data(), len, &wr, nullptr) && wr == len;
      BOOL w2 = WriteFile(h, &len, 4, &wr, nullptr) && wr == 4;
      BOOL w3 = WriteFile(h, kKeyOverlayMagic, 8, &wr, nullptr) && wr == 8;
      FlushFileBuffers(h);
      ok = (w1 && w2 && w3);
    }
    CloseHandle(h);
  }
  if (!ok) {
    DeleteFileW(tempPath.c_str());
    return false;
  }
  wstring cmd = L"\"" + tempPath + L"\" --takeover " + std::to_wstring(GetCurrentProcessId()) + L" \"" + selfPath +
                L"\" \"" + tempPath + L"\"";
  STARTUPINFOW si;
  ZeroMemory(&si, sizeof(si));
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi;
  ZeroMemory(&pi, sizeof(pi));
  BOOL spawned = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  if (!spawned) {
    DeleteFileW(tempPath.c_str());
    return false;
  }
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  quitApp(); // helper waits for our exit, replaces the exe and launches it again
  return true;
}

// ---------------------------------------------------------------- native agent

// Shared UI state referenced by the agent header (declared before the include).
static int g_viewIndex = -1;  // -1 = latest; 0..N-1 = browsing recent replies (0 = newest)
static wstring g_liveReply;   // streaming text shown in the panel while busy
static std::vector<wstring> g_recentReplies;
static bool g_replyIsRich = false;
static void addRecent(const wstring& text);

#include "agent.hpp"
#include "render.hpp"

// ---------------------------------------------------------------- UI

static wstring indicatorText() {
  switch (g_state) {
    case S_WORKING: return L"\u2026";  // ...
    case S_COPIED: return L".";        // success (written to clipboard)
    case S_UNCOPIED: return L";";      // failure (not written to clipboard)
    default: return g_pendingImages.empty() ? L"" : L"图";  // pending image(s)
  }
}

static void createFonts() {
  if (g_font) DeleteObject(g_font);
  if (g_fontInd) DeleteObject(g_fontInd);
  g_font = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
  g_fontInd = CreateFontW(-S(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
  if (g_edit) SendMessageW(g_edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
  if (g_reply) SendMessageW(g_reply, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
}

static void setState(UiState s) {
  g_state = s;
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void showError(const wstring& text) {
  if (text.empty()) return;
  g_error = text;
  g_lastReply.clear();
  g_liveReply.clear();
  g_viewIndex = -1;
  setState(S_UNCOPIED);
  if (g_expanded) setExpanded(true);
}

// ---------------------------------------------------------------- recent replies

static wstring recentPath() { return joinPath(g_sessionsDir, L"recent.json"); }

static void loadRecent() {
  g_recentReplies.clear();
  string txt;
  if (!readFileUtf8(recentPath(), txt)) return;
  jx::Value v;
  if (!jx::parse(txt, v) || v.type != jx::Value::ARR) return;
  for (const auto& e : v.arr) {
    if (e.type == jx::Value::STR && !e.str.empty()) g_recentReplies.push_back(utf8ToWide(e.str));
    if (g_recentReplies.size() >= 10) break;
  }
}

static void persistRecent() {
  string o = "[";
  for (size_t i = 0; i < g_recentReplies.size(); i++) {
    if (i) o += ",";
    o += "\"" + jsonEscape(wideToUtf8(g_recentReplies[i])) + "\"";
  }
  o += "]\n";
  writeFileUtf8(recentPath(), o);
}

static void addRecent(const wstring& text) {
  wstring t = trimW(text);
  if (t.empty()) return;
  if (!g_recentReplies.empty() && g_recentReplies[0] == t) return;
  g_recentReplies.insert(g_recentReplies.begin(), t);
  if (g_recentReplies.size() > 10) g_recentReplies.resize(10);
  persistRecent();
}

static wstring panelText() {
  if (g_viewIndex >= 0 && g_viewIndex < static_cast<int>(g_recentReplies.size())) return g_recentReplies[g_viewIndex];
  if (g_busy) return g_liveReply.empty() ? wstring(L"处理中...") : g_liveReply;
  if (!g_lastReply.empty()) return g_lastReply;
  return g_error;
}

static int measureRenderedHeight(const RenderedReply& rr, int width) {
  if (rr.text.empty()) return S(20);
  HDC dc = GetDC(g_hwnd);
  if (!dc) return S(20);
  std::vector<int> linePx;
  linePx.push_back(12);
  for (wchar_t c : rr.text) {
    if (c == L'\n') linePx.push_back(12);
  }
  // determine largest font size used on each line
  size_t line = 0;
  size_t pos = 0;
  std::vector<size_t> lineStart;
  lineStart.push_back(0);
  for (size_t i = 0; i < rr.text.size(); i++) {
    if (rr.text[i] == L'\n') lineStart.push_back(i + 1);
  }
  for (const auto& sp : rr.spans) {
    if (sp.len <= 0) continue;
    size_t s = static_cast<size_t>(sp.start);
    size_t e = s + static_cast<size_t>(sp.len);
    if (s > rr.text.size()) s = rr.text.size();
    if (e > rr.text.size()) e = rr.text.size();
    // find starting line by binary search
    size_t lo = 0, hi = lineStart.size();
    while (lo + 1 < hi) {
      size_t mid = (lo + hi) / 2;
      if (lineStart[mid] <= s) lo = mid;
      else hi = mid;
    }
    for (size_t c = s; c < e; c++) {
      while (lo + 1 < lineStart.size() && lineStart[lo + 1] <= c) lo++;
      if (sp.style.px > linePx[lo]) linePx[lo] = sp.style.px;
    }
  }
  (void)line;
  (void)pos;
  // cache fonts by pixel size
  std::vector<std::pair<int, HFONT>> fonts;
  auto fontFor = [&](int px) -> HFONT {
    for (const auto& p : fonts)
      if (p.first == px) return p.second;
    HFONT f = CreateFontW(-S(px), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    fonts.push_back(std::make_pair(px, f));
    return f;
  };
  int total = 0;
  for (size_t li = 0; li < lineStart.size(); li++) {
    size_t a = lineStart[li];
    size_t b = (li + 1 < lineStart.size()) ? lineStart[li + 1] - 1 : rr.text.size();
    if (b > a && rr.text[b - 1] == L'\r') b--;
    wstring ln = rr.text.substr(a, b > a ? b - a : 0);
    if (ln.empty()) ln = L" ";
    HFONT f = fontFor(linePx[li]);
    HGDIOBJ old = SelectObject(dc, f);
    RECT rc;
    rc.left = 0;
    rc.top = 0;
    rc.right = width > 0 ? width : 1;
    rc.bottom = 0;
    DrawTextW(dc, ln.c_str(), static_cast<int>(ln.size()), &rc,
              DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
    SelectObject(dc, old);
    total += rc.bottom + S(4);  // RichEdit line spacing runs slightly larger than the DrawText estimate; keep some slack
  }
  for (const auto& p : fonts) DeleteObject(p.second);
  ReleaseDC(g_hwnd, dc);
  if (total < S(20)) total = S(20);
  return total;
}

static int measureTextHeight(const wstring& text, int width) {
  HDC dc = GetDC(g_hwnd);
  if (!dc) return S(20);
  HGDIOBJ old = SelectObject(dc, g_font);
  RECT rc;
  rc.left = 0;
  rc.top = 0;
  rc.right = width > 0 ? width : 1;
  rc.bottom = 0;
  DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rc,
            DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
  SelectObject(dc, old);
  ReleaseDC(g_hwnd, dc);
  int h = rc.bottom;
  if (h < S(20)) h = S(20);
  return h;
}

static void adjustWorkTop(int h) {
  RECT r;
  GetWindowRect(g_hwnd, &r);
  int y = r.top;
  HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi;
  mi.cbSize = sizeof(mi);
  if (mon && GetMonitorInfoW(mon, &mi)) {
    const RECT& wa = mi.rcWork;
    if (y + h > wa.bottom - 4 * S(1)) {
      y = std::max<int>(wa.top + 4 * S(1), wa.bottom - h - 4 * S(1));
    }
  }
  SetWindowPos(g_hwnd, nullptr, r.left, y, g_winW, h, SWP_NOZORDER | SWP_NOACTIVATE);
  g_winH = h;
}

static void layoutWindow() {
  // Square opaque bar: the whole window is one crisp white rectangle (no keyed transparency).
  const int barH = g_barH;
  g_barR = {0, 0, g_winW, barH};
  g_indR = {g_winW - S(6) - S(18), 0, g_winW - S(6), barH};
  const int editX = S(16);
  const int editW = std::max(S(24), g_indR.l - S(4) - editX);
  const int editY = S(4);
  const int editH = barH - S(8);
  int winH = barH;
  if (g_expanded) {
    const int panelTop = barH + S(1);
    g_panelR = {0, panelTop, g_winW, panelTop + g_panelH};
    g_replyR = {S(10), panelTop + S(8), S(10) + g_replyW, panelTop + S(8) + g_replyH};
    winH = g_panelR.b;
  } else {
    g_panelR = {0, 0, 0, 0};
    g_replyR = {0, 0, 0, 0};
  }
  if (g_edit) MoveWindow(g_edit, editX, editY, editW, editH, TRUE);
  if (g_reply) {
    LONG_PTR st = GetWindowLongPtrW(g_reply, GWL_STYLE);
    if (g_expanded && g_replyScroll) st |= WS_VSCROLL;
    else st &= ~static_cast<LONG_PTR>(WS_VSCROLL);
    SetWindowLongPtrW(g_reply, GWL_STYLE, st);
    if (g_expanded) {
      MoveWindow(g_reply, g_replyR.l, g_replyR.t, g_replyR.r - g_replyR.l, g_replyR.b - g_replyR.t, TRUE);
      ShowScrollBar(g_reply, SB_VERT, g_replyScroll ? TRUE : FALSE);
      ShowWindow(g_reply, SW_SHOW);
    } else {
      ShowWindow(g_reply, SW_HIDE);
    }
  }
  adjustWorkTop(winH);
  InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void renderReplyControl(const RenderedReply& rr, bool toBottom, bool resetScroll) {
  if (!g_reply) return;
  SendMessageW(g_reply, WM_SETREDRAW, FALSE, 0);
  SetWindowTextW(g_reply, rr.text.c_str());
  if (g_replyIsRich && !rr.text.empty()) {
    CHARFORMAT2W cf;
    ZeroMemory(&cf, sizeof(cf));
    cf.cbSize = sizeof(cf);
    wcscpy(cf.szFaceName, L"Microsoft YaHei UI");
    cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT;
    cf.yHeight = 10 * 15;  // twips: 10 logical px (text size already scales with DPI; do not scale by S again)
    cf.crTextColor = RGB(22, 24, 29);
    cf.dwEffects = 0;
    SendMessageW(g_reply, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&cf));
    for (const auto& sp : rr.spans) {
      if (sp.len <= 0) continue;
      SendMessageW(g_reply, EM_SETSEL, static_cast<WPARAM>(sp.start), static_cast<LPARAM>(sp.start + sp.len));
      ZeroMemory(&cf, sizeof(cf));
      cf.cbSize = sizeof(cf);
      wcscpy(cf.szFaceName, sp.style.mono ? L"Consolas" : L"Microsoft YaHei UI");
      cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT;
      cf.yHeight = sp.style.px * 15;  // twips (same base convention, logical px)
      cf.crTextColor = sp.style.color ? static_cast<COLORREF>(sp.style.color) : RGB(22, 24, 29);
      cf.dwEffects = 0;
      if (sp.style.bold) cf.dwEffects |= CFE_BOLD;
      if (sp.style.italic) cf.dwEffects |= CFE_ITALIC;
      if (sp.style.link) cf.dwEffects |= CFE_UNDERLINE;
      SendMessageW(g_reply, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
    }
    // Reply text is one step smaller than the input box (10px), with line pitch scaled down to 14px
    PARAFORMAT2 pf;
    ZeroMemory(&pf, sizeof(pf));
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_LINESPACING | PFM_SPACEAFTER | PFM_SPACEBEFORE;
    pf.bLineSpacingRule = 4;  // exactly
    pf.dyLineSpacing = 14 * 15;  // twips: 14 logical px line height
    pf.dySpaceBefore = 0;
    pf.dySpaceAfter = 0;
    SendMessageW(g_reply, EM_SETSEL, 0, static_cast<LPARAM>(-1));
    SendMessageW(g_reply, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&pf));
  }
  if (toBottom) {
    SendMessageW(g_reply, EM_SETSEL, static_cast<WPARAM>(-1), static_cast<LPARAM>(-1));
    SendMessageW(g_reply, EM_SCROLLCARET, 0, 0);
  } else if (resetScroll) {
    SendMessageW(g_reply, EM_SETSEL, 0, 0);
    SendMessageW(g_reply, EM_SCROLLCARET, 0, 0);
  }
  SendMessageW(g_reply, WM_SETREDRAW, TRUE, 0);
  InvalidateRect(g_reply, nullptr, TRUE);
}

// Measure height from RichEdit's own layout: top y of the last line + line height + padding.
static int measureRichReplyHeight(const RenderedReply& rr, int width) {
  if (!g_reply || !g_replyIsRich || rr.text.empty()) return S(20);
  SetWindowPos(g_reply, nullptr, 0, 0, width, S(4000), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOREDRAW);
  renderReplyControl(rr, false, true);
  const int len = static_cast<int>(rr.text.size());
  LONG_PTR pos = SendMessageW(g_reply, EM_POSFROMCHAR, static_cast<WPARAM>(len - 1), 0);
  int y = static_cast<int>(static_cast<SHORT>(HIWORD(static_cast<DWORD_PTR>(pos))));
  if (y < 0) y = 0;
  const size_t ls = rr.text.rfind(L'\n');
  const size_t lineStart = (ls == wstring::npos) ? 0 : ls + 1;
  int maxPx = 10;
  for (const auto& sp : rr.spans) {
    if (sp.len <= 0) continue;
    const size_t s = static_cast<size_t>(sp.start);
    const size_t e = s + static_cast<size_t>(sp.len);
    if (e > lineStart && s <= static_cast<size_t>(len)) maxPx = (std::max)(maxPx, sp.style.px);
  }
  const int lineH = S((maxPx * 14 + 9) / 10) + S(2);
  return y + lineH + S(2);
}

static void refreshPanel(bool resetScroll) {
  if (!g_expanded) return;
  const RenderedReply rr = renderMarkdown(panelText());
  const int innerW = g_winW - 2 * S(10);
  const int padV = 2 * S(8);
  const int lineH = S(14);          // reply line height (matches the exact line spacing in renderReplyControl)
  const int visibleH = lineH * 3 / 2;  // always show one and a half lines; scroll the overflow
  const int scrollW = S(17);
  g_replyScroll = false;
  int textH = g_replyIsRich ? measureRichReplyHeight(rr, innerW) : measureRenderedHeight(rr, innerW);
  if (textH > visibleH) {
    g_replyScroll = true;
    textH = g_replyIsRich ? measureRichReplyHeight(rr, innerW - scrollW)
                          : measureRenderedHeight(rr, innerW - scrollW);
    if (textH > visibleH) textH = visibleH;
  }
  g_replyW = innerW;
  g_replyH = textH;
  g_panelH = textH + padV;
  layoutWindow();
  renderReplyControl(rr, g_busy && !resetScroll, resetScroll);
}

static void setExpanded(bool v) {
  bool next = v && (g_state == S_UNCOPIED || g_state == S_COPIED || g_busy);
  if (next == g_expanded) {
    if (next) refreshPanel(true);
    return;
  }
  g_expanded = next;
  if (g_expanded) {
    refreshPanel(true);
  } else {
    layoutWindow();
  }
}

static void persistBounds() {
  if (!g_hwnd || !IsWindow(g_hwnd)) return;
  RECT r;
  if (!GetWindowRect(g_hwnd, &r)) return;
  g_cfg.hasWindow = true;
  g_cfg.winX = r.left;
  g_cfg.winY = r.top;
  g_cfg.winW = MulDiv(r.right - r.left, 96, static_cast<int>(g_dpi));
  saveConfig();
}

static void placeWindow() {
  if (!g_hwnd) return;
  RECT r;
  GetWindowRect(g_hwnd, &r);
  const int W = r.right - r.left;
  const int H = r.bottom - r.top;
  if (g_cfg.hasWindow) {
    RECT test = {g_cfg.winX, g_cfg.winY, g_cfg.winX + W, g_cfg.winY + H};
    HMONITOR mon = MonitorFromRect(&test, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) {
      const RECT& a = mi.rcWork;
      if (g_cfg.winX + S(80) > a.left && g_cfg.winX + W - S(80) < a.right && g_cfg.winY + S(10) >= a.top &&
          g_cfg.winY + S(40) < a.bottom) {
        return;
      }
    }
  }
  POINT pt;
  GetCursorPos(&pt);
  HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi;
  mi.cbSize = sizeof(mi);
  RECT a;
  if (mon && GetMonitorInfoW(mon, &mi)) {
    a = mi.rcWork;
  } else {
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &a, 0);
  }
  const int x = a.left + (a.right - a.left) - W - S(28);
  const int y = a.top + std::max<int>(S(24), ((a.bottom - a.top) - H) / 2 - S(40));
  SetWindowPos(g_hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  g_cfg.hasWindow = true;
  g_cfg.winX = x;
  g_cfg.winY = y;
}

static void applyProtection() {
  if (g_cfg.contentProtection && !envEqualsOne(L"HIDESUWA_NO_PROTECT") && !envEqualsOne(L"MEMO_NO_PROTECT")) {
    if (!SetWindowDisplayAffinity(g_hwnd, 0x11)) SetWindowDisplayAffinity(g_hwnd, 1);
  }
}

static void forceForeground() {
  HWND fg = GetForegroundWindow();
  DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
  DWORD myThread = GetCurrentThreadId();
  bool attached = false;
  if (fgThread && fgThread != myThread) attached = AttachThreadInput(myThread, fgThread, TRUE) != 0;
  SetForegroundWindow(g_hwnd);
  BringWindowToTop(g_hwnd);
  SetFocus(g_edit);
  if (attached) AttachThreadInput(myThread, fgThread, FALSE);
}

static void showWindowMemo() {
  if (!g_hwnd) return;
  placeWindow();
  applyProtection();
  ShowWindow(g_hwnd, SW_SHOW);
  SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  g_ignoreBlurUntil = GetTickCount64() + 450;
  forceForeground();
  InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void hideWindow() {
  if (!g_hwnd) return;
  persistBounds();
  ShowWindow(g_hwnd, SW_HIDE);
}

static void toggleWindow() {
  if (!g_hwnd) return;
  if (IsWindowVisible(g_hwnd) && GetForegroundWindow() == g_hwnd) hideWindow();
  else showWindowMemo();
}

static wstring defaultCue() {
  return g_apiKey.empty() ? wstring(kCueKey) : wstring(kPlaceholder);
}

static void flashCue(const wstring& text, UINT ms) {
  if (!g_edit) return;
  g_cueOverride = text;
  g_cueUntil = GetTickCount64() + ms;
  InvalidateRect(g_edit, nullptr, TRUE);
  SetTimer(g_hwnd, IDT_CUE, ms, nullptr);
}

static void newSession() {
  resetAgentSession();
  g_pendingImages.clear();
  g_lastReply.clear();
  g_error.clear();
  g_liveReply.clear();
  g_viewIndex = -1;
  g_lastOk = false;
  g_busy = false;
  g_expanded = false;
  setState(S_IDLE);
  layoutWindow();
  flashCue(kCueNew, 1200);
  if (g_edit) SetFocus(g_edit);
}

static void cancelTurn() {
  if (!g_busy) return;
  g_turnCancelled.store(true);
  abortChatRequest();
  g_queue.clear();
  flashCue(L"已停止", 1200);
}

static void showLocalAnswer(const wstring& text) {
  g_lastReply = text;
  g_lastOk = true;
  g_error.clear();
  g_liveReply.clear();
  g_viewIndex = -1;
  setState(S_UNCOPIED);
  setExpanded(true);
}

static wstring formatUsage() {
  wchar_t buf[600];
  const double pct = g_stats.prompt > 0
                         ? (100.0 * static_cast<double>(g_stats.cacheHit) / static_cast<double>(g_stats.prompt))
                         : 0.0;
  _snwprintf(buf, 600,
             L"## 用量统计\n\n- API 请求：%lld 次\n- 输入 tokens：%lld\n- 缓存命中：%lld（%.1f%%）\n"
             L"- 缓存未命中：%lld\n- 输出 tokens：%lld\n- 合计 tokens：%lld\n\n发送 `/usage reset` 可清零。",
             g_stats.calls, g_stats.prompt, g_stats.cacheHit, pct, g_stats.cacheMiss, g_stats.completion,
             g_stats.total);
  return wstring(buf);
}

static void browseRecent(int dir) {
  if (g_busy) return;
  if (g_recentReplies.empty()) {
    flashCue(L"暂无最近回答", 1200);
    return;
  }
  const int n = static_cast<int>(g_recentReplies.size());
  if (g_viewIndex == -1) {
    if (dir > 0) return;
    g_viewIndex = (g_recentReplies[0] == g_lastReply) ? 1 : 0;
    if (g_viewIndex >= n) g_viewIndex = 0;
  } else {
    g_viewIndex += dir;
    if (g_viewIndex < 0) g_viewIndex = -1;
    if (g_viewIndex >= n) g_viewIndex = n - 1;
  }
  if (g_expanded) refreshPanel(true);
  if (g_viewIndex >= 0) {
    flashCue(L"最近回答 " + std::to_wstring(g_viewIndex + 1) + L"/" + std::to_wstring(n) + L"（上下键翻看）", 1500);
  } else {
    flashCue(L"回到最新", 900);
  }
}

static wstring getEditText(HWND h) {
  int n = GetWindowTextLengthW(h);
  if (n <= 0) return wstring();
  wstring w(static_cast<size_t>(n) + 1, L'\0');
  GetWindowTextW(h, &w[0], n + 1);
  w.resize(static_cast<size_t>(n));
  return w;
}

// Multi-line input: grow the bar with the text (capped), then scroll inside the edit.
static void updateBarHeight() {
  if (!g_edit) return;
  const int editW = std::max(S(24), g_winW - S(44));
  wstring text = getEditText(g_edit);
  bool truncated = false;
  if (!text.empty() && (text.back() == L'\n' || text.back() == L'\r')) text += L" ";
  int textH = text.empty() ? S(20) : measureTextHeight(text, std::max(S(24), editW - S(4)));
  const int maxTextH = S(88);
  if (textH > maxTextH) {
    textH = maxTextH;
    truncated = true;
  }
  int want = textH + S(8);
  if (want < S(30)) want = S(30);
  if (want > S(96)) want = S(96);
  ShowScrollBar(g_edit, SB_VERT, truncated ? TRUE : FALSE);
  if (want == g_barH) return;
  g_barH = want;
  layoutWindow();
}

static void doSend() {
  if (!g_edit) return;
  wstring text = trimW(getEditText(g_edit));
  if (text.empty() && g_pendingImages.empty()) return;
  SetWindowTextW(g_edit, L"");
  updateBarHeight();
  wstring lower = lowerW(text);
  if (lower == L"/stop") {
    if (g_busy) cancelTurn();
    else flashCue(L"当前没有正在进行的回复", 1200);
    return;
  }
  if (lower.size() >= 4 && lower.compare(0, 4, L"/new") == 0 &&
      (lower.size() == 4 || lower[4] == L' ' || lower[4] == L'\t' || lower[4] == L'\r' || lower[4] == L'\n')) {
    newSession();
    return;
  }
  if (lower.size() >= 5 && lower.compare(0, 5, L"/key ") == 0) {
    wstring key = trimW(text.substr(5));
    if (key.size() >= 8) {
      saveKey(key);
      if (!embedKeyAndRestart(key)) flashCue(L"API Key 已保存", 1500);
    } else {
      showError(L"Key 太短，用法：/key sk-...");
    }
    return;
  }
  if (lower.size() >= 6 && lower.compare(0, 6, L"/model") == 0 &&
      (lower.size() == 6 || lower[6] == L' ' || lower[6] == L'\t')) {
    wstring m = trimW(text.substr(6));
    if (m.empty()) {
      flashCue(L"当前模型：" + g_cfg.model, 1800);
    } else {
      g_cfg.model = m;
      saveConfig();
      flashCue(L"已切换模型：" + g_cfg.model, 1800);
    }
    return;
  }
  if (lower.size() >= 9 && lower.compare(0, 9, L"/thinking") == 0 &&
      (lower.size() == 9 || lower[9] == L' ' || lower[9] == L'\t')) {
    wstring v = lowerW(trimW(text.substr(9)));
    if (v.empty()) {
      flashCue(L"思考等级：" + g_cfg.thinking + L"（模型 " + g_cfg.model + L"）", 1800);
    } else if (v == L"off" || v == L"low" || v == L"high" || v == L"max") {
      g_cfg.thinking = v;
      saveConfig();
      flashCue(L"思考等级已设为：" + v, 1800);
    } else {
      showError(L"用法：/thinking off|low|high|max");
    }
    return;
  }
  if (lower.size() >= 6 && lower.compare(0, 6, L"/usage") == 0 &&
      (lower.size() == 6 || lower[6] == L' ' || lower[6] == L'\t')) {
    const wstring arg = lowerW(trimW(text.substr(6)));
    if (arg == L"reset") {
      g_stats = UsageStats();
      saveStats();
      flashCue(L"用量统计已清零", 1500);
    } else if (arg.empty()) {
      showLocalAnswer(formatUsage());
    } else {
      showError(L"用法：/usage 或 /usage reset");
    }
    return;
  }
  if (g_apiKey.empty()) {
    // First run: the input is the API key (no whitespace, looks like a key).
    if (text.size() >= 16 && text.find_first_of(L" \t\r\n") == wstring::npos) {
      saveKey(text);
      if (!embedKeyAndRestart(text)) {
        flashCue(L"API Key 已保存", 1500);
        setState(S_IDLE);
      }
    } else {
      showError(L"还没有 API Key：请粘贴 DeepSeek API Key（sk-...）后按回车");
    }
    return;
  }
  std::vector<PendingImage> images;
  images.swap(g_pendingImages);
  const bool queued = g_busy;
  if (!queued) g_busy = true;
  g_lastReply.clear();
  g_error.clear();
  g_liveReply.clear();
  g_viewIndex = -1;
  g_expanded = false;
  setState(S_WORKING);
  layoutWindow();
  if (queued) {
    QueuedTask task;
    task.text = text;
    task.images = std::move(images);
    g_queue.push_back(std::move(task));
  } else {
    startAgentTurn(text, images);
  }
  SetFocus(g_edit);
}

// ---------------------------------------------------------------- subclasses

static bool imeComposing(HWND hwnd) {
  if (GetFocus() != hwnd) return false;
  HIMC himc = ImmGetContext(hwnd);
  if (!himc) return false;
  LONG n = ImmGetCompositionStringW(himc, GCS_COMPSTR, nullptr, 0);
  ImmReleaseContext(hwnd, himc);
  return n > 0;
}

// The reply panel is always one and a half lines high; wheel over the input or reply area scrolls the reply
static bool replyWheelScroll(WPARAM wp) {
  if (!g_expanded || !g_reply) return false;
  int delta = static_cast<int>(static_cast<short>(HIWORD(wp)));
  if (delta == 0) return true;
  int lines = -delta / WHEEL_DELTA;
  if (lines == 0) lines = (delta > 0) ? -1 : 1;
  SendMessageW(g_reply, EM_LINESCROLL, 0, lines);
  return true;
}

static LRESULT CALLBACK InputSubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
  if (msg == WM_MOUSEWHEEL && replyWheelScroll(wp)) return 0;
  if (msg == WM_PAINT) {
    LRESULT r = DefSubclassProc(hwnd, msg, wp, lp);
    if (GetWindowTextLengthW(hwnd) == 0 && !imeComposing(hwnd)) {
      wstring cue = (GetTickCount64() < g_cueUntil && !g_cueOverride.empty()) ? g_cueOverride : defaultCue();
      if (!cue.empty()) {
        HDC dc = GetDC(hwnd);
        if (dc) {
          HGDIOBJ oldFont = SelectObject(dc, g_font);
          SetBkMode(dc, TRANSPARENT);
          SetTextColor(dc, RGB(150, 154, 162));
          RECT rc;
          GetClientRect(hwnd, &rc);
          RECT tr = {rc.left + S(2), rc.top, rc.right - S(2), rc.bottom};
          DrawTextW(dc, cue.c_str(), static_cast<int>(cue.size()), &tr,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
          SelectObject(dc, oldFont);
          ReleaseDC(hwnd, dc);
        }
      }
    }
    return r;
  }
  if (msg == WM_PASTE) {
    if (attachImageFromClipboard()) return 0;
    return DefSubclassProc(hwnd, msg, wp, lp);
  }
  if (msg == WM_KEYDOWN) {
    if (wp == VK_RETURN) {
      if (!imeComposing(hwnd)) {
        if (GetKeyState(VK_SHIFT) & 0x8000) {
          SendMessageW(hwnd, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"\r\n"));
        } else {
          doSend();
        }
        return 0;
      }
    } else if (wp == VK_ESCAPE) {
      if (g_busy) cancelTurn();
      else hideWindow();
      return 0;
    } else if (wp == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) {
      // Let the edit control handle Ctrl+V through its normal paste path (WM_PASTE),
      // where image data is intercepted; handling it here too would paste twice.
    } else if (wp == 'N' && (GetKeyState(VK_CONTROL) & 0x8000)) {
      newSession();
      return 0;
    }
  } else if (msg == WM_CHAR) {
    if (wp == L'\r' || wp == L'\n' || wp == 27) return 0;
  }
  return DefSubclassProc(hwnd, msg, wp, lp);
}

static bool g_selDragging = false;

static LRESULT CALLBACK ReplySubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
  if (msg == WM_MOUSEWHEEL && replyWheelScroll(wp)) return 0;
  if (msg == WM_LBUTTONDOWN) {
    g_selDragging = true;
    SetTimer(hwnd, IDT_SELSCROLL, 60, nullptr);
    LRESULT r = DefSubclassProc(hwnd, msg, wp, lp);
    if (GetCapture() != hwnd) SetCapture(hwnd);
    return r;
  }
  if (msg == WM_MOUSEMOVE && g_selDragging) return DefSubclassProc(hwnd, msg, wp, lp);
  if (msg == WM_LBUTTONUP || msg == WM_CAPTURECHANGED) {
    if (g_selDragging) {
      g_selDragging = false;
      KillTimer(hwnd, IDT_SELSCROLL);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
  }
  if (msg == WM_TIMER && wp == IDT_SELSCROLL) {
    if (!g_selDragging) {
      KillTimer(hwnd, IDT_SELSCROLL);
      return 0;
    }
    // While drag-selecting, scroll automatically when the pointer crosses the reply area's top/bottom edge and extend the selection
    if (GetKeyState(VK_LBUTTON) & 0x8000) {
      POINT cp;
      RECT rc;
      if (GetCursorPos(&cp) && ScreenToClient(hwnd, &cp) && GetClientRect(hwnd, &rc)) {
        int zone = 0;
        if (cp.y >= rc.bottom - S(2)) zone = 1;
        else if (cp.y <= rc.top + S(2)) zone = -1;
        if (zone != 0) {
          SendMessageW(hwnd, EM_LINESCROLL, 0, zone);
          SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(cp.x, cp.y));
        }
      }
    }
    return 0;
  }
  if (msg == WM_KEYDOWN) {
    if (wp == VK_ESCAPE) {
      if (g_busy) cancelTurn();
      else hideWindow();
      return 0;
    }
    if (!g_busy && wp == VK_UP && !(GetKeyState(VK_SHIFT) & 0x8000) && !(GetKeyState(VK_CONTROL) & 0x8000)) {
      browseRecent(-1);
      return 0;
    }
    if (!g_busy && wp == VK_DOWN && !(GetKeyState(VK_SHIFT) & 0x8000) && !(GetKeyState(VK_CONTROL) & 0x8000)) {
      browseRecent(1);
      return 0;
    }
  }
  return DefSubclassProc(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- tray / hotkey

static void showTrayMenu() {
  POINT pt;
  GetCursorPos(&pt);
  HMENU m = CreatePopupMenu();
  if (!m) return;
  AppendMenuW(m, MF_STRING, IDM_TOGGLE, TXT_M_TOGGLE);
  AppendMenuW(m, MF_STRING, IDM_NEW, TXT_M_NEW);
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, IDM_EXIT, TXT_M_EXIT);
  SetForegroundWindow(g_hwnd);
  int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
  PostMessageW(g_hwnd, WM_NULL, 0, 0);
  DestroyMenu(m);
  if (cmd == IDM_TOGGLE) {
    toggleWindow();
  } else if (cmd == IDM_NEW) {
    newSession();
  } else if (cmd == IDM_EXIT) {
    PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
  }
}

static void addTray() {
  if (g_trayAdded) return;
  NOTIFYICONDATAW nid;
  ZeroMemory(&nid, sizeof(nid));
  nid.cbSize = sizeof(nid);
  nid.hWnd = g_hwnd;
  nid.uID = 1;
  nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  nid.uCallbackMessage = WM_APP_TRAY;
  if (!g_trayIcon) {
    g_trayIcon = static_cast<HICON>(
        LoadImageW(g_inst, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                   GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
  }
  nid.hIcon = g_trayIcon ? g_trayIcon : LoadIconW(g_inst, MAKEINTRESOURCEW(101));
  wcscpy_s(nid.szTip, L"hidesuwa-chat");
  if (Shell_NotifyIconW(NIM_ADD, &nid)) g_trayAdded = true;
}

static void removeTray() {
  if (!g_trayAdded) return;
  NOTIFYICONDATAW nid;
  ZeroMemory(&nid, sizeof(nid));
  nid.cbSize = sizeof(nid);
  nid.hWnd = g_hwnd;
  nid.uID = 1;
  Shell_NotifyIconW(NIM_DELETE, &nid);
  g_trayAdded = false;
}

static bool parseHotkey(const wstring& text, UINT& mods, UINT& vk) {
  mods = 0;
  vk = 0;
  std::vector<wstring> parts;
  size_t start = 0;
  while (start <= text.size()) {
    size_t pos = text.find(L'+', start);
    if (pos == wstring::npos) pos = text.size();
    parts.push_back(trimW(text.substr(start, pos - start)));
    if (pos == text.size()) break;
    start = pos + 1;
  }
  if (parts.empty()) return false;
  for (size_t i = 0; i + 1 < parts.size(); i++) {
    wstring t = lowerW(parts[i]);
    if (t == L"control" || t == L"ctrl") mods |= MOD_CONTROL;
    else if (t == L"shift") mods |= MOD_SHIFT;
    else if (t == L"alt") mods |= MOD_ALT;
    else if (t == L"win" || t == L"super" || t == L"meta") mods |= MOD_WIN;
    else return false;
  }
  wstring key = lowerW(parts.back());
  if (key == L"space") vk = VK_SPACE;
  else if (key == L"enter" || key == L"return") vk = VK_RETURN;
  else if (key == L"tab") vk = VK_TAB;
  else if (key == L"esc" || key == L"escape") vk = VK_ESCAPE;
  else if (key.size() >= 2 && key[0] == L'f') {
    int n = 0;
    try {
      n = std::stoi(key.substr(1));
    } catch (...) {
      return false;
    }
    if (n < 1 || n > 24) return false;
    vk = VK_F1 + (n - 1);
  } else if (key.size() == 1) {
    SHORT r = VkKeyScanW(key[0]);
    if (r == -1) return false;
    vk = static_cast<UINT>(r & 0xFF);
  } else {
    return false;
  }
  return vk != 0;
}

static void registerHotkey() {
  UINT mods = 0, vk = 0;
  bool ok = false;
  if (parseHotkey(g_cfg.hotkey, mods, vk)) {
    ok = RegisterHotKey(g_hwnd, ID_HOTKEY, mods, vk) != FALSE;
  }
  if (!ok) {
    const wstring fallback = L"Control+Shift+Space";
    if (lowerW(g_cfg.hotkey) != lowerW(fallback)) {
      UINT m2 = 0, v2 = 0;
      if (parseHotkey(fallback, m2, v2)) ok = RegisterHotKey(g_hwnd, ID_HOTKEY, m2, v2) != FALSE;
      if (ok) {
        showError(L"热键 " + g_cfg.hotkey + L" 不可用，已改用 Control+Shift+Space");
      }
    }
    if (!ok) showError(L"热键注册失败：" + g_cfg.hotkey);
  }
}

// ---------------------------------------------------------------- window proc

static void quitApp() {
  if (g_quitting) return;
  g_quitting = true;
  persistBounds();
  removeTray();
  if (g_hwnd) DestroyWindow(g_hwnd);
  PostQuitMessage(0);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ERASEBKGND: {
      HDC dc = reinterpret_cast<HDC>(wp);
      RECT rc;
      GetClientRect(hwnd, &rc);
      FillRect(dc, &rc, g_whiteBrush);
      return 1;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      if (dc) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(dc, &rc, g_whiteBrush);
        HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(196, 200, 206));
        HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        HGDIOBJ oldPen = SelectObject(dc, borderPen);
        Rectangle(dc, 0, 0, rc.right, rc.bottom);
        if (g_expanded) {
          MoveToEx(dc, 0, g_barR.b, nullptr);
          LineTo(dc, rc.right, g_barR.b);
        }
        SelectObject(dc, oldPen);
        DeleteObject(borderPen);
        wstring ind = indicatorText();
        if (!ind.empty()) {
          SelectObject(dc, g_fontInd);
          SetBkMode(dc, TRANSPARENT);
          SetTextColor(dc, RGB(22, 24, 29));
          RECT ir = {g_indR.l, g_indR.t, g_indR.r, g_indR.b};
          DrawTextW(dc, ind.c_str(), static_cast<int>(ind.size()), &ir,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(dc, oldBrush);
      }
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      SetTextColor(hdc, RGB(22, 24, 29));
      SetBkColor(hdc, RGB(255, 255, 255));
      return reinterpret_cast<LRESULT>(g_whiteBrush);
    }
    case WM_MOUSEWHEEL:
      if (replyWheelScroll(wp)) return 0;
      break;
    case WM_LBUTTONDOWN: {
      POINT pt = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
      if ((g_busy || g_state == S_UNCOPIED || g_state == S_COPIED) && pt.x >= g_indR.l && pt.x < g_indR.r &&
          pt.y >= g_indR.t && pt.y < g_indR.b) {
        setExpanded(!g_expanded);
        return 0;
      }
      if (pt.x >= g_barR.l && pt.x < g_barR.r && pt.y >= g_barR.t && pt.y < g_barR.b) {
        ReleaseCapture();
        SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        persistBounds();
        return 0;
      }
      return 0;
    }
    case WM_SETCURSOR: {
      if (LOWORD(lp) == HTCLIENT) {
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        if ((g_busy || g_state == S_UNCOPIED || g_state == S_COPIED) && pt.x >= g_indR.l && pt.x < g_indR.r &&
            pt.y >= g_indR.t && pt.y < g_indR.b) {
          SetCursor(LoadCursorW(nullptr, IDC_HAND));
          return TRUE;
        }
      }
      break;
    }
    case WM_ACTIVATE: {
      if (LOWORD(wp) == WA_INACTIVE) {
        if (g_cfg.hideOnBlur) SetTimer(hwnd, IDT_HIDE, 80, nullptr);
      } else {
        KillTimer(hwnd, IDT_HIDE);
      }
      return 0;
    }
    case WM_TIMER: {
      if (wp == IDT_HIDE) {
        KillTimer(hwnd, IDT_HIDE);
        if (GetTickCount64() < g_ignoreBlurUntil) return 0;
        HWND fg = GetForegroundWindow();
        if (fg != hwnd && !(fg && IsChild(hwnd, fg))) hideWindow();
      } else if (wp == IDT_CUE) {
        KillTimer(hwnd, IDT_CUE);
        g_cueOverride.clear();
        g_cueUntil = 0;
        if (g_edit) InvalidateRect(g_edit, nullptr, TRUE);
      }
      return 0;
    }
    case WM_HOTKEY: {
      if (wp == ID_HOTKEY) toggleWindow();
      return 0;
    }
    case WM_APP_SHOW: {
      showWindowMemo();
      return 0;
    }
    case WM_APP_TRAY: {
      if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
        if (IsWindowVisible(hwnd)) hideWindow();
        else showWindowMemo();
      } else if (lp == WM_RBUTTONUP) {
        showTrayMenu();
      }
      return 0;
    }
    case WM_APP_AGENT_DONE: {
      handleAgentDone(reinterpret_cast<AgentResult*>(lp));
      return 0;
    }
    case WM_APP_AGENT_STREAM: {
      if (static_cast<int>(wp) != g_gen || !g_busy) return 0;
      string raw;
      {
        std::lock_guard<std::mutex> lk(g_liveMutex);
        raw = g_liveText;
      }
      wstring live = utf8ToWide(raw);
      if (live != g_liveReply) {
        g_liveReply = live;
        g_viewIndex = -1;
        if (g_expanded) refreshPanel(false);
      }
      return 0;
    }
    case WM_APP_SUMMARY_DONE: {
      handleSummaryDone(reinterpret_cast<SummaryResult*>(lp));
      return 0;
    }
    case WM_SIZE: {
      if (wp == SIZE_MINIMIZED) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
      }
      break;
    }
    case WM_COMMAND: {
      if (LOWORD(wp) == IDC_INPUT && HIWORD(wp) == EN_CHANGE) {
        updateBarHeight();
        return 0;
      }
      break;
    }
    case WM_DPICHANGED: {
      g_dpi = HIWORD(wp) ? HIWORD(wp) : 96;
      createFonts();
      g_winW = S(g_cfg.winW);
      g_barH = S(30);
      updateBarHeight();
      layoutWindow();
      if (g_expanded) refreshPanel(true);
      return 0;
    }
    case WM_EXITSIZEMOVE: {
      persistBounds();
      return 0;
    }
    case WM_CLOSE: {
      quitApp();
      return 0;
    }
    case WM_ENDSESSION: {
      if (wp) quitApp();
      return 0;
    }
    case WM_DESTROY: {
      removeTray();
      PostQuitMessage(0);
      return 0;
    }
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- entry

static void removeDirTree(const wstring& dir) {
  if (dir.empty()) return;
  wstring pattern = joinPath(dir, L"*");
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      wstring name = fd.cFileName;
      if (name == L"." || name == L"..") continue;
      wstring p = joinPath(dir, name);
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        removeDirTree(p);
      } else {
        SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(p.c_str());
      }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
  }
  SetFileAttributesW(dir.c_str(), FILE_ATTRIBUTE_NORMAL);
  RemoveDirectoryW(dir.c_str());
}

static void cleanupRuntime() {
  if (g_adsMode && !g_dataRoot.empty()) removeDirTree(g_dataRoot);
  g_adsMode = false;
  g_dataRoot.clear();
}

static void useFolderMode(const wstring& root) {
  g_useAds = false;
  g_adsMode = false;
  g_dataRoot = root;
  g_stateRoot = root;
  g_sessionsDir = joinPath(root, L"sessions");
  g_workspaceDir = joinPath(root, L"workspace");
  g_configPath = joinPath(root, L"config.json");
  ensureDir(root);
  ensureDir(g_sessionsDir);
  ensureDir(g_workspaceDir);
}

static void initDirs() {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetEnvironmentVariableW(L"HIDESUWA_DATA_DIR", buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
  if (n == 0) n = GetEnvironmentVariableW(L"MEMO_DATA_DIR", buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
  wchar_t ebuf[MAX_PATH * 2];
  DWORD en = GetModuleFileNameW(nullptr, ebuf, static_cast<DWORD>(sizeof(ebuf) / sizeof(ebuf[0])));
  if (en > 0) g_exePath.assign(ebuf, en);

  wstring envRoot = n > 0 ? trimW(wstring(buf, n)) : wstring();
  if (!envRoot.empty()) {
    useFolderMode(envRoot); // explicit override, kept for debugging
    return;
  }

  // Default: single-exe mode. Persistent state (config, key, sessions, stats,
  // recent answers) lives in NTFS alternate data streams on the exe itself, so
  // the exe is the only file. Runtime files (tool workspace/scripts) go to a
  // per-exe temp folder that is wiped on exit and again on the next start.
  g_useAds = true;
  g_stateRoot = kAdsPrefix;
  wstring probe = joinPath(g_stateRoot, L"probe");
  if (!writeFileUtf8(probe, string("1"))) {
    // Filesystem without ADS support (e.g. FAT/exFAT): fall back to a data folder.
    useFolderMode(joinPath(exeDir(), L"data"));
    return;
  }
  deleteFileAny(probe);
  g_adsMode = true;

  wchar_t tbuf[MAX_PATH * 2];
  DWORD tn = GetTempPathW(static_cast<DWORD>(sizeof(tbuf) / sizeof(tbuf[0])), tbuf);
  wstring tmp = tn > 0 ? wstring(tbuf, tn) : wstring(L".");
  unsigned long long hsh = 1469598103934665603ULL;
  for (wchar_t c : lowerW(g_exePath)) {
    hsh ^= static_cast<unsigned long long>(static_cast<unsigned short>(c));
    hsh *= 1099511628211ULL;
  }
  wchar_t suffix[40];
  swprintf(suffix, 40, L"hidesuwa-chat-rt-%08llx", hsh & 0xffffffffULL);
  g_dataRoot = joinPath(tmp, suffix);
  removeDirTree(g_dataRoot); // clean leftovers from a previous crash
  g_sessionsDir = joinPath(g_stateRoot, L"sessions");
  g_workspaceDir = joinPath(g_dataRoot, L"workspace");
  g_configPath = joinPath(g_stateRoot, L"config.json");
  ensureDir(g_dataRoot);
  ensureDir(g_workspaceDir);

  // One-time, copy-only import of a legacy data\ folder sitting next to the exe.
  // The original folder is never modified or deleted.
  string ignored;
  if (!readFileUtf8(g_configPath, ignored)) {
    wstring legacy = joinPath(exeDir(), L"data");
    if (isDir(legacy)) {
      struct LegacyMap {
        const wchar_t* rel;
        const wchar_t* target;
      };
      const LegacyMap maps[] = {
          {L"config.json", L"config.json"},
          {L"api_key.txt", L"api_key.txt"},
          {L"sessions\\latest.json", L"sessions\\latest.json"},
          {L"sessions\\summary.txt", L"sessions\\summary.txt"},
          {L"sessions\\recent.json", L"sessions\\recent.json"},
          {L"sessions\\stats.json", L"sessions\\stats.json"},
      };
      for (const auto& mp : maps) {
        string content;
        if (readFileUtf8(joinPath(legacy, mp.rel), content))
          writeFileUtf8(joinPath(g_stateRoot, mp.target), content);
      }
    }
  }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int) {
  // Self-embed takeover helper: wait for the old process to exit, replace the
  // target exe (CopyFile keeps its ADS streams) and relaunch it.
  {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
      if (argc >= 5 && wstring(argv[1]) == L"--takeover") {
        DWORD oldPid = wcstoul(argv[2], nullptr, 10);
        wstring target = argv[3];
        wstring selfPath = argv[4];
        HANDLE hp = OpenProcess(SYNCHRONIZE, FALSE, oldPid);
        if (hp) {
          WaitForSingleObject(hp, 20000);
          CloseHandle(hp);
        } else {
          Sleep(300);
        }
        for (int i = 0; i < 100; i++) {
          if (CopyFileW(selfPath.c_str(), target.c_str(), FALSE)) break;
          Sleep(100);
        }
        wstring cmd = L"\"" + target + L"\" --show --cleanup \"" + selfPath + L"\"";
        STARTUPINFOW si;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi;
        ZeroMemory(&pi, sizeof(pi));
        BOOL launched = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                                       &si, &pi);
        if (launched) {
          CloseHandle(pi.hProcess);
          CloseHandle(pi.hThread);
          LocalFree(argv);
          return 0;
        }
        LocalFree(argv);
        // Relaunch failed: fall through and run normally from the temp copy.
        cmdLine = nullptr;
      } else {
        for (int i = 2; i + 1 < argc; i++) {
          if (wstring(argv[i]) == L"--cleanup") {
            wstring p = argv[i + 1];
            for (int k = 0; k < 40; k++) {
              if (DeleteFileW(p.c_str())) break;
              Sleep(25);
            }
          }
        }
        LocalFree(argv);
      }
    }
  }
  g_inst = hInst;

  // Single instance: a second launch tells the running instance to show itself.
  HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\hidesuwa-chat-single");
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    for (int i = 0; i < 30; i++) {
      HWND h = FindWindowW(kClassName, nullptr);
      if (h) {
        PostMessageW(h, WM_APP_SHOW, 0, 0);
        break;
      }
      Sleep(100);
    }
    CloseHandle(mutex);
    return 0;
  }

  initDirs();
  loadConfig();
  g_apiKey = loadApiKey();
  loadHistory();
  loadStats();
  loadRecent();

  g_dpi = queryDpi(nullptr);
  g_winW = S(g_cfg.winW);
  g_winH = S(30);

  g_whiteBrush = CreateSolidBrush(RGB(255, 255, 255));

  WNDCLASSEXW wc;
  ZeroMemory(&wc, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = hInst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(101));
  wc.hIconSm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                            GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
  wc.lpszClassName = kClassName;
  wc.hbrBackground = nullptr;
  RegisterClassExW(&wc);

  // Initial position: use the configured spot if it looks valid; otherwise placeWindow() fixes it.
  int x = g_cfg.hasWindow ? g_cfg.winX : CW_USEDEFAULT;
  int y = g_cfg.hasWindow ? g_cfg.winY : CW_USEDEFAULT;
  g_hwnd = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_TOPMOST, kClassName, kTitle,
                           WS_POPUP | WS_CLIPCHILDREN, x, y, g_winW, g_winH, nullptr, nullptr, hInst, nullptr);
  if (!g_hwnd) return 1;

  g_dpi = queryDpi(g_hwnd);
  g_winW = S(g_cfg.winW);
  g_winH = S(30);
  g_barH = S(30);
  createFonts();

  g_edit = CreateWindowExW(0, L"EDIT", L"",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_LEFT | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL,
                           0, 0, 100, 24, g_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_INPUT)), hInst, nullptr);
  HMODULE richMod = LoadLibraryW(L"Msftedit.dll");
  const wchar_t* replyCls = richMod ? L"RICHEDIT50W" : L"EDIT";
  g_reply = CreateWindowExW(0, replyCls, L"", WS_CHILD | ES_MULTILINE | ES_READONLY | ES_NOHIDESEL, 0, 0, 100, 100,
                            g_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_REPLY)), hInst, nullptr);
  g_replyIsRich = (richMod != nullptr && g_reply != nullptr);
  if (g_edit) {
    SendMessageW(g_edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    SendMessageW(g_edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
    SendMessageW(g_edit, EM_SETLIMITTEXT, 32767, 0);
    ShowScrollBar(g_edit, SB_VERT, FALSE);
    SetWindowSubclass(g_edit, InputSubclass, 1, 0);
  }
  if (g_reply) {
    SendMessageW(g_reply, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    SendMessageW(g_reply, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
    if (g_replyIsRich) {
      SendMessageW(g_reply, EM_SETBKGNDCOLOR, 0, RGB(255, 255, 255));
      SendMessageW(g_reply, EM_AUTOURLDETECT, FALSE, 0);
      SendMessageW(g_reply, EM_SETLIMITTEXT, 0, 0);
    }
    SetWindowSubclass(g_reply, ReplySubclass, 2, 0);
  }

  layoutWindow();
  placeWindow();
  applyProtection();
  addTray();
  registerHotkey();

  const bool wantShow =
      g_cfg.showOnStart || g_apiKey.empty() || (cmdLine && wcsstr(cmdLine, L"--show") != nullptr);
  if (wantShow) showWindowMemo();

  MSG m;
  while (GetMessageW(&m, nullptr, 0, 0) > 0) {
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }

  if (!g_quitting) quitApp();
  cleanupRuntime();
  if (mutex) CloseHandle(mutex);
  return 0;
}
