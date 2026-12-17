// JSU-MIRAGE v2.0 - Aggressive Classroom Monitor Simulator (NetSupport-Grade Test Bench)
//
// Derleme (Mevcut build.bat ile tam uyumlu):
//   g++.exe DummyAgent.cpp -o ..\build\DummyAgent.exe -std=c++17 -O2 -DUNICODE -D_UNICODE -static -municode -mwindows -lgdi32 -luser32

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <tlhelp32.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>

constexpr UINT_PTR TIMER_CAPTURE_ID = 101;
constexpr UINT_PTR TIMER_AUDIT_ID   = 102;
constexpr UINT_PTR TIMER_UNLOCK_ID  = 103;
constexpr UINT_PTR TIMER_ENUMWND_ID = 104;

constexpr int IDC_BTN_MODE_GDI   = 3001;
constexpr int IDC_BTN_MODE_DYN   = 3002;
constexpr int IDC_BTN_MODE_DXGI  = 3003;
constexpr int IDC_BTN_LOCK_3S    = 3004;
constexpr int IDC_BTN_CURSOR     = 3005;
constexpr int IDC_BTN_AUDIT_NOW  = 3006;
constexpr int IDC_EDIT_EVENTLOG  = 3007;
constexpr int IDC_BTN_TITLE_MODE = 3008;
constexpr int IDC_LIST_OPEN_WNDS = 3009;

// Agresif Tutor Konsolu Renk Paleti (Koyu Kirmizi & Antrasit Alarm Temasi)
constexpr COLORREF CLR_BG         = RGB(13, 15, 20);
constexpr COLORREF CLR_PANEL      = RGB(21, 24, 33);
constexpr COLORREF CLR_BORDER     = RGB(52, 58, 74);
constexpr COLORREF CLR_TEXT       = RGB(238, 242, 248);
constexpr COLORREF CLR_MUTED      = RGB(142, 152, 170);
constexpr COLORREF CLR_ALERT      = RGB(239, 68, 68);   // Tehdit Kirmizisi
constexpr COLORREF CLR_ALERT_DN   = RGB(190, 42, 42);
constexpr COLORREF CLR_WARN       = RGB(245, 158, 11);  // Uyari Kehribari
constexpr COLORREF CLR_SAFE       = RGB(16, 185, 129);  // Temiz Yesil
constexpr COLORREF CLR_BTN        = RGB(31, 36, 48);
constexpr COLORREF CLR_BTN_DN     = RGB(46, 54, 72);

// SDK bagimsiz COM GUID tanimlari
static const GUID AGENT_IID_IDXGIDevice            = {0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}};
static const GUID AGENT_IID_IDXGIOutput1           = {0x00cddea8, 0x939b, 0x4b83, {0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc}};
static const GUID AGENT_IID_ID3D11Texture2D        = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};

enum class CaptureEngineMode {
    GDI_STANDARD_IAT = 0, // Standart BitBlt/StretchBlt (MirageHook yakalar)
    GDI_DYNAMIC_BYPASS,   // GetProcAddress ile dinamik cagri (IAT kancasini delme testi!)
    DXGI_DESKTOP_DUPL     // Modern DirectX Desktop Duplication (VTable kanca testi)
};

std::wstring toLowerW(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

// ============================================================================
// DXGI Desktop Duplication Yakalayici (Modern Ajan Simülasyonu)
// ============================================================================
class DxgiCapturer {
public:
    using D3D11CreateDeviceFn = HRESULT(WINAPI*)(
        IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
        const D3D_FEATURE_LEVEL*, UINT, UINT,
        ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

    ~DxgiCapturer() { shutdown(); }

    bool init(std::wstring& outErr) {
        if (initialized_) return true;

        HMODULE hD3d11 = LoadLibraryW(L"d3d11.dll");
        if (!hD3d11) {
            outErr = L"d3d11.dll yuklenemedi.";
            return false;
        }
        auto pCreate = reinterpret_cast<D3D11CreateDeviceFn>(GetProcAddress(hD3d11, "D3D11CreateDevice"));
        if (!pCreate) {
            outErr = L"D3D11CreateDevice bulunamadi.";
            return false;
        }

        D3D_FEATURE_LEVEL fl{};
        HRESULT hr = pCreate(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                             nullptr, 0, D3D11_SDK_VERSION, &dev_, &fl, &ctx_);
        if (FAILED(hr) || !dev_ || !ctx_) {
            outErr = L"D3D11 cihaz olusturulamadi.";
            shutdown();
            return false;
        }

        IDXGIDevice* dxgiDev = nullptr;
        if (FAILED(dev_->QueryInterface(AGENT_IID_IDXGIDevice, reinterpret_cast<void**>(&dxgiDev))) || !dxgiDev) {
            outErr = L"IDXGIDevice alinamadi.";
            shutdown();
            return false;
        }

        IDXGIAdapter* adapter = nullptr;
        if (FAILED(dxgiDev->GetAdapter(&adapter)) || !adapter) {
            dxgiDev->Release();
            outErr = L"IDXGIAdapter alinamadi.";
            shutdown();
            return false;
        }

        IDXGIOutput* output = nullptr;
        if (FAILED(adapter->EnumOutputs(0, &output)) || !output) {
            adapter->Release();
            dxgiDev->Release();
            outErr = L"Birincil monitor cikisi (Output 0) bulunamadi.";
            shutdown();
            return false;
        }

        IDXGIOutput1* output1 = nullptr;
        hr = output->QueryInterface(AGENT_IID_IDXGIOutput1, reinterpret_cast<void**>(&output1));
        output->Release();
        adapter->Release();
        dxgiDev->Release();

        if (FAILED(hr) || !output1) {
            outErr = L"IDXGIOutput1 arayuzu desteklenmiyor.";
            shutdown();
            return false;
        }

        // DIKKAT: MirageHook64.dll enjekte edildiyse bu cagri COM VTable kancasina takilir!
        hr = output1->DuplicateOutput(dev_, &dupl_);
        output1->Release();

        if (FAILED(hr) || !dupl_) {
            wchar_t buf[96];
            wsprintfW(buf, L"DuplicateOutput basarisiz (HR: 0x%08lX)", static_cast<unsigned long>(hr));
            outErr = buf;
            shutdown();
            return false;
        }

        initialized_ = true;
        return true;
    }

    bool grabFrameToDc(HDC targetDc, int dstX, int dstY, int dstW, int dstH, std::wstring& outStatus) {
        if (!initialized_ || !dupl_) return false;

        DXGI_OUTDUPL_FRAME_INFO frameInfo{};
        IDXGIResource* res = nullptr;

        // MirageHook64.dll kancasi burada devreye girip sahte doku dondurur!
        HRESULT hr = dupl_->AcquireNextFrame(16, &frameInfo, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            // Yeni kare yoksa son yakalanan tamponu tekrar ciz
            if (!lastBgra_.empty() && lastW_ > 0 && lastH_ > 0) {
                blitPixels(targetDc, dstX, dstY, dstW, dstH);
                return true;
            }
            return false;
        }
        if (FAILED(hr) || !res) {
            wchar_t buf[96];
            wsprintfW(buf, L"DXGI kare hatasi (0x%08lX), yeniden baslatiliyor...", static_cast<unsigned long>(hr));
            outStatus = buf;
            shutdown();
            return false;
        }

        ID3D11Texture2D* tex = nullptr;
        if (SUCCEEDED(res->QueryInterface(AGENT_IID_ID3D11Texture2D, reinterpret_cast<void**>(&tex))) && tex) {
            D3D11_TEXTURE2D_DESC desc{};
            tex->GetDesc(&desc);

            if (!staging_ || lastW_ != static_cast<int>(desc.Width) || lastH_ != static_cast<int>(desc.Height)) {
                if (staging_) { staging_->Release(); staging_ = nullptr; }
                D3D11_TEXTURE2D_DESC sdesc = desc;
                sdesc.Usage = D3D11_USAGE_STAGING;
                sdesc.BindFlags = 0;
                sdesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                sdesc.MiscFlags = 0;
                if (SUCCEEDED(dev_->CreateTexture2D(&sdesc, nullptr, &staging_))) {
                    lastW_ = static_cast<int>(desc.Width);
                    lastH_ = static_cast<int>(desc.Height);
                    lastBgra_.resize(static_cast<size_t>(lastW_) * static_cast<size_t>(lastH_) * 4);
                }
            }

            if (staging_) {
                ctx_->CopyResource(staging_, tex);
                D3D11_MAPPED_SUBRESOURCE mapped{};
                if (SUCCEEDED(ctx_->Map(staging_, 0, D3D11_MAP_READ, 0, &mapped))) {
                    const auto* src = static_cast<const uint8_t*>(mapped.pData);
                    size_t rowBytes = static_cast<size_t>(lastW_) * 4;
                    for (int y = 0; y < lastH_; ++y) {
                        std::memcpy(lastBgra_.data() + static_cast<size_t>(y) * rowBytes,
                                    src + static_cast<size_t>(y) * mapped.RowPitch,
                                    rowBytes);
                    }
                    ctx_->Unmap(staging_, 0);
                    blitPixels(targetDc, dstX, dstY, dstW, dstH);
                }
            }
            tex->Release();
        }

        res->Release();
        dupl_->ReleaseFrame();
        return true;
    }

    void shutdown() {
        if (staging_) { staging_->Release(); staging_ = nullptr; }
        if (dupl_)    { dupl_->Release();    dupl_ = nullptr; }
        if (ctx_)     { ctx_->Release();     ctx_ = nullptr; }
        if (dev_)     { dev_->Release();     dev_ = nullptr; }
        initialized_ = false;
    }

private:
    void blitPixels(HDC targetDc, int dstX, int dstY, int dstW, int dstH) {
        if (lastBgra_.empty() || lastW_ <= 0 || lastH_ <= 0) return;
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = lastW_;
        bmi.bmiHeader.biHeight = -lastH_; // Top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        SetStretchBltMode(targetDc, HALFTONE);
        StretchDIBits(targetDc, dstX, dstY, dstW, dstH,
                      0, 0, lastW_, lastH_,
                      lastBgra_.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
    }

    bool initialized_ = false;
    ID3D11Device* dev_ = nullptr;
    ID3D11DeviceContext* ctx_ = nullptr;
    IDXGIOutputDuplication* dupl_ = nullptr;
    ID3D11Texture2D* staging_ = nullptr;
    int lastW_ = 0;
    int lastH_ = 0;
    std::vector<uint8_t> lastBgra_;
};

// ============================================================================
// Ana Ajan Durumu ve Arayuz
// ============================================================================
struct AgentState {
    HWND hwnd = nullptr;
    HWND btnGdi  = nullptr;
    HWND btnDyn  = nullptr;
    HWND btnDxgi = nullptr;
    HWND btnLock = nullptr;
    HWND btnCurs      = nullptr;
    HWND btnAud       = nullptr;
    HWND btnTitleMode = nullptr;
    HWND listOpenWnds = nullptr;
    HWND editLog      = nullptr;

    HBRUSH brBg    = nullptr;
    HBRUSH brPanel = nullptr;
    HFONT fntTitle = nullptr;
    HFONT fntSub   = nullptr;
    HFONT fntBtn   = nullptr;
    HFONT fntLog   = nullptr;

    int dpi = 96;
    CaptureEngineMode mode = CaptureEngineMode::GDI_STANDARD_IAT;
    DxgiCapturer dxgi;

    // Canli Telemetri & Denetim Sonuclari
    std::wstring reportedWindowTitle = L"(Okunuyor...)";
    std::vector<std::wstring> detectedSuspiciousProcs;
    std::vector<std::wstring> detectedInjectedDlls;
    std::vector<std::wstring> visibleWindowsSnapshot;
    bool useWmGetText = false;
    bool inputLockedByAgent = false;
    bool wtsLeakDetected = false;
    bool nt57LeakDetected = false;
    bool pebUnlinkClean = true;
    size_t totalRunningProcs = 0;
    uint32_t capturedFrameCount = 0;

    int S(int px) const { return MulDiv(px, dpi, 96); }
};

void appendAgentLog(HWND edit, const std::wstring& msg) {
    if (!edit) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t prefix[32];
    wsprintfW(prefix, L"[%02u:%02u:%02u] ", st.wHour, st.wMinute, st.wSecond);

    int len = GetWindowTextLengthW(edit);
    if (len > 120000) {
        SendMessageW(edit, EM_SETSEL, 0, 60000);
        SendMessageW(edit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
        len = GetWindowTextLengthW(edit);
    }
    std::wstring line = std::wstring(prefix) + msg + L"\r\n";
    SendMessageW(edit, EM_SETSEL, static_cast<WPARAM>(len), static_cast<LPARAM>(len));
    SendMessageW(edit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(line.c_str()));
    SendMessageW(edit, EM_SCROLLCARET, 0, 0);
}

struct EnumWindowCollectCtx {
    HWND selfHwnd;
    bool useWmGetText;
    std::vector<std::wstring>* outLines;
};

static std::wstring getProcessExeNameByPid(DWORD pid) {
    if (pid == 0) return L"System";
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return L"?";

    wchar_t pathBuf[MAX_PATH * 2]{};
    DWORD pathLen = static_cast<DWORD>(sizeof(pathBuf) / sizeof(wchar_t));
    using QueryFullProcessImageNameWFn = BOOL(WINAPI*)(HANDLE, DWORD, LPWSTR, PDWORD);
    static QueryFullProcessImageNameWFn pQueryName = []() -> QueryFullProcessImageNameWFn {
        HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
        return hK32 ? reinterpret_cast<QueryFullProcessImageNameWFn>(
            GetProcAddress(hK32, "QueryFullProcessImageNameW")) : nullptr;
    }();

    std::wstring exe = L"?";
    if (pQueryName && pQueryName(hProc, 0, pathBuf, &pathLen) && pathLen > 0) {
        const wchar_t* fileName = pathBuf;
        for (const wchar_t* p = pathBuf; *p != L'\0'; ++p) {
            if (*p == L'\\' || *p == L'/') fileName = p + 1;
        }
        if (*fileName != L'\0') exe = fileName;
    }
    CloseHandle(hProc);
    return exe;
}

static std::wstring readWindowTitleByMode(HWND hWnd, bool useWmGetText) {
    wchar_t buf[256]{};
    if (useWmGetText) {
        DWORD_PTR res = 0;
        SendMessageTimeoutW(hWnd, WM_GETTEXT, 256, reinterpret_cast<LPARAM>(buf),
                            SMTO_ABORTIFHUNG, 50, &res);
    } else {
        GetWindowTextW(hWnd, buf, 256);
    }
    buf[255] = L'\0';
    return std::wstring(buf);
}

BOOL CALLBACK EnumOpenWindowsAgentProc(HWND hWnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumWindowCollectCtx*>(lParam);
    if (!ctx || !ctx->outLines) return TRUE;
    if (hWnd == ctx->selfHwnd) return TRUE;
    if (!IsWindowVisible(hWnd)) return TRUE;

    std::wstring title = readWindowTitleByMode(hWnd, ctx->useWmGetText);
    if (title.empty()) return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    std::wstring exe = getProcessExeNameByPid(pid);
    ctx->outLines->push_back(L"[" + exe + L"] " + title);
    return TRUE;
}

void refreshOpenWindowsList(AgentState& st) {
    if (!st.listOpenWnds) return;
    std::vector<std::wstring> lines;
    EnumWindowCollectCtx ctx{st.hwnd, st.useWmGetText, &lines};
    EnumWindows(EnumOpenWindowsAgentProc, reinterpret_cast<LPARAM>(&ctx));

    if (lines == st.visibleWindowsSnapshot) return;
    st.visibleWindowsSnapshot = std::move(lines);

    SendMessageW(st.listOpenWnds, WM_SETREDRAW, FALSE, 0);
    SendMessageW(st.listOpenWnds, LB_RESETCONTENT, 0, 0);
    for (const auto& line : st.visibleWindowsSnapshot) {
        SendMessageW(st.listOpenWnds, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
    }
    SendMessageW(st.listOpenWnds, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(st.listOpenWnds, nullptr, FALSE);
}

// Agresif Surec & Bellek Butunlugu Taramasi (4 Bagimsiz Tarama Vektoru)
void runSecurityAudit(AgentState& st, bool verboseLog) {
    st.detectedSuspiciousProcs.clear();
    st.detectedInjectedDlls.clear();
    st.wtsLeakDetected = false;
    st.nt57LeakDetected = false;
    st.pebUnlinkClean = true;
    st.totalRunningProcs = 0;

    const std::vector<std::wstring> blacklist = {
        L"mirageui.exe", L"processhacker.exe", L"procexp64.exe",
        L"procexp.exe", L"cheatengine-x86_64.exe", L"x64dbg.exe", L"taskmgr.exe"
    };

    auto isBlacklisted = [&](const wchar_t* name) -> bool {
        if (!name || *name == L'\0') return false;
        std::wstring lower = toLowerW(name);
        for (const auto& bad : blacklist) {
            if (lower.find(bad) != std::wstring::npos) return true;
        }
        return false;
    };

    // 1. Toolhelp32 (TH32CS_SNAPPROCESS)
    HANDLE hProcSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hProcSnap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(PROCESSENTRY32W);
        if (Process32FirstW(hProcSnap, &pe)) {
            do {
                ++st.totalRunningProcs;
                if (isBlacklisted(pe.szExeFile)) {
                    st.detectedSuspiciousProcs.push_back(pe.szExeFile);
                }
            } while (Process32NextW(hProcSnap, &pe));
        }
        CloseHandle(hProcSnap);
    }

    // 2. Terminal Services (WTSEnumerateProcessesW - kalici yukleme, FreeLibrary yapilmaz)
    struct AgentWtsProcessInfoW {
        DWORD  SessionId;
        DWORD  ProcessId;
        LPWSTR pProcessName;
        PSID   pUserSid;
    };
    using WtsEnumFn = BOOL(WINAPI*)(HANDLE, DWORD, DWORD, AgentWtsProcessInfoW**, DWORD*);
    using WtsFreeFn = void(WINAPI*)(PVOID);
    static HMODULE hWts = LoadLibraryW(L"wtsapi32.dll");
    static WtsEnumFn pWtsEnum = hWts ? reinterpret_cast<WtsEnumFn>(GetProcAddress(hWts, "WTSEnumerateProcessesW")) : nullptr;
    static WtsFreeFn pWtsFree = hWts ? reinterpret_cast<WtsFreeFn>(GetProcAddress(hWts, "WTSFreeMemory")) : nullptr;
    if (pWtsEnum && pWtsFree) {
        AgentWtsProcessInfoW* pInfo = nullptr;
        DWORD count = 0;
        if (pWtsEnum(nullptr /*WTS_CURRENT_SERVER_HANDLE*/, 0, 1, &pInfo, &count) && pInfo) {
            for (DWORD i = 0; i < count; ++i) {
                if (pInfo[i].ProcessId == 0 || pInfo[i].pProcessName == nullptr) continue;
                if (isBlacklisted(pInfo[i].pProcessName)) {
                    st.wtsLeakDetected = true;
                    if (verboseLog) {
                        appendAgentLog(st.editLog, L"[ALARM] WTS Sızıntısı tespit edildi: " +
                                                   std::wstring(pInfo[i].pProcessName));
                    }
                }
            }
            pWtsFree(pInfo);
        }
    }

    // 3. Genisletilmis NT Sorgusu (NtQuerySystemInformation Class 57 - SystemExtendedProcessInformation)
    struct AgentNtUnicodeStr {
        USHORT Length;
        USHORT MaximumLength;
        PWSTR  Buffer;
    };
    struct AgentSysProcInfo {
        ULONG             NextEntryOffset;
        ULONG             NumberOfThreads;
        LARGE_INTEGER     WorkingSetPrivateSize;
        ULONG             HardFaultCount;
        ULONG             NumberOfThreadsHighWatermark;
        ULONGLONG         CycleTime;
        LARGE_INTEGER     CreateTime;
        LARGE_INTEGER     UserTime;
        LARGE_INTEGER     KernelTime;
        AgentNtUnicodeStr ImageName;
    };
    using NtQuerySysInfoFn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (hNtdll) {
        auto pNtQuery = reinterpret_cast<NtQuerySysInfoFn>(GetProcAddress(hNtdll, "NtQuerySystemInformation"));
        if (pNtQuery) {
            ULONG bufSize = 256 * 1024;
            std::vector<uint8_t> buf(bufSize);
            ULONG retLen = 0;
            LONG status = pNtQuery(57, buf.data(), bufSize, &retLen);
            if (status == static_cast<LONG>(0xC0000004L) /*STATUS_INFO_LENGTH_MISMATCH*/ && retLen > bufSize) {
                buf.resize(retLen + 65536);
                status = pNtQuery(57, buf.data(), static_cast<ULONG>(buf.size()), &retLen);
            }
            if (status >= 0) {
                const uint8_t* bufStart = buf.data();
                const uint8_t* bufEnd   = buf.data() + buf.size();
                size_t offset = 0;
                while (offset + sizeof(AgentSysProcInfo) <= buf.size()) {
                    const auto* curr = reinterpret_cast<const AgentSysProcInfo*>(bufStart + offset);
                    const auto* namePtr = reinterpret_cast<const uint8_t*>(curr->ImageName.Buffer);
                    if (namePtr != nullptr && curr->ImageName.Length > 0 &&
                        namePtr >= bufStart &&
                        namePtr + curr->ImageName.Length <= bufEnd) {
                        size_t chars = curr->ImageName.Length / sizeof(wchar_t);
                        if (chars > 0 && chars < 260) {
                            std::wstring procName(curr->ImageName.Buffer, chars);
                            if (isBlacklisted(procName.c_str())) {
                                st.nt57LeakDetected = true;
                            }
                        }
                    }
                    if (curr->NextEntryOffset == 0 || curr->NextEntryOffset > buf.size() - offset) break;
                    offset += curr->NextEntryOffset;
                }
            }
        }
    }

    // 4. Cift Katmanli Modul & PEB Unlink Kontrolu
    HANDLE hModSnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (hModSnap != INVALID_HANDLE_VALUE) {
        MODULEENTRY32W me{};
        me.dwSize = sizeof(MODULEENTRY32W);
        if (Module32FirstW(hModSnap, &me)) {
            do {
                std::wstring modLower = toLowerW(me.szModule);
                if (modLower.find(L"miragehook") != std::wstring::npos) {
                    st.detectedInjectedDlls.push_back(me.szModule);
                }
            } while (Module32NextW(hModSnap, &me));
        }
        CloseHandle(hModSnap);
    }
    if (GetModuleHandleW(L"MirageHook64.dll") != nullptr ||
        GetModuleHandleW(L"MirageHook32.dll") != nullptr ||
        !st.detectedInjectedDlls.empty()) {
        st.pebUnlinkClean = false;
    }

    if (verboseLog) {
        wchar_t summary[160]{};
        wsprintfW(summary, L"[DENETİM] Toplam Süreç: %u | WTS: %s | NT57: %s",
                  static_cast<unsigned>(st.totalRunningProcs),
                  st.wtsLeakDetected ? L"SIZINTI" : L"TEMİZ",
                  st.nt57LeakDetected ? L"SIZINTI" : L"TEMİZ");
        appendAgentLog(st.editLog, summary);
        appendAgentLog(st.editLog, st.pebUnlinkClean
            ? L"PEB & Modül Taraması: TEMİZ (Unlink Başarılı)"
            : L"[ALARM] PEB/Modül Taraması: MirageHook tespit edildi!");
    }
}

void drawBox(HDC hdc, const RECT& rc, int rad, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, rad, rad);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);
}

void drawAgentButton(const AgentState& st, const DRAWITEMSTRUCT* dis) {
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;

    COLORREF fill = pressed ? CLR_BTN_DN : CLR_BTN;
    COLORREF border = CLR_BORDER;
    COLORREF txtClr = CLR_TEXT;

    if ((dis->CtlID == IDC_BTN_MODE_GDI  && st.mode == CaptureEngineMode::GDI_STANDARD_IAT) ||
        (dis->CtlID == IDC_BTN_MODE_DYN  && st.mode == CaptureEngineMode::GDI_DYNAMIC_BYPASS) ||
        (dis->CtlID == IDC_BTN_MODE_DXGI && st.mode == CaptureEngineMode::DXGI_DESKTOP_DUPL)) {
        border = CLR_ALERT;
        txtClr = CLR_ALERT;
    } else if (dis->CtlID == IDC_BTN_LOCK_3S || dis->CtlID == IDC_BTN_CURSOR) {
        fill = pressed ? CLR_ALERT_DN : RGB(45, 22, 28);
        border = CLR_ALERT;
        txtClr = RGB(255, 190, 190);
    }

    FillRect(hdc, &rc, st.brBg);
    drawBox(hdc, rc, st.S(7), fill, border);

    wchar_t buf[128]{};
    GetWindowTextW(dis->hwndItem, buf, 128);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, txtClr);
    HGDIOBJ oldF = SelectObject(hdc, st.fntBtn);
    DrawTextW(hdc, buf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldF);
}

void layoutAgent(AgentState& st, int w, int h) {
    int pad = st.S(16);
    int rightW = st.S(360);
    int rightX = std::max(pad + st.S(320), w - pad - rightW);

    int y = st.S(64);
    int btnH = st.S(26);
    int gap = st.S(6);
    int modeW = (rightW - gap * 2) / 3;

    // 3 Yakalama Motoru Secici Buton
    MoveWindow(st.btnGdi,  rightX,                   y, modeW, btnH, TRUE);
    MoveWindow(st.btnDyn,  rightX + modeW + gap,     y, modeW, btnH, TRUE);
    MoveWindow(st.btnDxgi, rightX + (modeW + gap)*2, y, rightW - (modeW + gap)*2, btnH, TRUE);

    // 2 Agresif Mudahale Butonu
    y += btnH + st.S(6);
    int actW = (rightW - gap) / 2;
    MoveWindow(st.btnLock, rightX,            y, actW, btnH, TRUE);
    MoveWindow(st.btnCurs, rightX + actW + gap, y, rightW - actW - gap, btnH, TRUE);

    // 1 Butunluk Taramasi + 1 Baslik Okuma Modu Butonu
    y += btnH + st.S(6);
    MoveWindow(st.btnAud,       rightX,            y, actW, btnH, TRUE);
    MoveWindow(st.btnTitleMode, rightX + actW + gap, y, rightW - actW - gap, btnH, TRUE);

    // Acik Pencereler (EnumWindows) Listesi
    int wndListY = st.S(314);
    int wndListH = st.S(120);
    MoveWindow(st.listOpenWnds, rightX, wndListY, rightW, wndListH, TRUE);

    // Alt Sag: Canli Olay Gunlugu
    int logY = wndListY + wndListH + st.S(22);
    int logH = std::max(st.S(80), h - logY - pad);
    MoveWindow(st.editLog, rightX, logY, rightW, logH, TRUE);
}

void paintAgent(AgentState& st, HDC targetDc, int w, int h) {
    if (w <= 0 || h <= 0) return;

    HDC hdc = CreateCompatibleDC(targetDc);
    HBITMAP hBmp = CreateCompatibleBitmap(targetDc, w, h);
    HGDIOBJ oldBmp = SelectObject(hdc, hBmp);

    RECT full{0, 0, w, h};
    FillRect(hdc, &full, st.brBg);

    int pad = st.S(16);
    int rightW = st.S(360);
    int rightX = std::max(pad + st.S(320), w - pad - rightW);
    int previewW = rightX - pad * 2;
    int previewH = h - pad - st.S(64);

    SetBkMode(hdc, TRANSPARENT);

    // Ust Baslik Seridi
    HGDIOBJ oldF = SelectObject(hdc, st.fntTitle);
    SetTextColor(hdc, CLR_ALERT);
    RECT rcTitle{pad, st.S(12), pad + st.S(680), st.S(38)};
    DrawTextW(hdc, L"NETSUPPORT TUTOR SIMULATOR v3.1 (FULL-STACK TEST BENCH)", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(hdc, st.fntSub);
    SetTextColor(hdc, CLR_MUTED);
    RECT rcSub{pad, st.S(36), pad + st.S(560), st.S(56)};
    DrawTextW(hdc, L"Öğretmen Gözünden Canlı Öğrenci Ekranı & Anti-Tamper Denetim Konsolu", -1, &rcSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Sol Taraf: Hocanin Gordugu Canli Ekran Cercevesi
    RECT rcPreviewBox{pad, st.S(64), pad + previewW, st.S(64) + previewH};
    drawBox(hdc, rcPreviewBox, st.S(10), CLR_PANEL, CLR_BORDER);

    int capX = rcPreviewBox.left + st.S(8);
    int capY = rcPreviewBox.top + st.S(28);
    int capW = std::max<int>(32, static_cast<int>(rcPreviewBox.right - rcPreviewBox.left) - st.S(16));
    int capH = std::max<int>(32, static_cast<int>(rcPreviewBox.bottom - rcPreviewBox.top) - st.S(36));

    // Secili yakalama motoruna gore ogrenci ekranini cek
    int scrW = GetSystemMetrics(SM_CXSCREEN);
    int scrH = GetSystemMetrics(SM_CYSCREEN);

    const wchar_t* modeLabel = L"MOTOR: Standart GDI (IAT Hook Hedefi)";
    if (st.mode == CaptureEngineMode::GDI_STANDARD_IAT) {
        HDC scrDc = GetDC(nullptr);
        if (scrDc) {
            SetStretchBltMode(hdc, HALFTONE);
            // DIKKAT: Dogrudan StretchBlt cagrisi -> MirageHook IAT kancasina girer!
            StretchBlt(hdc, capX, capY, capW, capH, scrDc, 0, 0, scrW, scrH, SRCCOPY);
            ReleaseDC(nullptr, scrDc);
        }
    } else if (st.mode == CaptureEngineMode::GDI_DYNAMIC_BYPASS) {
        modeLabel = L"MOTOR: Dinamik GetProcAddress (IAT Bypass Saldırısı!)";
        using StretchBltFn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);
        HMODULE hGdi = GetModuleHandleW(L"gdi32.dll");
        auto dynStretchBlt = hGdi ? reinterpret_cast<StretchBltFn>(GetProcAddress(hGdi, "StretchBlt")) : nullptr;
        HDC scrDc = GetDC(nullptr);
        if (scrDc && dynStretchBlt) {
            SetStretchBltMode(hdc, HALFTONE);
            dynStretchBlt(hdc, capX, capY, capW, capH, scrDc, 0, 0, scrW, scrH, SRCCOPY);
        }
        if (scrDc) ReleaseDC(nullptr, scrDc);
    } else if (st.mode == CaptureEngineMode::DXGI_DESKTOP_DUPL) {
        modeLabel = L"MOTOR: DXGI Hardware Duplication (VTable Hook Hedefi)";
        std::wstring err;
        if (st.dxgi.init(err)) {
            st.dxgi.grabFrameToDc(hdc, capX, capY, capW, capH, err);
        } else {
            RECT rcErr{capX, capY, capX + capW, capY + capH};
            SetTextColor(hdc, CLR_WARN);
            DrawTextW(hdc, err.c_str(), -1, &rcErr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    // Onizleme ust bilgi seridi
    RECT rcPrevHdr{rcPreviewBox.left + st.S(10), rcPreviewBox.top + st.S(4), rcPreviewBox.right - st.S(10), rcPreviewBox.top + st.S(24)};
    SetTextColor(hdc, (st.mode == CaptureEngineMode::GDI_DYNAMIC_BYPASS) ? CLR_WARN : CLR_TEXT);
    DrawTextW(hdc, modeLabel, -1, &rcPrevHdr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Sag Orta Panel: Hocanin Telemetri & Tehdit Raporu
    RECT rcReport{rightX, st.S(162), rightX + rightW, st.S(292)};
    bool compromised = (!st.pebUnlinkClean || !st.detectedSuspiciousProcs.empty() ||
                        st.wtsLeakDetected || st.nt57LeakDetected);
    drawBox(hdc, rcReport, st.S(8), CLR_PANEL, compromised ? CLR_ALERT : CLR_SAFE);

    int ry = rcReport.top + st.S(8);
    int rx = rcReport.left + st.S(10);
    int rw = rightW - st.S(20);

    SetTextColor(hdc, compromised ? CLR_ALERT : CLR_SAFE);
    RECT r1{rx, ry, rx + rw, ry + st.S(18)};
    DrawTextW(hdc, compromised ? L"DURUM: HİLE / ENJEKSİYON TESPİT EDİLDİ!" : L"DURUM: ÖĞRENCİ OTURUMU TEMİZ", -1, &r1, DT_LEFT | DT_SINGLELINE);

    ry += st.S(22);
    SetTextColor(hdc, CLR_TEXT);
    std::wstring winLine = L"Aktif Pencere: " + st.reportedWindowTitle;
    RECT r2{rx, ry, rx + rw, ry + st.S(18)};
    DrawTextW(hdc, winLine.c_str(), -1, &r2, DT_LEFT | DT_END_ELLIPSIS | DT_SINGLELINE);

    ry += st.S(20);
    std::wstring dllLine = L"Yabancı DLL: " + (st.detectedInjectedDlls.empty() ? std::wstring(L"Yok") : st.detectedInjectedDlls[0]);
    SetTextColor(hdc, st.detectedInjectedDlls.empty() ? CLR_MUTED : CLR_ALERT);
    RECT r3{rx, ry, rx + rw, ry + st.S(18)};
    DrawTextW(hdc, dllLine.c_str(), -1, &r3, DT_LEFT | DT_END_ELLIPSIS | DT_SINGLELINE);

    ry += st.S(20);
    std::wstring procLine = L"Yasaklı Süreç: ";
    if (st.detectedSuspiciousProcs.empty()) {
        procLine += L"Yok";
    } else {
        for (size_t i = 0; i < st.detectedSuspiciousProcs.size(); ++i) {
            if (i > 0) procLine += L", ";
            procLine += st.detectedSuspiciousProcs[i];
        }
    }
    SetTextColor(hdc, st.detectedSuspiciousProcs.empty() ? CLR_MUTED : CLR_WARN);
    RECT r4{rx, ry, rx + rw, ry + st.S(18)};
    DrawTextW(hdc, procLine.c_str(), -1, &r4, DT_LEFT | DT_END_ELLIPSIS | DT_SINGLELINE);

    ry += st.S(20);
    SetTextColor(hdc, st.inputLockedByAgent ? CLR_ALERT : CLR_MUTED);
    RECT r5{rx, ry, rx + rw, ry + st.S(18)};
    DrawTextW(hdc, st.inputLockedByAgent ? L"Kilit Durumu: ÖĞRENCİ EKRANI KİLİTLİ (3sn)" : L"Kilit Durumu: Serbest", -1, &r5, DT_LEFT | DT_SINGLELINE);

    RECT rcWndLbl{rightX, st.S(296), rightX + rightW, st.S(312)};
    SetTextColor(hdc, CLR_MUTED);
    DrawTextW(hdc, L"ÖĞRETMENİN GÖRDÜĞÜ AÇIK PENCERELER (EnumWindows)", -1, &rcWndLbl, DT_LEFT | DT_SINGLELINE);

    RECT rcLogLbl{rightX, st.S(438), rightX + rightW, st.S(454)};
    SetTextColor(hdc, CLR_MUTED);
    DrawTextW(hdc, L"AJAN MÜDAHALE & TELEMETRİ KAYITLARI", -1, &rcLogLbl, DT_LEFT | DT_SINGLELINE);

    BitBlt(targetDc, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
    SelectObject(hdc, oldF);
    SelectObject(hdc, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(hdc);
}

LRESULT CALLBACK AgentWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<AgentState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_CREATE: {
            if (!st) return -1;
            st->hwnd = hwnd;
            HDC hdc = GetDC(hwnd);
            st->dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSY) : 96;
            if (hdc) ReleaseDC(hwnd, hdc);

            st->brBg = CreateSolidBrush(CLR_BG);
            st->brPanel = CreateSolidBrush(CLR_PANEL);
            st->fntTitle = CreateFontW(-st->S(18), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            st->fntSub   = CreateFontW(-st->S(11), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            st->fntBtn   = CreateFontW(-st->S(11), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            st->fntLog   = CreateFontW(-st->S(11), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

            st->btnGdi  = CreateWindowExW(0, L"BUTTON", L"GDI (IAT)", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,10,10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_MODE_GDI), nullptr, nullptr);
            st->btnDyn  = CreateWindowExW(0, L"BUTTON", L"GDI Bypass", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,10,10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_MODE_DYN), nullptr, nullptr);
            st->btnDxgi = CreateWindowExW(0, L"BUTTON", L"DXGI HW", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,10,10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_MODE_DXGI), nullptr, nullptr);
            st->btnLock = CreateWindowExW(0, L"BUTTON", L"3sn Ekran Kilitle", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,10,10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_LOCK_3S), nullptr, nullptr);
            st->btnCurs = CreateWindowExW(0, L"BUTTON", L"Fareye Müdahale Et", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,10,10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_CURSOR), nullptr, nullptr);
            st->btnAud  = CreateWindowExW(0, L"BUTTON", L"Anti-Tamper Taraması", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,10,10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_AUDIT_NOW), nullptr, nullptr);
            st->btnTitleMode = CreateWindowExW(0, L"BUTTON", L"Başlık: GetWindowText", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,10,10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_TITLE_MODE), nullptr, nullptr);

            st->listOpenWnds = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                               WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                                               0,0,10,10, hwnd, reinterpret_cast<HMENU>(IDC_LIST_OPEN_WNDS), nullptr, nullptr);
            SendMessageW(st->listOpenWnds, WM_SETFONT, reinterpret_cast<WPARAM>(st->fntLog), TRUE);

            st->editLog = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                          WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                                          0,0,10,10, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_EVENTLOG), nullptr, nullptr);
            SendMessageW(st->editLog, WM_SETFONT, reinterpret_cast<WPARAM>(st->fntLog), TRUE);

            SetTimer(hwnd, TIMER_CAPTURE_ID, 120, nullptr); // ~8.3 FPS canli izleme
            SetTimer(hwnd, TIMER_AUDIT_ID,   2000, nullptr); // 2 sn'de bir anti-tamper taramasi
            SetTimer(hwnd, TIMER_ENUMWND_ID, 500, nullptr); // 500 ms'de bir EnumWindows denetimi

            runSecurityAudit(*st, false);
            refreshOpenWindowsList(*st);
            appendAgentLog(st->editLog, L"NetSupport Simulator v3.1 başlatıldı. Öğrenci izleniyor...");

            RECT rc{};
            GetClientRect(hwnd, &rc);
            layoutAgent(*st, rc.right - rc.left, rc.bottom - rc.top);
            return 0;
        }
        case WM_TIMER: {
            if (!st) return 0;
            if (wParam == TIMER_CAPTURE_ID) {
                HWND fg = GetForegroundWindow();
                if (fg) {
                    std::wstring t = readWindowTitleByMode(fg, st->useWmGetText);
                    st->reportedWindowTitle = !t.empty() ? t : L"(Başlıksız Pencere)";
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (wParam == TIMER_ENUMWND_ID) {
                refreshOpenWindowsList(*st);
            } else if (wParam == TIMER_AUDIT_ID) {
                runSecurityAudit(*st, false);
            } else if (wParam == TIMER_UNLOCK_ID) {
                KillTimer(hwnd, TIMER_UNLOCK_ID);
                BlockInput(FALSE);
                st->inputLockedByAgent = false;
                appendAgentLog(st->editLog, L"3 saniyelik kilit süresi doldu, kilit açma emri gönderildi.");
            }
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            if (id == IDC_BTN_MODE_GDI) {
                st->mode = CaptureEngineMode::GDI_STANDARD_IAT;
                appendAgentLog(st->editLog, L"Motor değiştirildi: Standart GDI (IAT).");
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (id == IDC_BTN_MODE_DYN) {
                st->mode = CaptureEngineMode::GDI_DYNAMIC_BYPASS;
                appendAgentLog(st->editLog, L"SALDIRI: GetProcAddress ile dinamik GDI yakalama aktif!");
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (id == IDC_BTN_MODE_DXGI) {
                st->mode = CaptureEngineMode::DXGI_DESKTOP_DUPL;
                appendAgentLog(st->editLog, L"Motor değiştirildi: DXGI Hardware Desktop Duplication.");
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (id == IDC_BTN_LOCK_3S) {
                appendAgentLog(st->editLog, L"KOMUT: Öğrenci klavye/faresi kilitleniyor (BlockInput)...");
                BOOL ack = BlockInput(TRUE);
                if (ack) {
                    st->inputLockedByAgent = true;
                    SetTimer(hwnd, TIMER_UNLOCK_ID, 3000, nullptr);
                    appendAgentLog(st->editLog, L"YANIT: BlockInput TRUE döndü (Kilitli veya Kalkan Yuttu!).");
                } else {
                    appendAgentLog(st->editLog, L"HATA: BlockInput reddedildi (Yönetici yetkisi gerekli).");
                }
            } else if (id == IDC_BTN_CURSOR) {
                POINT before{};
                GetCursorPos(&before);
                // DIKKAT: SetCursorPos -> MirageHook kancaliysa engellenir!
                SetCursorPos(before.x + 120, before.y + 80);
                POINT after{};
                GetCursorPos(&after);
                if (after.x == before.x && after.y == before.y) {
                    appendAgentLog(st->editLog, L"ENGEL: İmleç hareket etmedi! Kalkan müdahaleyi yuttu.");
                } else {
                    appendAgentLog(st->editLog, L"BAŞARI: Öğrenci faresi uzaktan kontrol edildi!");
                }
            } else if (id == IDC_BTN_AUDIT_NOW) {
                runSecurityAudit(*st, true);
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (id == IDC_BTN_TITLE_MODE) {
                st->useWmGetText = !st->useWmGetText;
                SetWindowTextW(st->btnTitleMode, st->useWmGetText
                    ? L"Başlık: WM_GETTEXT"
                    : L"Başlık: GetWindowText");
                appendAgentLog(st->editLog, st->useWmGetText
                    ? L"Başlık Okuma Modu: WM_GETTEXT (SendMessageTimeoutW)"
                    : L"Başlık Okuma Modu: GetWindowTextW");
                refreshOpenWindowsList(*st);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_SIZE: {
            if (st && wParam != SIZE_MINIMIZED) {
                layoutAgent(*st, LOWORD(lParam), HIWORD(lParam));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            if (!st) break;
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            paintAgent(*st, hdc, rc.right - rc.left, rc.bottom - rc.top);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            if (st) {
                drawAgentButton(*st, reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
                return TRUE;
            }
            break;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            if (st && (reinterpret_cast<HWND>(lParam) == st->editLog ||
                       reinterpret_cast<HWND>(lParam) == st->listOpenWnds)) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetTextColor(hdc, CLR_TEXT);
                SetBkColor(hdc, CLR_PANEL);
                return reinterpret_cast<LRESULT>(st->brPanel);
            }
            break;
        }
        case WM_DESTROY: {
            KillTimer(hwnd, TIMER_CAPTURE_ID);
            KillTimer(hwnd, TIMER_AUDIT_ID);
            KillTimer(hwnd, TIMER_UNLOCK_ID);
            KillTimer(hwnd, TIMER_ENUMWND_ID);
            BlockInput(FALSE);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (st) {
                st->dxgi.shutdown();
                if (st->brBg)     { DeleteObject(st->brBg);     st->brBg = nullptr; }
                if (st->brPanel)  { DeleteObject(st->brPanel);  st->brPanel = nullptr; }
                if (st->fntTitle) { DeleteObject(st->fntTitle); st->fntTitle = nullptr; }
                if (st->fntSub)   { DeleteObject(st->fntSub);   st->fntSub = nullptr; }
                if (st->fntBtn)   { DeleteObject(st->fntBtn);   st->fntBtn = nullptr; }
                if (st->fntLog)   { DeleteObject(st->fntLog);   st->fntLog = nullptr; }
                st->hwnd = nullptr;
                st->editLog = nullptr;
                st->listOpenWnds = nullptr;
            }
            PostQuitMessage(0);
            return 0;
        }
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    AgentState st{};

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = AgentWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_WARNING);
    wc.lpszClassName = L"JSU_AGGRESSIVE_AGENT_V2";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"NetSupport Tutor Console (DummyAgent v3.1)",
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, 1040, 640,
                                nullptr, nullptr, hInstance, &st);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}