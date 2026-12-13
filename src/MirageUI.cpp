// JSU-MIRAGE v3.1 - Ghost Armor Control Center, Watchdog Injector & Live Window Cloner
//
// Derleme (TDM-GCC / MinGW-w64):
//   g++.exe MirageUI.cpp -o ..\build\MirageUI.exe -std=c++17 -O2 -DUNICODE -D_UNICODE -static -municode -mwindows -lgdi32 -luser32 -lshell32 -ladvapi32 -lcomdlg32 -static-libgcc

#include "MirageShared.hpp"
#include <tlhelp32.h>
#include <shellapi.h>
#include <commdlg.h>
#include <cstring>
#include <cwchar>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

namespace fs = std::filesystem;

constexpr UINT WM_MIRAGE_TRAY         = WM_APP + 10;
constexpr UINT_PTR TIMER_TELEMETRY_ID = 1;
constexpr UINT_PTR TIMER_WATCHDOG_ID  = 2;

constexpr int HOTKEY_ILLUSION_ID = 9101; // Ctrl+Alt+L
constexpr int HOTKEY_STEALTH_ID  = 9102; // Ctrl+Alt+H

constexpr int IDC_BTN_ILLUSION    = 1101;
constexpr int IDC_BTN_INJECT      = 1102;
constexpr int IDC_BTN_GDI         = 1103;
constexpr int IDC_BTN_DXGI        = 1104;
constexpr int IDC_BTN_WIN         = 1105;
constexpr int IDC_BTN_INPUT       = 1106;
constexpr int IDC_BTN_CLONE       = 1107;
constexpr int IDC_BTN_ARMOR       = 1108;
constexpr int IDC_BTN_TRAY        = 1109;

constexpr int IDC_EDIT_TITLE      = 1201;
constexpr int IDC_BTN_SET_TITLE   = 1202;
constexpr int IDC_BTN_PICK_BMP    = 1203;
constexpr int IDC_COMBO_WINDOWS   = 1204;
constexpr int IDC_BTN_REFRESH_WND = 1205;
constexpr int IDC_EDIT_LOG        = 1206;

constexpr int IDM_TRAY_SHOW       = 2101;
constexpr int IDM_TRAY_TOGGLE     = 2102;
constexpr int IDM_TRAY_EXIT       = 2103;

constexpr wchar_t MIRAGE_WND_CLASS[]  = L"JSU_MIRAGE_WND_V3";
constexpr wchar_t MIRAGE_MUTEX_NAME[] = L"Global\\JSU_MIRAGE_V3_SINGLE_INSTANCE";

// mirage.svg Prizma Renk Paleti
constexpr COLORREF CLR_BG         = RGB(11, 14, 20);
constexpr COLORREF CLR_SURFACE    = RGB(20, 25, 34);
constexpr COLORREF CLR_BORDER     = RGB(45, 55, 72);
constexpr COLORREF CLR_TEXT       = RGB(235, 242, 250);
constexpr COLORREF CLR_MUTED      = RGB(136, 148, 166);
constexpr COLORREF CLR_CYAN       = RGB(0, 210, 255);
constexpr COLORREF CLR_CYAN_DN    = RGB(0, 165, 205);
constexpr COLORREF CLR_PURPLE     = RGB(157, 78, 221);
constexpr COLORREF CLR_PURPLE_DN  = RGB(125, 55, 185);
constexpr COLORREF CLR_EMERALD    = RGB(16, 185, 129);
constexpr COLORREF CLR_BTN_SEC    = RGB(28, 35, 48);
constexpr COLORREF CLR_BTN_SEC_DN = RGB(42, 52, 70);

struct MutexGuard {
    HANDLE handle = nullptr;
    bool owned = false;
    ~MutexGuard() {
        if (handle) {
            if (owned) ReleaseMutex(handle);
            CloseHandle(handle);
        }
    }
};

std::wstring toLowerW(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

fs::path getExePath() {
    std::wstring buf(4096, L'\0');
    DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    buf.resize(len);
    return fs::path(buf);
}

fs::path getExeDir() {
    return getExePath().parent_path();
}

void enableDpiAwareness() {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (!hUser32) return;

    using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
    auto pSetDpiCtx = reinterpret_cast<SetDpiCtxFn>(
        GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
    if (pSetDpiCtx) {
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)-4
        if (pSetDpiCtx(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) {
            return;
        }
    }

    using SetDpiAwareFn = BOOL(WINAPI*)();
    auto pSetDpiAware = reinterpret_cast<SetDpiAwareFn>(
        GetProcAddress(hUser32, "SetProcessDPIAware"));
    if (pSetDpiAware) {
        pSetDpiAware();
    }
}

int getWindowDpi(HWND hwnd) {
    if (hwnd) {
        HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
        if (hUser32) {
            using GetDpiForWndFn = UINT(WINAPI*)(HWND);
            auto pGetDpi = reinterpret_cast<GetDpiForWndFn>(
                GetProcAddress(hUser32, "GetDpiForWindow"));
            if (pGetDpi) {
                UINT d = pGetDpi(hwnd);
                if (d >= 96) return static_cast<int>(d);
            }
        }
    }
    HDC hdc = GetDC(hwnd);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSY) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return dpi > 0 ? dpi : 96;
}

bool isRunningAsAdmin() {
    BOOL isAdmin = FALSE;
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
    PSID adminGroup = nullptr;
    if (AllocateAndInitializeSid(&ntAuthority, 2,
                                 SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &adminGroup)) {
        CheckTokenMembership(nullptr, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }
    return isAdmin == TRUE;
}

bool relaunchAsAdmin(PWSTR cmdLine, DWORD& outError) {
    outError = ERROR_SUCCESS;
    std::wstring exeStr = getExePath().wstring();
    if (exeStr.empty()) {
        outError = GetLastError();
        return false;
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exeStr.c_str();
    sei.lpParameters = (cmdLine && cmdLine[0] != L'\0') ? cmdLine : nullptr;
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei)) {
        outError = GetLastError();
        return false;
    }
    return true;
}

bool enableDebugPrivilege(DWORD& outError) {
    outError = ERROR_SUCCESS;
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) {
        outError = GetLastError();
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    LUID luid{};
    if (!LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &luid)) {
        outError = GetLastError();
        CloseHandle(hToken);
        return false;
    }
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    SetLastError(ERROR_SUCCESS);
    BOOL ok = AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    DWORD err = GetLastError();
    CloseHandle(hToken);

    if (!ok || err != ERROR_SUCCESS) {
        outError = err;
        return false;
    }
    return true;
}

void showAndRestoreWindow(HWND hwnd) {
    ShowWindow(hwnd, SW_SHOW);
    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
}

inline void atomicXorFlags(volatile LONG* target, LONG mask) {
    LONG oldVal, newVal;
    do {
        oldVal = *target;
        newVal = oldVal ^ mask;
    } while (InterlockedCompareExchange(target, newVal, oldVal) != oldVal);
}

inline void atomicOrFlags(volatile LONG* target, LONG mask) {
    LONG oldVal, newVal;
    do {
        oldVal = *target;
        newVal = oldVal | mask;
    } while (InterlockedCompareExchange(target, newVal, oldVal) != oldVal);
}

inline void atomicAndFlags(volatile LONG* target, LONG mask) {
    LONG oldVal, newVal;
    do {
        oldVal = *target;
        newVal = oldVal & mask;
    } while (InterlockedCompareExchange(target, newVal, oldVal) != oldVal);
}

// ============================================================================
// mirage.svg Kalkan & Kirilan Prizma Logosunu Native HICON Olarak Uretir
// ============================================================================
HICON createMiragePrismIcon(int size) {
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size;
    bmi.bmiHeader.biHeight = -size;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HDC hdc = CreateCompatibleDC(screenDc);
    HBITMAP hColor = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (screenDc) ReleaseDC(nullptr, screenDc);

    if (!hdc || !hColor || !bits) {
        if (hColor) DeleteObject(hColor);
        if (hdc) DeleteDC(hdc);
        return LoadIconW(nullptr, IDI_SHIELD);
    }

    HGDIOBJ oldBmp = SelectObject(hdc, hColor);
    ZeroMemory(bits, static_cast<size_t>(size) * static_cast<size_t>(size) * 4);

    auto S = [&](int v) { return MulDiv(v, size, 64); };

    POINT leftShield[4] = {
        {S(31), S(8)}, {S(12), S(15)}, {S(16), S(42)}, {S(31), S(56)}
    };
    HBRUSH brBlue   = CreateSolidBrush(RGB(31, 111, 235));
    HBRUSH brCyan   = CreateSolidBrush(RGB(0, 210, 255));
    HBRUSH brPurple = CreateSolidBrush(RGB(157, 78, 221));
    HPEN penCyan    = CreatePen(PS_SOLID, std::max<int>(1, S(2)), RGB(0, 210, 255));
    HPEN penWhite   = CreatePen(PS_SOLID, std::max<int>(2, S(3)), RGB(240, 246, 252));

    HGDIOBJ oldBr  = SelectObject(hdc, brBlue);
    HGDIOBJ oldPen = SelectObject(hdc, penCyan);
    Polygon(hdc, leftShield, 4);

    POINT rightPrismTop[4] = {
        {S(33), S(9)}, {S(52), S(16)}, {S(49), S(32)}, {S(33), S(30)}
    };
    SelectObject(hdc, brCyan);
    Polygon(hdc, rightPrismTop, 4);

    POINT rightPrismBot[4] = {
        {S(33), S(30)}, {S(50), S(34)}, {S(46), S(45)}, {S(33), S(55)}
    };
    SelectObject(hdc, brPurple);
    Polygon(hdc, rightPrismBot, 4);

    SelectObject(hdc, penWhite);
    MoveToEx(hdc, S(21), S(40), nullptr);
    LineTo(hdc, S(21), S(23));
    LineTo(hdc, S(32), S(32));
    LineTo(hdc, S(43), S(23));
    LineTo(hdc, S(43), S(40));

    MoveToEx(hdc, S(32), S(6), nullptr);
    LineTo(hdc, S(32), S(58));

    GdiFlush();

    auto* px = static_cast<uint32_t*>(bits);
    for (int i = 0; i < size * size; ++i) {
        if ((px[i] & 0x00FFFFFFU) != 0) {
            px[i] |= 0xFF000000U;
        }
    }

    HBITMAP hMask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HICON hIcon = CreateIconIndirect(&ii);

    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    SelectObject(hdc, oldBmp);

    if (hMask) DeleteObject(hMask);
    DeleteObject(hColor);
    DeleteObject(brBlue);
    DeleteObject(brCyan);
    DeleteObject(brPurple);
    DeleteObject(penCyan);
    DeleteObject(penWhite);
    DeleteDC(hdc);

    return hIcon ? hIcon : LoadIconW(nullptr, IDI_SHIELD);
}

// ============================================================================
// WOW64 / Enjeksiyon & Tahliye Yardimcilari
// ============================================================================
bool isProcess32Bit(HANDLE hProcess) {
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_INTEL) return true;
    BOOL isWow64 = FALSE;
    if (IsWow64Process(hProcess, &isWow64)) return isWow64 == TRUE;
    return false;
}

HANDLE createModuleSnapshotWithRetry(DWORD flags, DWORD pid) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        HANDLE hSnap = CreateToolhelp32Snapshot(flags, pid);
        if (hSnap != INVALID_HANDLE_VALUE) return hSnap;
        if (GetLastError() != ERROR_BAD_LENGTH) return INVALID_HANDLE_VALUE;
        Sleep(15);
    }
    return INVALID_HANDLE_VALUE;
}

uintptr_t findRemoteModuleBase(DWORD pid, const std::wstring& dllFileNameLower) {
    HANDLE hSnap = createModuleSnapshotWithRetry(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (hSnap == INVALID_HANDLE_VALUE) return 0;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(MODULEENTRY32W);
    uintptr_t base = 0;
    if (Module32FirstW(hSnap, &me)) {
        do {
            if (toLowerW(me.szModule) == dllFileNameLower) {
                base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                break;
            }
        } while (Module32NextW(hSnap, &me));
    }
    CloseHandle(hSnap);
    return base;
}

LPTHREAD_START_ROUTINE resolveRemoteKernel32Proc(HANDLE hProcess, bool targetIs32Bit, const char* procName) {
    constexpr bool hostIs32Bit = (sizeof(void*) == 4);
    if (hostIs32Bit == targetIs32Bit) {
        HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
        return hK32 ? reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(hK32, procName)) : nullptr;
    }

    // 32-bit host, 64-bit hedefe dogrudan WOW64 disi enjeksiyon yapamaz
    if (hostIs32Bit && !targetIs32Bit) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return nullptr;
    }

    DWORD pid = GetProcessId(hProcess);
    HANDLE hSnap = createModuleSnapshotWithRetry(TH32CS_SNAPMODULE32, pid);
    if (hSnap == INVALID_HANDLE_VALUE) return nullptr;

    BYTE* k32Base = nullptr;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(MODULEENTRY32W);
    if (Module32FirstW(hSnap, &me)) {
        do {
            if (toLowerW(me.szModule) == L"kernel32.dll") {
                k32Base = me.modBaseAddr;
                break;
            }
        } while (Module32NextW(hSnap, &me));
    }
    CloseHandle(hSnap);
    if (!k32Base) {
        SetLastError(ERROR_MOD_NOT_FOUND);
        return nullptr;
    }

    IMAGE_DOS_HEADER dos{};
    if (!ReadProcessMemory(hProcess, k32Base, &dos, sizeof(dos), nullptr) || dos.e_magic != IMAGE_DOS_SIGNATURE) {
        return nullptr;
    }

    IMAGE_NT_HEADERS32 nt32{};
    if (!ReadProcessMemory(hProcess, k32Base + dos.e_lfanew, &nt32, sizeof(nt32), nullptr) ||
        nt32.Signature != IMAGE_NT_SIGNATURE) {
        return nullptr;
    }

    DWORD expRva = nt32.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    if (!expRva) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return nullptr;
    }

    IMAGE_EXPORT_DIRECTORY expDir{};
    if (!ReadProcessMemory(hProcess, k32Base + expRva, &expDir, sizeof(expDir), nullptr)) {
        return nullptr;
    }
    if (expDir.NumberOfFunctions == 0 || expDir.NumberOfNames == 0 ||
        expDir.NumberOfFunctions > 65536 || expDir.NumberOfNames > 65536) {
        SetLastError(ERROR_BAD_FORMAT);
        return nullptr;
    }

    std::vector<DWORD> funcRvas(expDir.NumberOfFunctions);
    std::vector<DWORD> nameRvas(expDir.NumberOfNames);
    std::vector<WORD>  ordinals(expDir.NumberOfNames);

    if (!ReadProcessMemory(hProcess, k32Base + expDir.AddressOfFunctions,
                           funcRvas.data(), funcRvas.size() * sizeof(DWORD), nullptr) ||
        !ReadProcessMemory(hProcess, k32Base + expDir.AddressOfNames,
                           nameRvas.data(), nameRvas.size() * sizeof(DWORD), nullptr) ||
        !ReadProcessMemory(hProcess, k32Base + expDir.AddressOfNameOrdinals,
                           ordinals.data(), ordinals.size() * sizeof(WORD), nullptr)) {
        return nullptr;
    }

    char fnName[64]{};
    for (DWORD i = 0; i < expDir.NumberOfNames; ++i) {
        if (ReadProcessMemory(hProcess, k32Base + nameRvas[i], fnName, sizeof(fnName) - 1, nullptr)) {
            fnName[sizeof(fnName) - 1] = '\0';
            if (std::strcmp(fnName, procName) == 0) {
                WORD ord = ordinals[i];
                if (ord < expDir.NumberOfFunctions) {
                    DWORD fnRva = funcRvas[ord];
                    return reinterpret_cast<LPTHREAD_START_ROUTINE>(k32Base + fnRva);
                }
            }
        }
    }
    SetLastError(ERROR_PROC_NOT_FOUND);
    return nullptr;
}

bool injectDllIntoPid(DWORD pid, const fs::path& baseDir, mirage::SharedBridge& bridge,
                      std::unordered_set<DWORD>& injectedPids,
                      std::unordered_map<DWORD, uintptr_t>& injectedModules,
                      std::unordered_map<DWORD, DWORD>& loggedErrors,
                      bool verboseErrors) {
    if (injectedPids.find(pid) != injectedPids.end()) {
        return true; // PEB unlink sonrasi tekrar enjeksiyonu onler
    }

    auto logPidError = [&](const wchar_t* stage, DWORD errCode) {
        auto it = loggedErrors.find(pid);
        if (!verboseErrors && it != loggedErrors.end() && it->second == errCode) {
            return; // Watchdog dongusunde ayni hata icin log spam'ini onle
        }
        loggedErrors[pid] = errCode;
        wchar_t msg[320]{};
        _snwprintf(msg, 319, L"PID %lu | %s basarisiz (GetLastError=%lu)",
                   static_cast<unsigned long>(pid), stage, static_cast<unsigned long>(errCode));
        msg[319] = L'\0';
        bridge.pushLog(L"HATA", msg);
    };

    HANDLE hProc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                               PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                               FALSE, pid);
    if (!hProc) {
        logPidError(L"OpenProcess", GetLastError());
        return false;
    }

    bool target32 = isProcess32Bit(hProc);
    fs::path dllPath = baseDir / (target32 ? L"MirageHook32.dll" : L"MirageHook64.dll");
    std::wstring dllNameLower = toLowerW(dllPath.filename().wstring());

    uintptr_t existingBase = findRemoteModuleBase(pid, dllNameLower);
    if (existingBase != 0) {
        injectedPids.insert(pid);
        injectedModules[pid] = existingBase;
        loggedErrors.erase(pid);
        CloseHandle(hProc);
        return true;
    }

    std::error_code ec;
    if (!fs::exists(dllPath, ec)) {
        auto it = loggedErrors.find(pid);
        if (verboseErrors || it == loggedErrors.end() || it->second != ERROR_FILE_NOT_FOUND) {
            loggedErrors[pid] = ERROR_FILE_NOT_FOUND;
            wchar_t err[320]{};
            _snwprintf(err, 319, L"PID %lu | Eksik DLL dosyasi: %s (GetLastError=%lu)",
                       static_cast<unsigned long>(pid), dllPath.filename().c_str(),
                       static_cast<unsigned long>(ERROR_FILE_NOT_FOUND));
            err[319] = L'\0';
            bridge.pushLog(L"HATA", err);
        }
        CloseHandle(hProc);
        return false;
    }

    LPTHREAD_START_ROUTINE pLoadLib = resolveRemoteKernel32Proc(hProc, target32, "LoadLibraryW");
    if (!pLoadLib) {
        logPidError(L"LoadLibraryW adresi cozulemedi", GetLastError());
        CloseHandle(hProc);
        return false;
    }

    std::wstring fullStr = dllPath.wstring();
    size_t byteLen = (fullStr.size() + 1) * sizeof(wchar_t);

    void* remoteBuf = VirtualAllocEx(hProc, nullptr, byteLen, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteBuf) {
        logPidError(L"VirtualAllocEx", GetLastError());
        CloseHandle(hProc);
        return false;
    }

    if (!WriteProcessMemory(hProc, remoteBuf, fullStr.c_str(), byteLen, nullptr)) {
        logPidError(L"WriteProcessMemory", GetLastError());
        VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return false;
    }

    HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, pLoadLib, remoteBuf, 0, nullptr);
    if (!hThread) {
        logPidError(L"CreateRemoteThread(LoadLibraryW)", GetLastError());
        VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return false;
    }

    DWORD waitRes = WaitForSingleObject(hThread, 4000);
    if (waitRes != WAIT_OBJECT_0) {
        DWORD err = (waitRes == WAIT_TIMEOUT) ? ERROR_TIMEOUT : GetLastError();
        logPidError(L"WaitForSingleObject(LoadLibraryW)", err);
        CloseHandle(hThread);
        // Zaman asiminda uzak thread hala remoteBuf okuyabilecegi icin VirtualFreeEx cagrilmaz
        CloseHandle(hProc);
        return false;
    }

    DWORD exitCode = 0;
    BOOL gotExit = GetExitCodeThread(hThread, &exitCode);
    DWORD exitErr = gotExit ? ERROR_SUCCESS : GetLastError();
    CloseHandle(hThread);
    VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);

    if (!gotExit) {
        logPidError(L"GetExitCodeThread(LoadLibraryW)", exitErr);
        CloseHandle(hProc);
        return false;
    }

    // 64-bit HMODULE alt 32-bitinin teorik olarak 0 olma ihtimaline karsi modulu de dogrula
    uintptr_t loadedBase = findRemoteModuleBase(pid, dllNameLower);
    if (exitCode == 0 && loadedBase == 0) {
        logPidError(L"Uzak LoadLibraryW 0 dondu (DLL yuklenemedi)", ERROR_MOD_NOT_FOUND);
        CloseHandle(hProc);
        return false;
    }

    injectedPids.insert(pid);
    if (loadedBase != 0) {
        injectedModules[pid] = loadedBase;
    } else if (target32 && exitCode != 0) {
        // 32-bit hedefte exitCode tam HMODULE degeridir (PEB unlink edilse bile saklanir)
        injectedModules[pid] = static_cast<uintptr_t>(exitCode);
    }
    loggedErrors.erase(pid);

    wchar_t okMsg[256]{};
    _snwprintf(okMsg, 255, L"PID %lu | %s enjekte edildi.",
               static_cast<unsigned long>(pid), dllPath.filename().c_str());
    okMsg[255] = L'\0';
    bridge.pushLog(L"ENJEKSIYON", okMsg);

    CloseHandle(hProc);
    return true;
}

bool ejectDllFromPid(DWORD pid, uintptr_t cachedBase, const fs::path& baseDir, mirage::SharedBridge& bridge) {
    HANDLE hProc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                               PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                               FALSE, pid);
    if (!hProc) {
        DWORD err = GetLastError();
        if (err == ERROR_INVALID_PARAMETER) return true; // Surec zaten kapanmis
        wchar_t msg[256]{};
        _snwprintf(msg, 255, L"PID %lu | Tahliye OpenProcess basarisiz (GetLastError=%lu)",
                   static_cast<unsigned long>(pid), static_cast<unsigned long>(err));
        msg[255] = L'\0';
        bridge.pushLog(L"TAHLIYE", msg);
        return false;
    }

    DWORD procExit = 0;
    if (GetExitCodeProcess(hProc, &procExit) && procExit != STILL_ACTIVE) {
        CloseHandle(hProc);
        return true;
    }

    bool target32 = isProcess32Bit(hProc);
    fs::path dllPath = baseDir / (target32 ? L"MirageHook32.dll" : L"MirageHook64.dll");
    std::wstring dllNameLower = toLowerW(dllPath.filename().wstring());

    uintptr_t modBase = findRemoteModuleBase(pid, dllNameLower);
    if (modBase == 0) {
        modBase = cachedBase;
    }
    if (modBase == 0) {
        wchar_t msg[256]{};
        _snwprintf(msg, 255, L"PID %lu | Tahliye atlandi: modul tabani bulunamadi (PEB unlink / zaten yok).",
                   static_cast<unsigned long>(pid));
        msg[255] = L'\0';
        bridge.pushLog(L"TAHLIYE", msg);
        CloseHandle(hProc);
        return false;
    }

    LPTHREAD_START_ROUTINE pFreeLib = resolveRemoteKernel32Proc(hProc, target32, "FreeLibrary");
    if (!pFreeLib) {
        DWORD err = GetLastError();
        wchar_t msg[256]{};
        _snwprintf(msg, 255, L"PID %lu | FreeLibrary adresi cozulemedi (GetLastError=%lu)",
                   static_cast<unsigned long>(pid), static_cast<unsigned long>(err));
        msg[255] = L'\0';
        bridge.pushLog(L"TAHLIYE", msg);
        CloseHandle(hProc);
        return false;
    }

    HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, pFreeLib,
                                        reinterpret_cast<LPVOID>(modBase), 0, nullptr);
    if (!hThread) {
        DWORD err = GetLastError();
        wchar_t msg[256]{};
        _snwprintf(msg, 255, L"PID %lu | CreateRemoteThread(FreeLibrary) basarisiz (GetLastError=%lu)",
                   static_cast<unsigned long>(pid), static_cast<unsigned long>(err));
        msg[255] = L'\0';
        bridge.pushLog(L"TAHLIYE", msg);
        CloseHandle(hProc);
        return false;
    }

    DWORD waitRes = WaitForSingleObject(hThread, 3000);
    DWORD exitCode = 0;
    bool ok = false;
    if (waitRes == WAIT_OBJECT_0 && GetExitCodeThread(hThread, &exitCode) && exitCode != 0) {
        ok = true;
    } else {
        DWORD err = (waitRes == WAIT_TIMEOUT) ? ERROR_TIMEOUT : GetLastError();
        wchar_t msg[256]{};
        _snwprintf(msg, 255, L"PID %lu | Uzak FreeLibrary basarisiz (wait=%lu, exit=%lu, err=%lu)",
                   static_cast<unsigned long>(pid), static_cast<unsigned long>(waitRes),
                   static_cast<unsigned long>(exitCode), static_cast<unsigned long>(err));
        msg[255] = L'\0';
        bridge.pushLog(L"TAHLIYE", msg);
    }

    CloseHandle(hThread);
    CloseHandle(hProc);
    return ok;
}

void enableDarkTitleBar(HWND hwnd) {
    HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
    if (!hDwm) return;
    using DwmSetAttrFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = reinterpret_cast<DwmSetAttrFn>(GetProcAddress(hDwm, "DwmSetWindowAttribute"));
    if (fn) {
        BOOL dark = TRUE;
        if (FAILED(fn(hwnd, 20, &dark, sizeof(dark)))) {
            fn(hwnd, 19, &dark, sizeof(dark));
        }
    }
    FreeLibrary(hDwm);
}

// ============================================================================
// GUI Durumu ve Kontroller
// ============================================================================
struct WindowChoice {
    HWND hwnd;
    std::wstring title;
};

struct MirageGui {
    HWND hwnd          = nullptr;
    HWND btnIllusion   = nullptr;
    HWND btnInject     = nullptr;
    HWND btnGdi        = nullptr;
    HWND btnDxgi       = nullptr;
    HWND btnWin        = nullptr;
    HWND btnInput      = nullptr;
    HWND btnClone      = nullptr;
    HWND btnArmor      = nullptr;
    HWND btnTray       = nullptr;

    HWND editTitle     = nullptr;
    HWND btnSetTitle   = nullptr;
    HWND btnPickBmp    = nullptr;
    HWND comboWindows  = nullptr;
    HWND btnRefreshWnd = nullptr;
    HWND editLog       = nullptr;

    HBRUSH brBg      = nullptr;
    HBRUSH brSurface = nullptr;
    HFONT fntTitle   = nullptr;
    HFONT fntSub     = nullptr;
    HFONT fntBtnMain = nullptr;
    HFONT fntBtnSm   = nullptr;
    HFONT fntStat    = nullptr;
    HFONT fntLog     = nullptr;
    HICON hAppIcon   = nullptr;

    NOTIFYICONDATAW nid{};
    bool trayAdded = false;
    int dpi = 96;

    fs::path baseDir;
    mirage::SharedBridge bridge;
    LONG lastSeenLogSeq = 0;
    std::vector<WindowChoice> openWindows;
    std::unordered_set<DWORD> injectedPids;
    std::unordered_map<DWORD, uintptr_t> injectedModules;
    std::unordered_map<DWORD, DWORD> loggedErrors;

    std::unordered_set<std::wstring> targetExes = {
L"client32.exe", L"runplugin.exe",
        L"veyon-worker.exe", L"veyon-server.exe",
        L"student.exe", L"tvnserver.exe", L"winvnc.exe",
        L"dummyagent.exe", L"dummyagent32.exe",
        L"deskio-student.exe", L"deskio-teacher.exe",
        L"deskio-agent.exe", L"deskio-service.exe"
    };

    int S(int px) const { return MulDiv(px, dpi, 96); }
};

void destroyFonts(MirageGui& ui) {
    if (ui.fntTitle)   { DeleteObject(ui.fntTitle);   ui.fntTitle   = nullptr; }
    if (ui.fntSub)     { DeleteObject(ui.fntSub);     ui.fntSub     = nullptr; }
    if (ui.fntBtnMain) { DeleteObject(ui.fntBtnMain); ui.fntBtnMain = nullptr; }
    if (ui.fntBtnSm)   { DeleteObject(ui.fntBtnSm);   ui.fntBtnSm   = nullptr; }
    if (ui.fntStat)    { DeleteObject(ui.fntStat);    ui.fntStat    = nullptr; }
    if (ui.fntLog)     { DeleteObject(ui.fntLog);     ui.fntLog     = nullptr; }
}

void createFontsForDpi(MirageGui& ui) {
    destroyFonts(ui);
    ui.fntTitle   = CreateFontW(-ui.S(20), 0, 0, 0, FW_BOLD,     FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntSub     = CreateFontW(-ui.S(11), 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntBtnMain = CreateFontW(-ui.S(14), 0, 0, 0, FW_BOLD,     FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntBtnSm   = CreateFontW(-ui.S(11), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntStat    = CreateFontW(-ui.S(19), 0, 0, 0, FW_BOLD,     FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntLog     = CreateFontW(-ui.S(12), 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

    if (ui.editTitle)    SendMessageW(ui.editTitle,    WM_SETFONT, reinterpret_cast<WPARAM>(ui.fntBtnSm), TRUE);
    if (ui.comboWindows) SendMessageW(ui.comboWindows, WM_SETFONT, reinterpret_cast<WPARAM>(ui.fntBtnSm), TRUE);
    if (ui.editLog)      SendMessageW(ui.editLog,      WM_SETFONT, reinterpret_cast<WPARAM>(ui.fntLog),   TRUE);
}

BOOL CALLBACK EnumOpenWindowsProc(HWND hWnd, LPARAM lParam) {
    auto* ui = reinterpret_cast<MirageGui*>(lParam);
    if (!IsWindowVisible(hWnd) || hWnd == ui->hwnd) return TRUE;

    int len = GetWindowTextLengthW(hWnd);
    if (len <= 0) return TRUE;

    std::wstring title(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(hWnd, title.data(), len + 1);
    title.resize(wcslen(title.c_str()));

    if (title == L"Program Manager" || title.find(L"DummyAgent") != std::wstring::npos ||
        title.find(L"NetSupport Tutor") != std::wstring::npos) {
        return TRUE;
    }

    ui->openWindows.push_back({hWnd, title});
    return TRUE;
}

void refreshWindowCombo(MirageGui& ui) {
    ui.openWindows.clear();
    SendMessageW(ui.comboWindows, CB_RESETCONTENT, 0, 0);
    SendMessageW(ui.comboWindows, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(L"[Klon Kapali - Varsayilan/BMP Ekran]"));

    EnumWindows(EnumOpenWindowsProc, reinterpret_cast<LPARAM>(&ui));

    const auto* shm = ui.bridge.data();
    uint64_t activeClone = shm ? shm->cloneTargetHwnd : 0;
    int selectedIdx = 0;

    for (size_t i = 0; i < ui.openWindows.size(); ++i) {
        const auto& item = ui.openWindows[i];
        SendMessageW(ui.comboWindows, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.title.c_str()));
        if (activeClone != 0 && static_cast<uint64_t>(reinterpret_cast<uintptr_t>(item.hwnd)) == activeClone) {
            selectedIdx = static_cast<int>(i + 1);
        }
    }
    SendMessageW(ui.comboWindows, CB_SETCURSEL, static_cast<WPARAM>(selectedIdx), 0);
}

void appendLog(HWND edit, const std::wstring& line) {
    int len = GetWindowTextLengthW(edit);
    if (len > 150000) {
        SendMessageW(edit, EM_SETSEL, 0, 75000);
        SendMessageW(edit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
        len = GetWindowTextLengthW(edit);
    }
    std::wstring txt = line + L"\r\n";
    SendMessageW(edit, EM_SETSEL, static_cast<WPARAM>(len), static_cast<LPARAM>(len));
    SendMessageW(edit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(txt.c_str()));
    SendMessageW(edit, EM_SCROLLCARET, 0, 0);
}

void scanAndInjectTargets(MirageGui& ui, bool silentIfEmpty) {
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) {
        if (!silentIfEmpty) {
            wchar_t msg[192]{};
            _snwprintf(msg, 191, L"Surec taramasi basarisiz (GetLastError=%lu)",
                       static_cast<unsigned long>(GetLastError()));
            msg[191] = L'\0';
            ui.bridge.pushLog(L"HATA", msg);
        }
        return;
    }

    DWORD selfPid = GetCurrentProcessId();
    std::unordered_set<DWORD> aliveTargets;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(PROCESSENTRY32W);
    size_t newlyInjected = 0;

    if (Process32FirstW(hSnap, &pe)) {
        do {
            if (pe.th32ProcessID == selfPid) continue;
            std::wstring exe = toLowerW(pe.szExeFile);
            if (ui.targetExes.find(exe) != ui.targetExes.end()) {
                aliveTargets.insert(pe.th32ProcessID);
                bool wasKnown = (ui.injectedPids.find(pe.th32ProcessID) != ui.injectedPids.end());
                if (injectDllIntoPid(pe.th32ProcessID, ui.baseDir, ui.bridge,
                                     ui.injectedPids, ui.injectedModules, ui.loggedErrors,
                                     !silentIfEmpty) && !wasKnown) {
                    ++newlyInjected;
                }
            }
        } while (Process32NextW(hSnap, &pe));
    }
    CloseHandle(hSnap);

    // Kapanan eski surec PID'lerini temizle
    for (auto it = ui.injectedPids.begin(); it != ui.injectedPids.end(); ) {
        if (aliveTargets.find(*it) == aliveTargets.end()) {
            ui.injectedModules.erase(*it);
            ui.loggedErrors.erase(*it);
            it = ui.injectedPids.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = ui.loggedErrors.begin(); it != ui.loggedErrors.end(); ) {
        if (aliveTargets.find(it->first) == aliveTargets.end()) {
            it = ui.loggedErrors.erase(it);
        } else {
            ++it;
        }
    }

    if (!silentIfEmpty && aliveTargets.empty() && newlyInjected == 0) {
        ui.bridge.pushLog(L"TARAMA", L"Aktif hedef ajan sureci bulunamadi (Watchdog beklemede).");
    }
}

void ejectAllInjectedDlls(MirageGui& ui) {
    std::unordered_set<DWORD> pidsToEject = ui.injectedPids;

    // Onceki oturumdan kalan canli hedef sureclerdeki yuklu DLL'leri de tespit et
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap != INVALID_HANDLE_VALUE) {
        DWORD selfPid = GetCurrentProcessId();
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(PROCESSENTRY32W);
        if (Process32FirstW(hSnap, &pe)) {
            do {
                if (pe.th32ProcessID == selfPid) continue;
                std::wstring exe = toLowerW(pe.szExeFile);
                if (ui.targetExes.find(exe) != ui.targetExes.end()) {
                    if (findRemoteModuleBase(pe.th32ProcessID, L"miragehook32.dll") != 0 ||
                        findRemoteModuleBase(pe.th32ProcessID, L"miragehook64.dll") != 0) {
                        pidsToEject.insert(pe.th32ProcessID);
                    }
                }
            } while (Process32NextW(hSnap, &pe));
        }
        CloseHandle(hSnap);
    }

    for (DWORD pid : pidsToEject) {
        uintptr_t cachedBase = 0;
        auto it = ui.injectedModules.find(pid);
        if (it != ui.injectedModules.end()) {
            cachedBase = it->second;
        }
        ejectDllFromPid(pid, cachedBase, ui.baseDir, ui.bridge);
    }

    ui.injectedPids.clear();
    ui.injectedModules.clear();
    ui.loggedErrors.clear();
}

void drawRoundedBox(HDC hdc, const RECT& rc, int rad, COLORREF fill, COLORREF border) {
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

void drawButton(const MirageGui& ui, const DRAWITEMSTRUCT* dis) {
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;

    auto* shm = ui.bridge.data();
    LONG flags = shm ? shm->activeFlags : 0;

    COLORREF fill = CLR_BTN_SEC;
    COLORREF border = CLR_BORDER;
    COLORREF txtClr = CLR_TEXT;
    HFONT font = ui.fntBtnSm;
    int rad = ui.S(8);

    auto styleToggle = [&](uint32_t bit, COLORREF activeClr = CLR_CYAN) {
        bool on = (flags & bit) != 0;
        border = on ? activeClr : CLR_BORDER;
        txtClr = on ? activeClr : CLR_MUTED;
    };

    if (dis->CtlID == IDC_BTN_ILLUSION) {
        font = ui.fntBtnMain;
        rad = ui.S(12);
        bool active = (flags & mirage::FLAG_ILLUSION_ACTIVE) != 0;
        if (active) {
            fill = pressed ? CLR_PURPLE_DN : CLR_PURPLE;
            border = CLR_CYAN;
        } else {
            fill = pressed ? CLR_CYAN_DN : CLR_CYAN;
            border = fill;
            txtClr = RGB(11, 14, 20);
        }
    } else if (dis->CtlID == IDC_BTN_GDI) {
        styleToggle(mirage::FLAG_SPOOF_GDI);
    } else if (dis->CtlID == IDC_BTN_DXGI) {
        styleToggle(mirage::FLAG_SPOOF_DXGI);
    } else if (dis->CtlID == IDC_BTN_WIN) {
        styleToggle(mirage::FLAG_SPOOF_WINDOW);
    } else if (dis->CtlID == IDC_BTN_INPUT) {
        styleToggle(mirage::FLAG_SHIELD_INPUT);
    } else if (dis->CtlID == IDC_BTN_CLONE) {
        styleToggle(mirage::FLAG_LIVE_CLONE);
    } else if (dis->CtlID == IDC_BTN_ARMOR) {
        styleToggle(mirage::FLAG_STEALTH_CLOAK, CLR_EMERALD);
    } else if (pressed) {
        fill = CLR_BTN_SEC_DN;
    }

    FillRect(hdc, &rc, ui.brBg);
    drawRoundedBox(hdc, rc, rad, fill, border);

    wchar_t text[128]{};
    GetWindowTextW(dis->hwndItem, text, 128);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, txtClr);
    HGDIOBJ oldFont = SelectObject(hdc, font);
    DrawTextW(hdc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldFont);
}

void layoutGui(MirageGui& ui, int w, int h) {
    int pad = ui.S(18);
    int innerW = std::max<int>(ui.S(380), w - pad * 2);

    int mainBtnY = ui.S(80);
    int mainBtnH = ui.S(46);
    MoveWindow(ui.btnIllusion, pad, mainBtnY, innerW, mainBtnH, TRUE);

    // 8 Modul Salteri yan yana
    int modY = mainBtnY + mainBtnH + ui.S(74);
    int modH = ui.S(30);
    int gap = ui.S(5);
    int btnW = (innerW - gap * 7) / 8;

    HWND modBtns[8] = {
        ui.btnInject, ui.btnGdi, ui.btnDxgi, ui.btnWin, ui.btnInput, ui.btnClone, ui.btnArmor, ui.btnTray
    };
    for (int i = 0; i < 8; ++i) {
        int x = pad + i * (btnW + gap);
        int curW = (i == 7) ? (innerW - i * (btnW + gap)) : btnW;
        MoveWindow(modBtns[i], x, modY, curW, modH, TRUE);
    }

    int row1Y = modY + modH + ui.S(10);
    int rowH = ui.S(26);
    int bmpBtnW = ui.S(105);
    int setBtnW = ui.S(95);
    int editW = innerW - bmpBtnW - setBtnW - gap * 2;

    MoveWindow(ui.editTitle,   pad,                            row1Y, editW,   rowH, TRUE);
    MoveWindow(ui.btnSetTitle, pad + editW + gap,              row1Y, setBtnW, rowH, TRUE);
    MoveWindow(ui.btnPickBmp,  pad + editW + setBtnW + gap * 2, row1Y, bmpBtnW, rowH, TRUE);

    int row2Y = row1Y + rowH + ui.S(8);
    int refBtnW = ui.S(105);
    int comboW = innerW - refBtnW - gap;
    MoveWindow(ui.comboWindows,  pad,                row2Y, comboW,  ui.S(180), TRUE);
    MoveWindow(ui.btnRefreshWnd, pad + comboW + gap, row2Y, refBtnW, rowH,      TRUE);

    int logY = row2Y + rowH + ui.S(24);
    int logH = std::max<int>(ui.S(100), h - logY - pad);
    MoveWindow(ui.editLog, pad, logY, innerW, logH, TRUE);
}

void paintGui(MirageGui& ui, HDC targetDc, int w, int h) {
    if (w <= 0 || h <= 0) return;

    HDC hdc = CreateCompatibleDC(targetDc);
    HBITMAP hBmp = CreateCompatibleBitmap(targetDc, w, h);
    HGDIOBJ oldBmp = SelectObject(hdc, hBmp);

    RECT full{0, 0, w, h};
    FillRect(hdc, &full, ui.brBg);

    int pad = ui.S(18);
    int innerW = w - pad * 2;
    SetBkMode(hdc, TRANSPARENT);

    if (ui.hAppIcon) {
        DrawIconEx(hdc, pad, ui.S(16), ui.hAppIcon, ui.S(42), ui.S(42), 0, nullptr, DI_NORMAL);
    }

    int textLeft = pad + ui.S(50);
    HGDIOBJ oldFont = SelectObject(hdc, ui.fntTitle);
    SetTextColor(hdc, CLR_TEXT);
    RECT rcTitle{textLeft, ui.S(14), textLeft + ui.S(420), ui.S(42)};
    DrawTextW(hdc, L"JSU-MIRAGE v3.1 | GHOST ARMOR", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(hdc, ui.fntSub);
    SetTextColor(hdc, CLR_MUTED);
    RECT rcSub{textLeft, ui.S(42), textLeft + ui.S(490), ui.S(62)};
    DrawTextW(hdc, L"Inline Trampoline + PEB Unlink + NT Process Cloak | Ctrl+Alt+L / H", -1, &rcSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    const auto* shm = ui.bridge.data();
    bool illusionOn = shm && ((shm->activeFlags & mirage::FLAG_ILLUSION_ACTIVE) != 0);

    COLORREF badgeClr = illusionOn ? CLR_EMERALD : CLR_CYAN;
    const wchar_t* badgeTxt = illusionOn ? L"GHOST ARMOR AKTIF" : L"HAZIR / GERCEK";

    RECT rcBadge{w - pad - ui.S(160), ui.S(20), w - pad, ui.S(48)};
    drawRoundedBox(hdc, rcBadge, ui.S(12), CLR_SURFACE, badgeClr);
    SelectObject(hdc, ui.fntBtnSm);
    SetTextColor(hdc, badgeClr);
    DrawTextW(hdc, badgeTxt, -1, &rcBadge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    int cardY = ui.S(136);
    int cardH = ui.S(54);
    int gap = ui.S(8);
    int cardW = (innerW - gap * 3) / 4;

    LONG totalFrames   = shm ? (shm->gdiSpoofedFrames + shm->dxgiSpoofedFrames) : 0;
    LONG shieldedTotal = shm ? (shm->maskedWindowQueries + shm->absorbedCommands) : 0;
    struct StatCard { const wchar_t* lbl; std::wstring val; COLORREF clr; };
    StatCard cards[4] = {
        { L"Kancali Ajan",     std::to_wstring(shm ? shm->attachedPids : 0), CLR_CYAN },
        { L"Sahte Kare (All)", std::to_wstring(totalFrames),                  CLR_PURPLE },
        { L"Maske / Kalkan",   std::to_wstring(shieldedTotal),                CLR_TEXT },
        { L"Hayalet Engeli",   std::to_wstring(shm ? shm->cloakedScans : 0), CLR_EMERALD }
    };

    for (int i = 0; i < 4; ++i) {
        RECT rcCard{pad + i * (cardW + gap), cardY, pad + i * (cardW + gap) + cardW, cardY + cardH};
        if (i == 3) rcCard.right = pad + innerW;
        drawRoundedBox(hdc, rcCard, ui.S(10), CLR_SURFACE, CLR_BORDER);

        RECT rcVal{rcCard.left + ui.S(10), rcCard.top + ui.S(4), rcCard.right - ui.S(10), rcCard.top + ui.S(31)};
        SelectObject(hdc, ui.fntStat);
        SetTextColor(hdc, cards[i].clr);
        DrawTextW(hdc, cards[i].val.c_str(), -1, &rcVal, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        RECT rcLbl{rcCard.left + ui.S(10), rcCard.top + ui.S(31), rcCard.right - ui.S(10), rcCard.bottom - ui.S(4)};
        SelectObject(hdc, ui.fntSub);
        SetTextColor(hdc, CLR_MUTED);
        DrawTextW(hdc, cards[i].lbl, -1, &rcLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    SelectObject(hdc, ui.fntSub);
    SetTextColor(hdc, CLR_MUTED);
    RECT rcLogLbl{pad, ui.S(312), pad + ui.S(410), ui.S(330)};
    DrawTextW(hdc, L"CANLI CEKIRDEK TELEMETRISI (Inline Trampoline + PEB IPC v3)", -1, &rcLogLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    BitBlt(targetDc, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
    SelectObject(hdc, oldFont);
    SelectObject(hdc, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(hdc);
}

void syncButtonsWithFlags(MirageGui& ui) {
    auto* shm = ui.bridge.data();
    LONG f = shm ? shm->activeFlags : 0;
    bool active = (f & mirage::FLAG_ILLUSION_ACTIVE) != 0;

    SetWindowTextW(ui.btnIllusion, active
        ? L"GHOST ARMOR AKTIF (GERCEK EKRANA DONMEK ICIN TIKLA)"
        : L"MIRAGE YANILSAMASINI BASLAT (GHOST ARMOR MODU)");
    SetWindowTextW(ui.btnGdi,   (f & mirage::FLAG_SPOOF_GDI)     ? L"GDI: ON"    : L"GDI: OFF");
    SetWindowTextW(ui.btnDxgi,  (f & mirage::FLAG_SPOOF_DXGI)    ? L"DXGI: ON"   : L"DXGI: OFF");
    SetWindowTextW(ui.btnWin,   (f & mirage::FLAG_SPOOF_WINDOW)  ? L"Baslik: ON" : L"Baslik: OFF");
    SetWindowTextW(ui.btnInput, (f & mirage::FLAG_SHIELD_INPUT)  ? L"Kalkan: ON" : L"Kalkan: OFF");
    SetWindowTextW(ui.btnClone, (f & mirage::FLAG_LIVE_CLONE)    ? L"Klon: ON"   : L"Klon: OFF");
    SetWindowTextW(ui.btnArmor, (f & mirage::FLAG_STEALTH_CLOAK) ? L"Zirh: ON"   : L"Zirh: OFF");
    InvalidateRect(ui.hwnd, nullptr, FALSE);
}

void pollSharedLogs(MirageGui& ui) {
    auto* shm = ui.bridge.data();
    if (!shm) return;

    LONG latest = shm->logWriteIndex;
    if (latest > ui.lastSeenLogSeq) {
        LONG start = std::max<LONG>(ui.lastSeenLogSeq, latest - static_cast<LONG>(mirage::LOG_RING_CAPACITY));
        for (LONG s = start; s < latest; ++s) {
            uint32_t slot = static_cast<uint32_t>(s) % mirage::LOG_RING_CAPACITY;
            if (shm->logRing[slot].seq == static_cast<uint32_t>(s + 1)) {
                appendLog(ui.editLog, shm->logRing[slot].text);
            }
        }
        ui.lastSeenLogSeq = latest;
    }

    RECT clientRc{};
    GetClientRect(ui.hwnd, &clientRc);
    RECT rcStats{0, ui.S(132), clientRc.right, ui.S(195)};
    InvalidateRect(ui.hwnd, &rcStats, FALSE);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* ui = reinterpret_cast<MirageGui*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    auto ctlId = [](int id) -> HMENU {
        return reinterpret_cast<HMENU>(static_cast<intptr_t>(id));
    };

    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_CREATE: {
            if (!ui) return -1;
            ui->hwnd = hwnd;
            ui->dpi = getWindowDpi(hwnd);

            enableDarkTitleBar(hwnd);
            if (!RegisterHotKey(hwnd, HOTKEY_ILLUSION_ID, MOD_CONTROL | MOD_ALT, 'L')) {
                ui->bridge.pushLog(L"UYARI", L"Ctrl+Alt+L kisayolu baska bir uygulama tarafindan kullaniliyor.");
            }
            if (!RegisterHotKey(hwnd, HOTKEY_STEALTH_ID, MOD_CONTROL | MOD_ALT, 'H')) {
                ui->bridge.pushLog(L"UYARI", L"Ctrl+Alt+H kisayolu baska bir uygulama tarafindan kullaniliyor.");
            }

            ui->brBg      = CreateSolidBrush(CLR_BG);
            ui->brSurface = CreateSolidBrush(CLR_SURFACE);

            ui->btnIllusion = CreateWindowExW(0, L"BUTTON", L"MIRAGE YANILSAMASINI BASLAT (GHOST ARMOR MODU)",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 40, hwnd, ctlId(IDC_BTN_ILLUSION), nullptr, nullptr);
            ui->btnInject   = CreateWindowExW(0, L"BUTTON", L"Kancala",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 30, hwnd, ctlId(IDC_BTN_INJECT), nullptr, nullptr);
            ui->btnGdi      = CreateWindowExW(0, L"BUTTON", L"GDI: ON",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 30, hwnd, ctlId(IDC_BTN_GDI), nullptr, nullptr);
            ui->btnDxgi     = CreateWindowExW(0, L"BUTTON", L"DXGI: ON",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 30, hwnd, ctlId(IDC_BTN_DXGI), nullptr, nullptr);
            ui->btnWin      = CreateWindowExW(0, L"BUTTON", L"Baslik: ON",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 30, hwnd, ctlId(IDC_BTN_WIN), nullptr, nullptr);
            ui->btnInput    = CreateWindowExW(0, L"BUTTON", L"Kalkan: ON",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 30, hwnd, ctlId(IDC_BTN_INPUT), nullptr, nullptr);
            ui->btnClone    = CreateWindowExW(0, L"BUTTON", L"Klon: OFF",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 30, hwnd, ctlId(IDC_BTN_CLONE), nullptr, nullptr);
            ui->btnArmor    = CreateWindowExW(0, L"BUTTON", L"Zirh: ON",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 30, hwnd, ctlId(IDC_BTN_ARMOR), nullptr, nullptr);
            ui->btnTray     = CreateWindowExW(0, L"BUTTON", L"Tepsi",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 30, hwnd, ctlId(IDC_BTN_TRAY), nullptr, nullptr);

            const wchar_t* defaultTitle = L"Visual Studio Code - Ders_Notlari.cpp";
            auto* shm = ui->bridge.data();
            if (shm && shm->fakeWindowTitle[0] != L'\0') {
                defaultTitle = shm->fakeWindowTitle;
            } else if (shm) {
                mirage::safeCopyW(shm->fakeWindowTitle, 128, defaultTitle);
            }

            ui->editTitle   = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", defaultTitle,
                                              WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                              0, 0, 100, 26, hwnd, ctlId(IDC_EDIT_TITLE), nullptr, nullptr);
            ui->btnSetTitle = CreateWindowExW(0, L"BUTTON", L"Baslik Yaz",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 26, hwnd, ctlId(IDC_BTN_SET_TITLE), nullptr, nullptr);
            ui->btnPickBmp  = CreateWindowExW(0, L"BUTTON", L"BMP Sec...",
                                              WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                              0, 0, 100, 26, hwnd, ctlId(IDC_BTN_PICK_BMP), nullptr, nullptr);

            ui->comboWindows = CreateWindowExW(0, L"COMBOBOX", L"",
                                               WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                               0, 0, 100, 160, hwnd, ctlId(IDC_COMBO_WINDOWS), nullptr, nullptr);
            ui->btnRefreshWnd = CreateWindowExW(0, L"BUTTON", L"Pencere Yenile",
                                                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                                0, 0, 100, 26, hwnd, ctlId(IDC_BTN_REFRESH_WND), nullptr, nullptr);

            ui->editLog = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                          WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                                          0, 0, 100, 100, hwnd, ctlId(IDC_EDIT_LOG), nullptr, nullptr);

            createFontsForDpi(*ui);
            refreshWindowCombo(*ui);

            ZeroMemory(&ui->nid, sizeof(ui->nid));
            ui->nid.cbSize = sizeof(NOTIFYICONDATAW);
            ui->nid.hWnd = hwnd;
            ui->nid.uID = 1;
            ui->nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
            ui->nid.uCallbackMessage = WM_MIRAGE_TRAY;
            ui->nid.hIcon = ui->hAppIcon;
            mirage::safeCopyW(ui->nid.szTip, 128, L"JSU-MIRAGE v3.1");
            ui->trayAdded = (Shell_NotifyIconW(NIM_ADD, &ui->nid) == TRUE);

            SetTimer(hwnd, TIMER_TELEMETRY_ID, 250, nullptr);
            SetTimer(hwnd, TIMER_WATCHDOG_ID,  800, nullptr);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            layoutGui(*ui, rc.right - rc.left, rc.bottom - rc.top);

            // Paylasilan bellekteki mevcut bayraklari buton metinleriyle esle
            syncButtonsWithFlags(*ui);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            if (ui) {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
                mmi->ptMinTrackSize.x = ui->S(620);
                mmi->ptMinTrackSize.y = ui->S(480);
                return 0;
            }
            break;
        }
        case WM_DPICHANGED: {
            if (ui) {
                ui->dpi = HIWORD(wParam);
                createFontsForDpi(*ui);
                const auto* suggested = reinterpret_cast<const RECT*>(lParam);
                if (suggested) {
                    SetWindowPos(hwnd, nullptr,
                                 suggested->left, suggested->top,
                                 suggested->right - suggested->left,
                                 suggested->bottom - suggested->top,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                RECT rc{};
                GetClientRect(hwnd, &rc);
                layoutGui(*ui, rc.right - rc.left, rc.bottom - rc.top);
                InvalidateRect(hwnd, nullptr, TRUE);
                return 0;
            }
            break;
        }
        case WM_TIMER: {
            if (!ui) return 0;
            if (wParam == TIMER_TELEMETRY_ID) {
                pollSharedLogs(*ui);
            } else if (wParam == TIMER_WATCHDOG_ID) {
                auto* shm = ui->bridge.data();
                if (shm && (shm->activeFlags & mirage::FLAG_ILLUSION_ACTIVE) != 0) {
                    scanAndInjectTargets(*ui, true);
                }
            }
            return 0;
        }
        case WM_HOTKEY: {
            if (!ui) return 0;
            if (wParam == HOTKEY_ILLUSION_ID) {
                SendMessageW(hwnd, WM_COMMAND, IDC_BTN_ILLUSION, 0);
            } else if (wParam == HOTKEY_STEALTH_ID) {
                if (IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
                    ShowWindow(hwnd, SW_HIDE);
                } else {
                    showAndRestoreWindow(hwnd);
                }
            }
            return 0;
        }
        case WM_COMMAND: {
            if (!ui) break;
            auto* shm = ui->bridge.data();
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);

            auto toggleBit = [&](uint32_t bit) {
                if (!shm) return;
                atomicXorFlags(&shm->activeFlags, static_cast<LONG>(bit));
                syncButtonsWithFlags(*ui);
            };

            if (id == IDC_BTN_ILLUSION || id == IDM_TRAY_TOGGLE) {
                scanAndInjectTargets(*ui, false);
                toggleBit(mirage::FLAG_ILLUSION_ACTIVE);
                bool nowOn = shm && ((shm->activeFlags & mirage::FLAG_ILLUSION_ACTIVE) != 0);
                ui->bridge.pushLog(L"DURUM", nowOn
                    ? L"Ghost Armor devrede! Inline Trampoline + PEB Unlink + NT Cloak aktif."
                    : L"Ghost Armor durduruldu. Gercek ekran gorunuyor.");
            } else if (id == IDC_BTN_INJECT) {
                scanAndInjectTargets(*ui, false);
            } else if (id == IDC_BTN_GDI) {
                toggleBit(mirage::FLAG_SPOOF_GDI);
            } else if (id == IDC_BTN_DXGI) {
                toggleBit(mirage::FLAG_SPOOF_DXGI);
            } else if (id == IDC_BTN_WIN) {
                toggleBit(mirage::FLAG_SPOOF_WINDOW);
            } else if (id == IDC_BTN_INPUT) {
                toggleBit(mirage::FLAG_SHIELD_INPUT);
            } else if (id == IDC_BTN_CLONE) {
                toggleBit(mirage::FLAG_LIVE_CLONE);
            } else if (id == IDC_BTN_ARMOR) {
                toggleBit(mirage::FLAG_STEALTH_CLOAK);
            } else if (id == IDC_BTN_SET_TITLE) {
                if (shm) {
                    wchar_t buf[128]{};
                    GetWindowTextW(ui->editTitle, buf, 128);
                    mirage::safeCopyW(shm->fakeWindowTitle, 128, buf);
                    ui->bridge.pushLog(L"AYAR", L"Sahte pencere basligi guncellendi.");
                }
            } else if (id == IDC_BTN_PICK_BMP) {
                wchar_t fileBuf[MAX_PATH]{};
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"Bitmap Dosyalari (*.bmp)\0*.bmp\0Tum Dosyalar (*.*)\0*.*\0";
                ofn.lpstrFile = fileBuf;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                if (GetOpenFileNameW(&ofn) && shm) {
                    mirage::safeCopyW(shm->decoyBmpPath, MAX_PATH, fileBuf);
                    ui->bridge.pushLog(L"VARLIK", L"Ozel BMP goruntusu secildi ve bellekte aktif edildi.");
                }
            } else if (id == IDC_BTN_REFRESH_WND) {
                refreshWindowCombo(*ui);
                ui->bridge.pushLog(L"KLON", L"Acik pencere listesi yenilendi.");
            } else if (id == IDC_COMBO_WINDOWS && code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(ui->comboWindows, CB_GETCURSEL, 0, 0));
                if (shm) {
                    if (sel <= 0 || static_cast<size_t>(sel - 1) >= ui->openWindows.size()) {
                        shm->cloneTargetHwnd = 0;
                        atomicAndFlags(&shm->activeFlags, ~static_cast<LONG>(mirage::FLAG_LIVE_CLONE));
                        syncButtonsWithFlags(*ui);
                        ui->bridge.pushLog(L"KLON", L"Canli pencere klonlama kapatildi.");
                    } else {
                        const auto& chosen = ui->openWindows[static_cast<size_t>(sel - 1)];
                        if (!IsWindow(chosen.hwnd)) {
                            ui->bridge.pushLog(L"UYARI", L"Secilen pencere artik acik degil; liste yenileniyor.");
                            refreshWindowCombo(*ui);
                        } else {
                            shm->cloneTargetHwnd = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(chosen.hwnd));
                            atomicOrFlags(&shm->activeFlags, static_cast<LONG>(mirage::FLAG_LIVE_CLONE));
                            syncButtonsWithFlags(*ui);
                            ui->bridge.pushLog(L"KLON", L"Canli klon hedefi secildi! Arka plandaki pencere yayinlaniyor.");
                        }
                    }
                }
            } else if (id == IDC_BTN_TRAY) {
                ShowWindow(hwnd, SW_HIDE);
            } else if (id == IDM_TRAY_SHOW) {
                showAndRestoreWindow(hwnd);
            } else if (id == IDM_TRAY_EXIT) {
                SendMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        case WM_MIRAGE_TRAY: {
            if (!ui) break;
            if (lParam == WM_LBUTTONDBLCLK) {
                showAndRestoreWindow(hwnd);
            } else if (lParam == WM_RBUTTONUP) {
                POINT pt{};
                GetCursorPos(&pt);
                HMENU menu = CreatePopupMenu();
                AppendMenuW(menu, MF_STRING, IDM_TRAY_SHOW,   L"Pencereyi Goster (Ctrl+Alt+H)");
                AppendMenuW(menu, MF_STRING, IDM_TRAY_TOGGLE, L"Ghost Armor Ac/Kapat (Ctrl+Alt+L)");
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT,   L"Guvenli Cikis");
                SetForegroundWindow(hwnd);
                TrackPopupMenu(menu, TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
                DestroyMenu(menu);
            }
            return 0;
        }
        case WM_SIZE: {
            if (ui && wParam != SIZE_MINIMIZED) {
                layoutGui(*ui, LOWORD(lParam), HIWORD(lParam));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            if (!ui) break;
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            paintGui(*ui, hdc, rc.right - rc.left, rc.bottom - rc.top);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            if (ui) {
                drawButton(*ui, reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
                return TRUE;
            }
            break;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT: {
            if (ui) {
                HWND ctrl = reinterpret_cast<HWND>(lParam);
                if (ctrl == ui->editLog || ctrl == ui->editTitle) {
                    HDC hdc = reinterpret_cast<HDC>(wParam);
                    SetTextColor(hdc, CLR_TEXT);
                    SetBkColor(hdc, CLR_SURFACE);
                    return reinterpret_cast<LRESULT>(ui->brSurface);
                }
            }
            break;
        }
        case WM_CLOSE: {
            // Tahliye sirasinda watchdog'un tekrar enjeksiyon yapmasini onle
            KillTimer(hwnd, TIMER_TELEMETRY_ID);
            KillTimer(hwnd, TIMER_WATCHDOG_ID);
            if (ui) {
                if (ui->bridge.data()) {
                    InterlockedExchange(&ui->bridge.data()->activeFlags, 0);
                    Sleep(100); // Aktif kancalarin guvenli cikisa gecmesi icin kisa bekleme
                }
                ejectAllInjectedDlls(*ui);
            }
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY: {
            KillTimer(hwnd, TIMER_TELEMETRY_ID);
            KillTimer(hwnd, TIMER_WATCHDOG_ID);
            UnregisterHotKey(hwnd, HOTKEY_ILLUSION_ID);
            UnregisterHotKey(hwnd, HOTKEY_STEALTH_ID);
            if (ui) {
                if (ui->trayAdded) {
                    Shell_NotifyIconW(NIM_DELETE, &ui->nid);
                    ui->trayAdded = false;
                }
                ui->bridge.close();
                if (ui->hAppIcon)  { DestroyIcon(ui->hAppIcon);   ui->hAppIcon  = nullptr; }
                if (ui->brBg)      { DeleteObject(ui->brBg);      ui->brBg      = nullptr; }
                if (ui->brSurface) { DeleteObject(ui->brSurface); ui->brSurface = nullptr; }
                destroyFonts(*ui);
            }
            PostQuitMessage(0);
            return 0;
        }
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int nCmdShow) {
    enableDpiAwareness();

    // 1. Yonetici (UAC / runas) kontrolu - Mutex'ten once yapilmali
    if (!isRunningAsAdmin()) {
        DWORD elevErr = ERROR_SUCCESS;
        if (relaunchAsAdmin(lpCmdLine, elevErr)) {
            return 0;
        }
        wchar_t errMsg[256]{};
        _snwprintf(errMsg, 255,
                   L"JSU-MIRAGE, SeDebugPrivilege ve SYSTEM surec erisimi icin Yonetici yetkisi gerektirir. (Hata=%lu)",
                   static_cast<unsigned long>(elevErr));
        errMsg[255] = L'\0';
        MessageBoxW(nullptr, errMsg, L"JSU-MIRAGE Yetki Hatasi", MB_OK | MB_ICONWARNING);
        return 1;
    }

    // 2. Tek Ornek (Single-Instance) Mutex kontrolu
    MutexGuard singleInstance{};
    singleInstance.handle = CreateMutexW(nullptr, TRUE, MIRAGE_MUTEX_NAME);
    if (!singleInstance.handle) {
        MessageBoxW(nullptr, L"Tek ornek kilidi (Mutex) olusturulamadi.", L"JSU-MIRAGE Hata", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND hExisting = FindWindowW(MIRAGE_WND_CLASS, nullptr);
        if (hExisting) {
            showAndRestoreWindow(hExisting);
        } else {
            MessageBoxW(nullptr, L"JSU-MIRAGE zaten calisiyor.", L"JSU-MIRAGE", MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    }
    singleInstance.owned = true;

    DWORD dbgErr = ERROR_SUCCESS;
    bool dbgOk = enableDebugPrivilege(dbgErr);

    MirageGui ui{};
    ui.baseDir = getExeDir();
    ui.hAppIcon = createMiragePrismIcon(64);

    if (!ui.bridge.openOrCreate(true)) {
        if (ui.hAppIcon) DestroyIcon(ui.hAppIcon);
        MessageBoxW(nullptr, L"Shared Memory IPC olusturulamadi.", L"JSU-MIRAGE Hata", MB_OK | MB_ICONERROR);
        return 1;
    }

    if (!dbgOk) {
        wchar_t msg[192]{};
        _snwprintf(msg, 191, L"SeDebugPrivilege alinamadi (GetLastError=%lu). SYSTEM surecleri acilamayabilir.",
                   static_cast<unsigned long>(dbgErr));
        msg[191] = L'\0';
        ui.bridge.pushLog(L"UYARI", msg);
    }

    fs::path defaultBmp = ui.baseDir / L"assets" / L"decoy.bmp";
    std::error_code ec;
    if (fs::exists(defaultBmp, ec) && ui.bridge.data()) {
        mirage::safeCopyW(ui.bridge.data()->decoyBmpPath, MAX_PATH, defaultBmp.c_str());
        ui.bridge.pushLog(L"VARLIK", L"Varsayilan assets\\decoy.bmp yuklendi.");
    } else {
        ui.bridge.pushLog(L"HAZIR", L"JSU-MIRAGE v3.1 Ghost Armor hazir (Watchdog + Inline Hook + PEB Cloak).");
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = ui.hAppIcon;
    wc.hIconSm = ui.hAppIcon;
    wc.lpszClassName = MIRAGE_WND_CLASS;
    if (!RegisterClassExW(&wc)) {
        ui.bridge.close();
        if (ui.hAppIcon) DestroyIcon(ui.hAppIcon);
        MessageBoxW(nullptr, L"Pencere sinifi kaydedilemedi.", L"JSU-MIRAGE Hata", MB_OK | MB_ICONERROR);
        return 1;
    }

    int initDpi = getWindowDpi(nullptr);
    int initW = MulDiv(750, initDpi, 96);
    int initH = MulDiv(610, initDpi, 96);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"JSU-MIRAGE v3.1 | GHOST ARMOR",
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, initW, initH,
                                nullptr, nullptr, hInstance, &ui);
    if (!hwnd) {
        ui.bridge.close();
        if (ui.hAppIcon) DestroyIcon(ui.hAppIcon);
        MessageBoxW(nullptr, L"Ana pencere olusturulamadi.", L"JSU-MIRAGE Hata", MB_OK | MB_ICONERROR);
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}