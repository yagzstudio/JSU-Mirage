// JSU-MIRAGE v3.1 - Windows Desktop Control Utility, Watchdog Injector & Live Window Cloner
//
// Derleme (TDM-GCC / MinGW-w64):
//   g++.exe MirageUI.cpp -o ..\build\MirageUI.exe -std=c++17 -O2 -DUNICODE -D_UNICODE -static -municode -mwindows -lgdi32 -luser32 -lshell32 -ladvapi32 -lcomdlg32 -static-libgcc

#include "MirageShared.hpp"
#include <tlhelp32.h>
#include <shellapi.h>
#include <commdlg.h>
#include <cstring>
#include <cwchar>
#include <cstdint>

#include <algorithm>
#include <array>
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

// Kontrol Kimlikleri (Mevcut komut ve mesaj akisiyla %100 uyumlu)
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

// Cercevesiz Pencere Baslik Kontrolleri
constexpr int IDC_WIN_TRAY        = 1301;
constexpr int IDC_WIN_MIN         = 1302;
constexpr int IDC_WIN_CLOSE       = 1303;

constexpr int IDM_TRAY_SHOW       = 2101;
constexpr int IDM_TRAY_TOGGLE     = 2102;
constexpr int IDM_TRAY_EXIT       = 2103;

constexpr wchar_t MIRAGE_WND_CLASS[]  = L"JSU_MIRAGE_WND_V3";
constexpr wchar_t MIRAGE_MUTEX_NAME[] = L"Global\\JSU_MIRAGE_V3_SINGLE_INSTANCE";

// ============================================================================
// Kısıtlı Tasarım Sistemi (Linear / Raycast / Yerel Windows Estetiği)
// ============================================================================
namespace theme {
    constexpr COLORREF BG_ROOT          = RGB(17, 18, 21);    // #111215 Derin grafit ana zemin
    constexpr COLORREF BG_SURFACE       = RGB(24, 26, 31);    // #181A1F Birincil yüzey
    constexpr COLORREF BG_HOVER         = RGB(31, 34, 40);    // #1F2228 Üzerine gelme tonu
    constexpr COLORREF BG_PRESSED       = RGB(20, 22, 26);    // #14161A Basılı ton
    constexpr COLORREF BG_WELL          = RGB(13, 14, 17);    // #0D0E11 Gömülü girdi/günlük alanı

    constexpr COLORREF BORDER_SUBTLE    = RGB(42, 45, 53);    // #2A2D35 İnce yapısal çizgi
    constexpr COLORREF BORDER_STRONG    = RGB(64, 69, 80);    // #404550 Etkileşim kenarlığı

    constexpr COLORREF TEXT_PRIMARY     = RGB(237, 239, 243); // #EDEFF3 Yumuşak beyaz
    constexpr COLORREF TEXT_SECONDARY   = RGB(148, 155, 168); // #949BA8 Nötr gri
    constexpr COLORREF TEXT_MUTED       = RGB(102, 109, 122); // #666D7A İkincil meta veri

    constexpr COLORREF ACCENT           = RGB(82, 139, 224);  // #528BE0 Tek mat çelik mavisi vurgu
    constexpr COLORREF ACCENT_HOVER     = RGB(98, 152, 232);  // #6298E8 Vurgu hover
    constexpr COLORREF ACCENT_PRESSED   = RGB(67, 120, 198);  // #4378C6 Vurgu basılı
    constexpr COLORREF ACCENT_SUBTLE    = RGB(27, 36, 51);    // #1B2433 Aktif durum hafif yüzey tonu
    constexpr COLORREF ACCENT_BORDER    = RGB(62, 99, 156);   // #3E639C Aktif kenarlık

    constexpr COLORREF STATUS_ACTIVE    = RGB(74, 174, 124);  // #4AAE7C Sade durum noktası
    constexpr COLORREF DANGER_HOVER     = RGB(196, 77, 86);   // #C44D56 Kapatma düğmesi hover
    constexpr COLORREF TRACK_OFF        = RGB(46, 50, 60);    // #2E323C Kapalı anahtar kanalı
    constexpr COLORREF THUMB_COLOR      = RGB(237, 239, 243); // #EDEFF3 Anahtar düğmesi
}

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

// ============================================================================
// Başlangıç Kilitleri (Admin -> SeDebugPrivilege -> Single-Instance Mutex)
// ============================================================================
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

// ============================================================================
// Atomik Shared Memory Bayrak İşlemleri
// ============================================================================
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
// Yerel Windows Pencere Çerçevesi ve Koyu Tema Uyumu
// ============================================================================
void configureNativeWindowChrome(HWND hwnd) {
    HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
    if (hDwm) {
        using DwmSetAttrFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
        auto pSetAttr = reinterpret_cast<DwmSetAttrFn>(
            GetProcAddress(hDwm, "DwmSetWindowAttribute"));
        if (pSetAttr) {
            BOOL dark = TRUE;
            if (FAILED(pSetAttr(hwnd, 20, &dark, sizeof(dark)))) {
                pSetAttr(hwnd, 19, &dark, sizeof(dark));
            }
            // DWMWA_WINDOW_CORNER_PREFERENCE (33) = DWMWCP_ROUND (2)
            DWORD cornerPref = 2;
            pSetAttr(hwnd, 33, &cornerPref, sizeof(cornerPref));
            // DWMWA_BORDER_COLOR (34) = Ince grafit cerceve hatti
            COLORREF borderClr = theme::BORDER_SUBTLE;
            pSetAttr(hwnd, 34, &borderClr, sizeof(borderClr));
        }
        FreeLibrary(hDwm);
    }
}

void applyDarkThemeToChildControl(HWND child, const wchar_t* themeClass) {
    if (!child || !themeClass) return;
    HMODULE hUx = LoadLibraryW(L"uxtheme.dll");
    if (hUx) {
        using SetWindowThemeFn = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
        auto pSetTheme = reinterpret_cast<SetWindowThemeFn>(
            GetProcAddress(hUx, "SetWindowTheme"));
        if (pSetTheme) {
            pSetTheme(child, themeClass, nullptr);
        }
        FreeLibrary(hUx);
    }
}

// ============================================================================
// Sistem Tepsisi ve Pencere İkonu Üretici (Sade Geometrik Prizma Kalkanı)
// ============================================================================
HICON createMirageAppIcon(int size) {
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
        {S(31), S(8)}, {S(12), S(16)}, {S(16), S(43)}, {S(31), S(56)}
    };
    POINT rightShield[4] = {
        {S(33), S(8)}, {S(52), S(16)}, {S(48), S(43)}, {S(33), S(56)}
    };

    HBRUSH brSlate  = CreateSolidBrush(RGB(34, 42, 56));
    HBRUSH brAccent = CreateSolidBrush(theme::ACCENT);
    HPEN penBorder  = CreatePen(PS_SOLID, (std::max)(1, S(2)), RGB(122, 168, 236));
    HPEN penMonogram = CreatePen(PS_SOLID, (std::max)(2, S(3)), theme::TEXT_PRIMARY);

    HGDIOBJ oldBr  = SelectObject(hdc, brSlate);
    HGDIOBJ oldPen = SelectObject(hdc, penBorder);
    Polygon(hdc, leftShield, 4);

    SelectObject(hdc, brAccent);
    Polygon(hdc, rightShield, 4);

    SelectObject(hdc, penMonogram);
    MoveToEx(hdc, S(21), S(40), nullptr);
    LineTo(hdc, S(21), S(24));
    LineTo(hdc, S(32), S(33));
    LineTo(hdc, S(43), S(24));
    LineTo(hdc, S(43), S(40));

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
    DeleteObject(brSlate);
    DeleteObject(brAccent);
    DeleteObject(penBorder);
    DeleteObject(penMonogram);
    DeleteDC(hdc);

    return hIcon ? hIcon : LoadIconW(nullptr, IDI_SHIELD);
}

// ============================================================================
// WOW64 Çapraz Enjeksiyon & Güvenli DLL Tahliye Motoru (Backend — Korunmuş)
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
        return true;
    }

    auto logPidError = [&](const wchar_t* stage, DWORD errCode) {
        auto it = loggedErrors.find(pid);
        if (!verboseErrors && it != loggedErrors.end() && it->second == errCode) {
            return;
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
        if (err == ERROR_INVALID_PARAMETER) return true;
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

// ============================================================================
// Çift Tamponlu GDI Yüzeyi ve Arayüz Durum Modeli
// ============================================================================
struct BackBuffer {
    HDC memDc = nullptr;
    HBITMAP hBmp = nullptr;
    HGDIOBJ oldBmp = nullptr;
    int width = 0;
    int height = 0;

    void destroy() {
        if (memDc) {
            if (oldBmp) SelectObject(memDc, oldBmp);
            if (hBmp) DeleteObject(hBmp);
            DeleteDC(memDc);
        }
        memDc = nullptr;
        hBmp = nullptr;
        oldBmp = nullptr;
        width = 0;
        height = 0;
    }

    bool ensureSize(HDC refDc, int w, int h) {
        if (w <= 0 || h <= 0) return false;
        if (memDc && hBmp && width == w && height == h) return true;
        destroy();

        memDc = CreateCompatibleDC(refDc);
        hBmp = CreateCompatibleBitmap(refDc, w, h);
        if (!memDc || !hBmp) {
            destroy();
            return false;
        }
        oldBmp = SelectObject(memDc, hBmp);
        width = w;
        height = h;
        return true;
    }

    ~BackBuffer() { destroy(); }
};

struct WindowChoice {
    HWND hwnd;
    std::wstring title;
};

enum class ControlKind {
    TitlebarButton,
    HeroCardToggle,
    SecondaryButton,
    ModuleToggle
};

struct UiControl {
    int id = 0;
    ControlKind kind = ControlKind::SecondaryButton;
    RECT bounds{};
    RECT actionRect{};      // Hero karti icindeki birincil aksiyon dugmesi alani
    uint32_t flagBit = 0;
    std::wstring label;
    std::wstring description;
};

struct TelemetrySnapshot {
    LONG activeFlags = -1;
    LONG attachedPids = -1;
    LONG gdiFrames = -1;
    LONG dxgiFrames = -1;
    LONG maskedQueries = -1;
    LONG absorbedCmds = -1;
    LONG cloakedScans = -1;
    std::wstring bmpPath;

    bool operator!=(const TelemetrySnapshot& o) const {
        return activeFlags != o.activeFlags ||
               attachedPids != o.attachedPids ||
               gdiFrames != o.gdiFrames ||
               dxgiFrames != o.dxgiFrames ||
               maskedQueries != o.maskedQueries ||
               absorbedCmds != o.absorbedCmds ||
               cloakedScans != o.cloakedScans ||
               bmpPath != o.bmpPath;
    }
};

struct MirageGui {
    HWND hwnd          = nullptr;
    HWND editTitle     = nullptr;
    HWND comboWindows  = nullptr;
    HWND editLog       = nullptr;

    HBRUSH brWellBg    = nullptr;
    HFONT fntAppTitle  = nullptr;
    HFONT fntSection   = nullptr;
    HFONT fntHeroTitle = nullptr;
    HFONT fntBodyBold  = nullptr;
    HFONT fntBody      = nullptr;
    HFONT fntCaption   = nullptr;
    HFONT fntMetricVal = nullptr;
    HFONT fntInput     = nullptr;
    HFONT fntMono      = nullptr;
    HICON hAppIcon     = nullptr;

    BackBuffer buffer{};
    std::vector<UiControl> controls;
    int hoveredId = 0;
    int pressedId = 0;
    int focusedId = 0;

    // Bölüm ve gömülü kontrol yerleşim dikdörtgenleri
    int titlebarHeight = 44;
    RECT rcModulesHeader{};
    RECT rcConfigDivider{};
    RECT rcConfigHeader{};
    RECT rcLabelTitle{};
    RECT rcLabelClone{};
    RECT rcTitleWell{};
    RECT rcComboWell{};
    RECT rcTelemetryDivider{};
    RECT rcTelemetryHeader{};
    RECT rcTelemetryStrip{};
    RECT rcLogWell{};

    TelemetrySnapshot lastSnapshot{};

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
    auto del = [](HFONT& f) {
        if (f) { DeleteObject(f); f = nullptr; }
    };
    del(ui.fntAppTitle);
    del(ui.fntSection);
    del(ui.fntHeroTitle);
    del(ui.fntBodyBold);
    del(ui.fntBody);
    del(ui.fntCaption);
    del(ui.fntMetricVal);
    del(ui.fntInput);
    del(ui.fntMono);
}

void createFontsForDpi(MirageGui& ui) {
    destroyFonts(ui);
    ui.fntAppTitle  = CreateFontW(-ui.S(14), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntSection   = CreateFontW(-ui.S(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntHeroTitle = CreateFontW(-ui.S(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntBodyBold  = CreateFontW(-ui.S(12), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntBody      = CreateFontW(-ui.S(12), 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntCaption   = CreateFontW(-ui.S(11), 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntMetricVal = CreateFontW(-ui.S(17), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntInput     = CreateFontW(-ui.S(12), 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    ui.fntMono      = CreateFontW(-ui.S(11), 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

    if (ui.editTitle)    SendMessageW(ui.editTitle,    WM_SETFONT, reinterpret_cast<WPARAM>(ui.fntInput), TRUE);
    if (ui.comboWindows) SendMessageW(ui.comboWindows, WM_SETFONT, reinterpret_cast<WPARAM>(ui.fntInput), TRUE);
    if (ui.editLog)      SendMessageW(ui.editLog,      WM_SETFONT, reinterpret_cast<WPARAM>(ui.fntMono),  TRUE);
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
                 reinterpret_cast<LPARAM>(L"Kapalı (Varsayılan veya özel BMP görüntüsü kullanılır)"));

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

// ============================================================================
// Yerleşim Motoru (Layout Logic — Çizim Kodundan Ayrıştırılmış)
// ============================================================================
void layoutGui(MirageGui& ui, int w, int h) {
    ui.controls.clear();

    const int margin = ui.S(20);
    const int contentW = (std::max)(ui.S(520), w - margin * 2);
    ui.titlebarHeight = ui.S(44);

    // 1. Üst Başlık Çubuğu Pencere Düğmeleri (Sağ üst köşe, yerel Windows boyutları)
    const int winBtnW = ui.S(38);
    const int winBtnH = ui.titlebarHeight - ui.S(1);
    ui.controls.push_back({IDC_WIN_CLOSE, ControlKind::TitlebarButton,
                           {w - winBtnW, 0, w, winBtnH}, {}, 0, L"", L""});
    ui.controls.push_back({IDC_WIN_MIN, ControlKind::TitlebarButton,
                           {w - winBtnW * 2, 0, w - winBtnW, winBtnH}, {}, 0, L"", L""});
    ui.controls.push_back({IDC_WIN_TRAY, ControlKind::TitlebarButton,
                           {w - winBtnW * 3, 0, w - winBtnW * 2, winBtnH}, {}, 0, L"", L""});

    // 2. Birincil Ana Kontrol Alanı (Master Protection Card + Hızlı Operasyon Düğmeleri)
    int y = ui.titlebarHeight + ui.S(16);
    const int heroH = ui.S(64);
    const int sideBtnW = ui.S(126);
    const int gap = ui.S(8);
    const int heroW = contentW - sideBtnW - gap;

    UiControl heroCtl{};
    heroCtl.id = IDC_BTN_ILLUSION;
    heroCtl.kind = ControlKind::HeroCardToggle;
    heroCtl.bounds = {margin, y, margin + heroW, y + heroH};
    heroCtl.flagBit = mirage::FLAG_ILLUSION_ACTIVE;
    const int pillW = ui.S(136);
    const int pillH = ui.S(32);
    const int pillPad = ui.S(14);
    heroCtl.actionRect = {
        heroCtl.bounds.right - pillPad - pillW,
        heroCtl.bounds.top + (heroH - pillH) / 2,
        heroCtl.bounds.right - pillPad,
        heroCtl.bounds.top + (heroH - pillH) / 2 + pillH
    };
    ui.controls.push_back(heroCtl);

    // Sağ tarafta dikey hizalı iki ikincil eylem düğmesi
    const int subBtnH = (heroH - gap) / 2;
    const int sideX = margin + heroW + gap;
    ui.controls.push_back({IDC_BTN_INJECT, ControlKind::SecondaryButton,
                           {sideX, y, margin + contentW, y + subBtnH}, {}, 0,
                           L"Süreçleri Tara", L""});
    ui.controls.push_back({IDC_BTN_TRAY, ControlKind::SecondaryButton,
                           {sideX, y + subBtnH + gap, margin + contentW, y + heroH}, {}, 0,
                           L"Tepsiye Al", L""});

    // 3. Koruma Modülleri Bölümü (2 Sütun x 3 Satır Düzenli Anahtar Listesi)
    y += heroH + ui.S(18);
    ui.rcModulesHeader = {margin, y, margin + contentW, y + ui.S(20)};
    y += ui.S(26);

    struct ModuleDef {
        int id;
        uint32_t bit;
        const wchar_t* title;
        const wchar_t* desc;
    };
    const ModuleDef mods[6] = {
        {IDC_BTN_GDI,   mirage::FLAG_SPOOF_GDI,    L"GDI Ekran Yakalama",    L"BitBlt ve ekran görüntüsü çağrılarını maskeler"},
        {IDC_BTN_DXGI,  mirage::FLAG_SPOOF_DXGI,   L"DXGI Masaüstü Çoğaltma", L"Desktop Duplication karelerini yönlendirir"},
        {IDC_BTN_WIN,   mirage::FLAG_SPOOF_WINDOW, L"Pencere Başlığı Maskesi", L"Sorgulara yapılandırılan sahte başlığı döndürür"},
        {IDC_BTN_INPUT, mirage::FLAG_SHIELD_INPUT, L"Girdi Kalkanı",          L"Uzaktan fare ve klavye müdahalelerini engeller"},
        {IDC_BTN_CLONE, mirage::FLAG_LIVE_CLONE,   L"Canlı Pencere Klonu",    L"Seçilen arka plan penceresini hedefe yansıtır"},
        {IDC_BTN_ARMOR, mirage::FLAG_STEALTH_CLOAK,L"Süreç Gizleme (Cloak)",  L"PEB ve NT süreç listesi görünürlüğünü gizler"}
    };

    const int modColGap = ui.S(10);
    const int modRowGap = ui.S(8);
    const int modW = (contentW - modColGap) / 2;
    const int modH = ui.S(46);

    for (int i = 0; i < 6; ++i) {
        int row = i / 2;
        int col = i % 2;
        int x0 = margin + col * (modW + modColGap);
        int x1 = (col == 1) ? (margin + contentW) : (x0 + modW);
        int y0 = y + row * (modH + modRowGap);
        ui.controls.push_back({mods[i].id, ControlKind::ModuleToggle,
                               {x0, y0, x1, y0 + modH}, {}, mods[i].bit,
                               mods[i].title, mods[i].desc});
    }

    // 4. Yapılandırma Bölümü (Hizalı Form Satırları)
    y += modH * 3 + modRowGap * 2 + ui.S(16);
    ui.rcConfigDivider = {margin, y, margin + contentW, y + 1};
    y += ui.S(12);
    ui.rcConfigHeader = {margin, y, margin + contentW, y + ui.S(20)};
    y += ui.S(26);

    const int labelColW = ui.S(112);
    const int rowH = ui.S(28);
    const int formRowGap = ui.S(8);
    const int inputX = margin + labelColW;

    // Satır 1: Sahte Pencere Başlığı + Uygula + BMP Seç
    const int btnBmpW = ui.S(96);
    const int btnApplyW = ui.S(84);
    const int titleWellW = contentW - labelColW - btnApplyW - btnBmpW - gap * 2;

    ui.rcLabelTitle = {margin, y, inputX - ui.S(8), y + rowH};
    ui.rcTitleWell  = {inputX, y, inputX + titleWellW, y + rowH};
    MoveWindow(ui.editTitle,
               ui.rcTitleWell.left + ui.S(8),
               ui.rcTitleWell.top + ui.S(5),
               (std::max)(ui.S(60), static_cast<int>(ui.rcTitleWell.right - ui.rcTitleWell.left) - ui.S(16)),
               rowH - ui.S(10), TRUE);

    int applyX = inputX + titleWellW + gap;
    ui.controls.push_back({IDC_BTN_SET_TITLE, ControlKind::SecondaryButton,
                           {applyX, y, applyX + btnApplyW, y + rowH}, {}, 0,
                           L"Uygula", L""});

    int bmpX = applyX + btnApplyW + gap;
    ui.controls.push_back({IDC_BTN_PICK_BMP, ControlKind::SecondaryButton,
                           {bmpX, y, margin + contentW, y + rowH}, {}, 0,
                           L"BMP Seç...", L""});

    // Satır 2: Canlı Klon Hedef Penceresi + Yenile
    y += rowH + formRowGap;
    const int btnRefreshW = btnApplyW + btnBmpW + gap;
    const int comboWellW = contentW - labelColW - btnRefreshW - gap;

    ui.rcLabelClone = {margin, y, inputX - ui.S(8), y + rowH};
    ui.rcComboWell  = {inputX, y, inputX + comboWellW, y + rowH};
    MoveWindow(ui.comboWindows,
               ui.rcComboWell.left + ui.S(2),
               ui.rcComboWell.top + ui.S(2),
               (std::max)(ui.S(80), static_cast<int>(ui.rcComboWell.right - ui.rcComboWell.left) - ui.S(4)),
               ui.S(220), TRUE);

    int refreshX = inputX + comboWellW + gap;
    ui.controls.push_back({IDC_BTN_REFRESH_WND, ControlKind::SecondaryButton,
                           {refreshX, y, margin + contentW, y + rowH}, {}, 0,
                           L"Listeyi Yenile", L""});

    // 5. Telemetri ve Etkinlik Günlüğü Bölümü
    y += rowH + ui.S(16);
    ui.rcTelemetryDivider = {margin, y, margin + contentW, y + 1};
    y += ui.S(12);
    ui.rcTelemetryHeader = {margin, y, margin + contentW, y + ui.S(20)};
    y += ui.S(24);

    const int stripH = ui.S(48);
    ui.rcTelemetryStrip = {margin, y, margin + contentW, y + stripH};
    y += stripH + ui.S(10);

    const int logH = (std::max)(ui.S(96), h - y - margin);
    ui.rcLogWell = {margin, y, margin + contentW, y + logH};
    MoveWindow(ui.editLog,
               ui.rcLogWell.left + ui.S(6),
               ui.rcLogWell.top + ui.S(5),
               (std::max)(ui.S(100), static_cast<int>(ui.rcLogWell.right - ui.rcLogWell.left) - ui.S(12)),
               (std::max)(ui.S(40), static_cast<int>(ui.rcLogWell.bottom - ui.rcLogWell.top) - ui.S(10)),
               TRUE);
}

// ============================================================================
// Temiz GDI Çizim Yardımcıları ve Sahne Oluşturucu
// ============================================================================
void drawRoundSurface(HDC hdc, const RECT& rc, int radius, COLORREF fillClr, COLORREF borderClr) {
    HBRUSH br = CreateSolidBrush(fillClr);
    HPEN pen = CreatePen(PS_SOLID, 1, borderClr);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);
}

void drawHairline(HDC hdc, int x0, int y0, int x1, int y1, COLORREF clr) {
    HPEN pen = CreatePen(PS_SOLID, 1, clr);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    MoveToEx(hdc, x0, y0, nullptr);
    LineTo(hdc, x1, y1);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
}

void drawToggleSwitch(HDC hdc, const RECT& rcTrack, bool isOn) {
    int h = rcTrack.bottom - rcTrack.top;
    COLORREF trackClr = isOn ? theme::ACCENT : theme::TRACK_OFF;
    COLORREF borderClr = isOn ? theme::ACCENT : theme::BORDER_STRONG;
    drawRoundSurface(hdc, rcTrack, h, trackClr, borderClr);

    int pad = (std::max)(2, h / 6);
    int knobSize = h - pad * 2;
    int knobX = isOn ? (rcTrack.right - pad - knobSize) : (rcTrack.left + pad);
    int knobY = rcTrack.top + pad;

    HBRUSH brKnob = CreateSolidBrush(theme::THUMB_COLOR);
    HPEN penKnob = CreatePen(PS_SOLID, 1, theme::THUMB_COLOR);
    HGDIOBJ oldBr = SelectObject(hdc, brKnob);
    HGDIOBJ oldPen = SelectObject(hdc, penKnob);
    Ellipse(hdc, knobX, knobY, knobX + knobSize, knobY + knobSize);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(brKnob);
    DeleteObject(penKnob);
}

void drawTitlebarGlyph(HDC hdc, int id, const RECT& rc, COLORREF clr, int scalePx) {
    int cx = (rc.left + rc.right) / 2;
    int cy = (rc.top + rc.bottom) / 2;
    int r = (std::max)(4, scalePx);

    HPEN pen = CreatePen(PS_SOLID, 1, clr);
    HGDIOBJ oldPen = SelectObject(hdc, pen);

    if (id == IDC_WIN_CLOSE) {
        MoveToEx(hdc, cx - r, cy - r, nullptr);
        LineTo(hdc, cx + r + 1, cy + r + 1);
        MoveToEx(hdc, cx + r, cy - r, nullptr);
        LineTo(hdc, cx - r - 1, cy + r + 1);
    } else if (id == IDC_WIN_MIN) {
        MoveToEx(hdc, cx - r, cy, nullptr);
        LineTo(hdc, cx + r + 1, cy);
    } else if (id == IDC_WIN_TRAY) {
        // Tepsiye kucultme simgesi: alt cizgi + asagi ok
        MoveToEx(hdc, cx - r, cy + r, nullptr);
        LineTo(hdc, cx + r + 1, cy + r);
        MoveToEx(hdc, cx, cy - r, nullptr);
        LineTo(hdc, cx, cy + r - 2);
        MoveToEx(hdc, cx - r + 1, cy, nullptr);
        LineTo(hdc, cx, cy + r - 2);
        LineTo(hdc, cx + r, cy - 1);
    }

    SelectObject(hdc, oldPen);
    DeleteObject(pen);
}

void drawBrandMark(HDC hdc, int x, int y, int size, bool active) {
    RECT rcBox{x, y, x + size, y + size};
    drawRoundSurface(hdc, rcBox, size / 3,
                     active ? theme::ACCENT_SUBTLE : theme::BG_SURFACE,
                     active ? theme::ACCENT_BORDER : theme::BORDER_STRONG);

    int pad = size / 4;
    int x0 = x + pad;
    int x1 = x + size - pad - 1;
    int xm = x + size / 2;
    int y0 = y + pad + 1;
    int y1 = y + size - pad - 1;
    int ym = y + size / 2 + 1;

    HPEN pen = CreatePen(PS_SOLID, 1, active ? theme::ACCENT : theme::TEXT_PRIMARY);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    MoveToEx(hdc, x0, y1, nullptr);
    LineTo(hdc, x0, y0);
    LineTo(hdc, xm, ym);
    LineTo(hdc, x1, y0);
    LineTo(hdc, x1, y1);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
}

void drawTextClipped(HDC hdc, HFONT font, const std::wstring& text, RECT rc, COLORREF clr, UINT fmt) {
    if (text.empty() || rc.right <= rc.left || rc.bottom <= rc.top) return;
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, clr);
    HGDIOBJ oldFont = SelectObject(hdc, font);
    DrawTextW(hdc, text.c_str(), static_cast<int>(text.size()), &rc, fmt | DT_END_ELLIPSIS);
    SelectObject(hdc, oldFont);
}

void paintScene(MirageGui& ui, HDC targetDc, int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (!ui.buffer.ensureSize(targetDc, w, h)) return;

    HDC hdc = ui.buffer.memDc;
    const auto* shm = ui.bridge.data();
    const LONG flags = shm ? shm->activeFlags : 0;
    const bool illusionOn = (flags & mirage::FLAG_ILLUSION_ACTIVE) != 0;
    const int margin = ui.S(20);
    const int radius = ui.S(6);

    // 1. Ana Grafit Zemin
    RECT rcFull{0, 0, w, h};
    HBRUSH brRoot = CreateSolidBrush(theme::BG_ROOT);
    FillRect(hdc, &rcFull, brRoot);
    DeleteObject(brRoot);

    // 2. Üst Başlık Çubuğu (Titlebar)
    const int logoSize = ui.S(22);
    const int logoY = (ui.titlebarHeight - logoSize) / 2;
    drawBrandMark(hdc, margin, logoY, logoSize, illusionOn);

    int curX = margin + logoSize + ui.S(10);
    RECT rcName{curX, 0, curX + ui.S(62), ui.titlebarHeight};
    drawTextClipped(hdc, ui.fntAppTitle, L"Mirage", rcName, theme::TEXT_PRIMARY,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    curX += ui.S(58);
    RECT rcVer{curX, 0, curX + ui.S(44), ui.titlebarHeight};
    drawTextClipped(hdc, ui.fntCaption, L"v3.1", rcVer, theme::TEXT_MUTED,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Sakin, göze batmayan durum göstergesi (Status Dot + Metin)
    curX += ui.S(46);
    int dotSize = ui.S(7);
    int dotY = (ui.titlebarHeight - dotSize) / 2;
    COLORREF dotClr = illusionOn ? theme::STATUS_ACTIVE : theme::TEXT_MUTED;
    HBRUSH brDot = CreateSolidBrush(dotClr);
    HPEN penDot = CreatePen(PS_SOLID, 1, dotClr);
    HGDIOBJ oldBr = SelectObject(hdc, brDot);
    HGDIOBJ oldPen = SelectObject(hdc, penDot);
    Ellipse(hdc, curX, dotY, curX + dotSize, dotY + dotSize);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(brDot);
    DeleteObject(penDot);

    curX += dotSize + ui.S(7);
    RECT rcStatusTxt{curX, 0, w - ui.S(130), ui.titlebarHeight};
    drawTextClipped(hdc, ui.fntCaption,
                    illusionOn ? L"Koruma aktif" : L"Beklemede",
                    rcStatusTxt,
                    illusionOn ? theme::TEXT_PRIMARY : theme::TEXT_SECONDARY,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    drawHairline(hdc, 0, ui.titlebarHeight - 1, w, ui.titlebarHeight - 1, theme::BORDER_SUBTLE);

    // 3. Koruma Modülleri Başlığı ve Gerçek Aktif Sayaç
    int activeModCount = 0;
    const uint32_t modBits[6] = {
        mirage::FLAG_SPOOF_GDI, mirage::FLAG_SPOOF_DXGI, mirage::FLAG_SPOOF_WINDOW,
        mirage::FLAG_SHIELD_INPUT, mirage::FLAG_LIVE_CLONE, mirage::FLAG_STEALTH_CLOAK
    };
    for (uint32_t b : modBits) {
        if ((flags & b) != 0) ++activeModCount;
    }

    drawTextClipped(hdc, ui.fntSection, L"Koruma Modülleri", ui.rcModulesHeader,
                    theme::TEXT_PRIMARY, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    wchar_t modCountBuf[32]{};
    _snwprintf(modCountBuf, 31, L"%d / 6 etkin", activeModCount);
    drawTextClipped(hdc, ui.fntCaption, modCountBuf, ui.rcModulesHeader,
                    theme::TEXT_SECONDARY, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // 4. Yapılandırma Bölümü Başlık ve Etiketleri
    drawHairline(hdc, ui.rcConfigDivider.left, ui.rcConfigDivider.top,
                 ui.rcConfigDivider.right, ui.rcConfigDivider.top, theme::BORDER_SUBTLE);

    drawTextClipped(hdc, ui.fntSection, L"Yapılandırma", ui.rcConfigHeader,
                    theme::TEXT_PRIMARY, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Seçili BMP dosyası varsa sağ tarafta dosya adını göster (gerçek shared memory verisi)
    if (shm && shm->decoyBmpPath[0] != L'\0') {
        fs::path p(shm->decoyBmpPath);
        std::wstring bmpInfo = L"Etkin BMP: " + p.filename().wstring();
        RECT rcBmpInfo{ui.rcConfigHeader.left + ui.S(112), ui.rcConfigHeader.top,
                       ui.rcConfigHeader.right, ui.rcConfigHeader.bottom};
        drawTextClipped(hdc, ui.fntCaption, bmpInfo, rcBmpInfo,
                        theme::TEXT_SECONDARY, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }

    drawTextClipped(hdc, ui.fntBody, L"Sahte başlık", ui.rcLabelTitle,
                    theme::TEXT_SECONDARY, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawTextClipped(hdc, ui.fntBody, L"Klon penceresi", ui.rcLabelClone,
                    theme::TEXT_SECONDARY, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    HWND hFocus = GetFocus();
    drawRoundSurface(hdc, ui.rcTitleWell, radius, theme::BG_WELL,
                     (hFocus == ui.editTitle) ? theme::ACCENT : theme::BORDER_SUBTLE);
    drawRoundSurface(hdc, ui.rcComboWell, radius, theme::BG_WELL,
                     (hFocus == ui.comboWindows) ? theme::ACCENT : theme::BORDER_SUBTLE);

    // 5. Telemetri ve Etkinlik Günlüğü Bölümü
    drawHairline(hdc, ui.rcTelemetryDivider.left, ui.rcTelemetryDivider.top,
                 ui.rcTelemetryDivider.right, ui.rcTelemetryDivider.top, theme::BORDER_SUBTLE);

    drawTextClipped(hdc, ui.fntSection, L"Telemetri ve Etkinlik Günlüğü", ui.rcTelemetryHeader,
                    theme::TEXT_PRIMARY, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawTextClipped(hdc, ui.fntCaption, L"Paylaşılan bellek IPC (250 ms)", ui.rcTelemetryHeader,
                    theme::TEXT_MUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // Tek birleşik telemetri şeridi (4 gerçek sayaç)
    drawRoundSurface(hdc, ui.rcTelemetryStrip, radius, theme::BG_SURFACE, theme::BORDER_SUBTLE);

    const LONG totalFrames   = shm ? (shm->gdiSpoofedFrames + shm->dxgiSpoofedFrames) : 0;
    const LONG blockedEvents = shm ? (shm->maskedWindowQueries + shm->absorbedCommands) : 0;
    struct MetricCell {
        const wchar_t* label;
        std::wstring value;
        bool highlight;
    };
    const MetricCell metrics[4] = {
        {L"Kancalı süreç",     std::to_wstring(shm ? shm->attachedPids : 0), (shm && shm->attachedPids > 0)},
        {L"Yönlendirilen kare",std::to_wstring(totalFrames),                  false},
        {L"Engellenen sorgu",  std::to_wstring(blockedEvents),                false},
        {L"Gizlenen tarama",   std::to_wstring(shm ? shm->cloakedScans : 0), false}
    };

    const int stripW = ui.rcTelemetryStrip.right - ui.rcTelemetryStrip.left;
    const int cellW = stripW / 4;
    for (int i = 0; i < 4; ++i) {
        int x0 = ui.rcTelemetryStrip.left + i * cellW;
        int x1 = (i == 3) ? ui.rcTelemetryStrip.right : (x0 + cellW);
        if (i > 0) {
            drawHairline(hdc, x0, ui.rcTelemetryStrip.top + ui.S(8),
                         x0, ui.rcTelemetryStrip.bottom - ui.S(8), theme::BORDER_SUBTLE);
        }

        RECT rcVal{x0 + ui.S(12), ui.rcTelemetryStrip.top + ui.S(5),
                   x1 - ui.S(8),  ui.rcTelemetryStrip.top + ui.S(27)};
        drawTextClipped(hdc, ui.fntMetricVal, metrics[i].value, rcVal,
                        metrics[i].highlight ? theme::ACCENT : theme::TEXT_PRIMARY,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        RECT rcLbl{x0 + ui.S(12), ui.rcTelemetryStrip.top + ui.S(26),
                   x1 - ui.S(8),  ui.rcTelemetryStrip.bottom - ui.S(4)};
        drawTextClipped(hdc, ui.fntCaption, metrics[i].label, rcLbl,
                        theme::TEXT_SECONDARY, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    // Etkinlik günlüğü dış çerçevesi
    drawRoundSurface(hdc, ui.rcLogWell, radius, theme::BG_WELL, theme::BORDER_SUBTLE);

    // 6. Etkileşimli Kontroller (Başlık Düğmeleri, Ana Kontrol Kartı, Modül Anahtarları, Eylem Düğmeleri)
    for (const auto& ctl : ui.controls) {
        const bool isHover   = (ui.hoveredId == ctl.id);
        const bool isPress   = (ui.pressedId == ctl.id);
        const bool isFocused = (ui.focusedId == ctl.id);
        const bool isOn      = (ctl.flagBit != 0) && ((flags & ctl.flagBit) != 0);

        if (ctl.kind == ControlKind::TitlebarButton) {
            COLORREF bg = theme::BG_ROOT;
            COLORREF fg = theme::TEXT_SECONDARY;
            if (ctl.id == IDC_WIN_CLOSE && isHover) {
                bg = theme::DANGER_HOVER;
                fg = theme::TEXT_PRIMARY;
            } else if (isPress) {
                bg = theme::BG_PRESSED;
                fg = theme::TEXT_PRIMARY;
            } else if (isHover) {
                bg = theme::BG_HOVER;
                fg = theme::TEXT_PRIMARY;
            }

            HBRUSH brBtn = CreateSolidBrush(bg);
            FillRect(hdc, &ctl.bounds, brBtn);
            DeleteObject(brBtn);
            drawTitlebarGlyph(hdc, ctl.id, ctl.bounds, fg, ui.S(4));
        } else if (ctl.kind == ControlKind::HeroCardToggle) {
            COLORREF cardBg = isOn ? theme::ACCENT_SUBTLE : theme::BG_SURFACE;
            COLORREF cardBorder = isFocused ? theme::ACCENT
                                : (isOn ? theme::ACCENT_BORDER
                                : (isHover ? theme::BORDER_STRONG : theme::BORDER_SUBTLE));
            drawRoundSurface(hdc, ctl.bounds, radius, cardBg, cardBorder);

            int textRight = ctl.actionRect.left - ui.S(14);
            RECT rcHeroTitle{ctl.bounds.left + ui.S(16), ctl.bounds.top + ui.S(11),
                             textRight, ctl.bounds.top + ui.S(33)};
            drawTextClipped(hdc, ui.fntHeroTitle,
                            isOn ? L"Yanılsama Koruması Etkin" : L"Yanılsama Koruması Kapalı",
                            rcHeroTitle, theme::TEXT_PRIMARY, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            RECT rcHeroSub{ctl.bounds.left + ui.S(16), ctl.bounds.top + ui.S(33),
                           textRight, ctl.bounds.bottom - ui.S(10)};
            drawTextClipped(hdc, ui.fntCaption,
                            isOn ? L"Hedef süreçlere sahte görüntü ve gizleme uygulanıyor (Ctrl+Alt+L)"
                                 : L"Başlatmak için tıklayın veya Ctrl+Alt+L kısayolunu kullanın",
                            rcHeroSub, theme::TEXT_SECONDARY, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            // Sağdaki birincil aksiyon düğmesi
            COLORREF btnBg = isOn
                ? (isPress ? theme::BG_PRESSED : (isHover ? theme::BG_HOVER : theme::BG_SURFACE))
                : (isPress ? theme::ACCENT_PRESSED : (isHover ? theme::ACCENT_HOVER : theme::ACCENT));
            COLORREF btnBdr = isOn ? theme::BORDER_STRONG : btnBg;
            drawRoundSurface(hdc, ctl.actionRect, ui.S(5), btnBg, btnBdr);
            drawTextClipped(hdc, ui.fntBodyBold,
                            isOn ? L"Korumayı Durdur" : L"Korumayı Başlat",
                            ctl.actionRect, theme::TEXT_PRIMARY,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (ctl.kind == ControlKind::ModuleToggle) {
            COLORREF bg = isPress ? theme::BG_PRESSED : (isHover ? theme::BG_HOVER : theme::BG_SURFACE);
            COLORREF bdr = isFocused ? theme::ACCENT
                         : (isOn ? theme::ACCENT_BORDER : theme::BORDER_SUBTLE);
            drawRoundSurface(hdc, ctl.bounds, radius, bg, bdr);

            const int swW = ui.S(32);
            const int swH = ui.S(18);
            const int swX = ctl.bounds.right - ui.S(12) - swW;
            const int swY = ctl.bounds.top + ((ctl.bounds.bottom - ctl.bounds.top) - swH) / 2;
            RECT rcSwitch{swX, swY, swX + swW, swY + swH};

            int textRight = swX - ui.S(10);
            RECT rcTitle{ctl.bounds.left + ui.S(12), ctl.bounds.top + ui.S(6),
                         textRight, ctl.bounds.top + ui.S(24)};
            drawTextClipped(hdc, ui.fntBodyBold, ctl.label, rcTitle,
                            isOn ? theme::TEXT_PRIMARY : theme::TEXT_SECONDARY,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            RECT rcDesc{ctl.bounds.left + ui.S(12), ctl.bounds.top + ui.S(23),
                        textRight, ctl.bounds.bottom - ui.S(6)};
            drawTextClipped(hdc, ui.fntCaption, ctl.description, rcDesc,
                            theme::TEXT_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            drawToggleSwitch(hdc, rcSwitch, isOn);
        } else {
            // İkincil Eylem Düğmesi
            COLORREF bg = isPress ? theme::BG_PRESSED : (isHover ? theme::BG_HOVER : theme::BG_SURFACE);
            COLORREF bdr = isFocused ? theme::ACCENT : (isHover ? theme::BORDER_STRONG : theme::BORDER_SUBTLE);
            drawRoundSurface(hdc, ctl.bounds, radius, bg, bdr);
            drawTextClipped(hdc, ui.fntBody, ctl.label, ctl.bounds,
                            isHover ? theme::TEXT_PRIMARY : theme::TEXT_SECONDARY,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    // 7. Çerçevesiz Pencere Dış Kenar Çizgisi
    HPEN penFrame = CreatePen(PS_SOLID, 1, theme::BORDER_SUBTLE);
    HGDIOBJ oldFramePen = SelectObject(hdc, penFrame);
    HGDIOBJ oldFrameBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, 0, 0, w, h);
    SelectObject(hdc, oldFramePen);
    SelectObject(hdc, oldFrameBr);
    DeleteObject(penFrame);

    BitBlt(targetDc, 0, 0, w, h, ui.buffer.memDc, 0, 0, SRCCOPY);
}

TelemetrySnapshot captureTelemetrySnapshot(const mirage::SharedBridge& bridge) {
    TelemetrySnapshot snap{};
    const auto* shm = bridge.data();
    if (!shm) return snap;
    snap.activeFlags   = shm->activeFlags;
    snap.attachedPids  = shm->attachedPids;
    snap.gdiFrames     = shm->gdiSpoofedFrames;
    snap.dxgiFrames    = shm->dxgiSpoofedFrames;
    snap.maskedQueries = shm->maskedWindowQueries;
    snap.absorbedCmds  = shm->absorbedCommands;
    snap.cloakedScans  = shm->cloakedScans;
    snap.bmpPath       = shm->decoyBmpPath;
    return snap;
}

void pollSharedLogs(MirageGui& ui) {
    auto* shm = ui.bridge.data();
    if (!shm) return;

    bool hasNewLogs = false;
    LONG latest = shm->logWriteIndex;
    if (latest > ui.lastSeenLogSeq) {
        LONG start = (std::max)(ui.lastSeenLogSeq, latest - static_cast<LONG>(mirage::LOG_RING_CAPACITY));
        for (LONG s = start; s < latest; ++s) {
            uint32_t slot = static_cast<uint32_t>(s) % mirage::LOG_RING_CAPACITY;
            if (shm->logRing[slot].seq == static_cast<uint32_t>(s + 1)) {
                appendLog(ui.editLog, shm->logRing[slot].text);
                hasNewLogs = true;
            }
        }
        ui.lastSeenLogSeq = latest;
    }

    TelemetrySnapshot cur = captureTelemetrySnapshot(ui.bridge);
    if (hasNewLogs || cur != ui.lastSnapshot) {
        ui.lastSnapshot = cur;
        InvalidateRect(ui.hwnd, nullptr, FALSE);
    }
}

int hitTestControls(const MirageGui& ui, POINT pt) {
    for (const auto& ctl : ui.controls) {
        if (PtInRect(&ctl.bounds, pt)) {
            return ctl.id;
        }
    }
    return 0;
}

void cycleKeyboardFocus(MirageGui& ui, bool reverse) {
    std::vector<int> focusOrder;
    focusOrder.reserve(ui.controls.size());
    for (const auto& ctl : ui.controls) {
        if (ctl.kind != ControlKind::TitlebarButton) {
            focusOrder.push_back(ctl.id);
        }
    }
    if (focusOrder.empty()) return;

    auto it = std::find(focusOrder.begin(), focusOrder.end(), ui.focusedId);
    if (it == focusOrder.end()) {
        ui.focusedId = reverse ? focusOrder.back() : focusOrder.front();
    } else if (reverse) {
        ui.focusedId = (it == focusOrder.begin()) ? focusOrder.back() : *(it - 1);
    } else {
        ++it;
        ui.focusedId = (it == focusOrder.end()) ? focusOrder.front() : *it;
    }
    SetFocus(ui.hwnd);
    InvalidateRect(ui.hwnd, nullptr, FALSE);
}

// ============================================================================
// Ana Pencere Mesaj Döngüsü (WndProc)
// ============================================================================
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
        case WM_NCCALCSIZE: {
            if (wParam == TRUE) {
                return 0;
            }
            break;
        }
        case WM_NCHITTEST: {
            if (!ui) break;
            POINT pt{
                static_cast<int>(static_cast<short>(LOWORD(lParam))),
                static_cast<int>(static_cast<short>(HIWORD(lParam)))
            };
            ScreenToClient(hwnd, &pt);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            int border = ui->S(6);

            bool onLeft   = pt.x < border;
            bool onRight  = pt.x >= rc.right - border;
            bool onTop    = pt.y < border;
            bool onBottom = pt.y >= rc.bottom - border;

            if (onTop && onLeft)     return HTTOPLEFT;
            if (onTop && onRight)    return HTTOPRIGHT;
            if (onBottom && onLeft)  return HTBOTTOMLEFT;
            if (onBottom && onRight) return HTBOTTOMRIGHT;
            if (onLeft)              return HTLEFT;
            if (onRight)             return HTRIGHT;
            if (onTop)               return HTTOP;
            if (onBottom)            return HTBOTTOM;

            if (pt.y < ui->titlebarHeight && hitTestControls(*ui, pt) == 0) {
                return HTCAPTION;
            }
            return HTCLIENT;
        }
        case WM_CREATE: {
            if (!ui) return -1;
            ui->hwnd = hwnd;
            ui->dpi = getWindowDpi(hwnd);

            configureNativeWindowChrome(hwnd);

            if (!RegisterHotKey(hwnd, HOTKEY_ILLUSION_ID, MOD_CONTROL | MOD_ALT, 'L')) {
                ui->bridge.pushLog(L"UYARI", L"Ctrl+Alt+L kisayolu baska bir uygulama tarafindan kullaniliyor.");
            }
            if (!RegisterHotKey(hwnd, HOTKEY_STEALTH_ID, MOD_CONTROL | MOD_ALT, 'H')) {
                ui->bridge.pushLog(L"UYARI", L"Ctrl+Alt+H kisayolu baska bir uygulama tarafindan kullaniliyor.");
            }

            ui->brWellBg = CreateSolidBrush(theme::BG_WELL);

            const wchar_t* defaultTitle = L"Visual Studio Code - Ders_Notlari.cpp";
            auto* shm = ui->bridge.data();
            if (shm && shm->fakeWindowTitle[0] != L'\0') {
                defaultTitle = shm->fakeWindowTitle;
            } else if (shm) {
                mirage::safeCopyW(shm->fakeWindowTitle, 128, defaultTitle);
            }

            ui->editTitle = CreateWindowExW(0, L"EDIT", defaultTitle,
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                            0, 0, 100, 24, hwnd, ctlId(IDC_EDIT_TITLE), nullptr, nullptr);

            ui->comboWindows = CreateWindowExW(0, L"COMBOBOX", L"",
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                               0, 0, 100, 180, hwnd, ctlId(IDC_COMBO_WINDOWS), nullptr, nullptr);

            ui->editLog = CreateWindowExW(0, L"EDIT", L"",
                                          WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                                          0, 0, 100, 100, hwnd, ctlId(IDC_EDIT_LOG), nullptr, nullptr);

            applyDarkThemeToChildControl(ui->editTitle, L"DarkMode_Explorer");
            applyDarkThemeToChildControl(ui->comboWindows, L"DarkMode_CFD");
            applyDarkThemeToChildControl(ui->editLog, L"DarkMode_Explorer");

            createFontsForDpi(*ui);
            refreshWindowCombo(*ui);

            ZeroMemory(&ui->nid, sizeof(ui->nid));
            ui->nid.cbSize = sizeof(NOTIFYICONDATAW);
            ui->nid.hWnd = hwnd;
            ui->nid.uID = 1;
            ui->nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
            ui->nid.uCallbackMessage = WM_MIRAGE_TRAY;
            ui->nid.hIcon = ui->hAppIcon;
            mirage::safeCopyW(ui->nid.szTip, 128, L"Mirage v3.1");
            ui->trayAdded = (Shell_NotifyIconW(NIM_ADD, &ui->nid) == TRUE);

            SetTimer(hwnd, TIMER_TELEMETRY_ID, 250, nullptr);
            SetTimer(hwnd, TIMER_WATCHDOG_ID,  800, nullptr);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            layoutGui(*ui, rc.right - rc.left, rc.bottom - rc.top);
            ui->lastSnapshot = captureTelemetrySnapshot(ui->bridge);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            if (ui) {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
                mmi->ptMinTrackSize.x = ui->S(660);
                mmi->ptMinTrackSize.y = ui->S(540);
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
                InvalidateRect(hwnd, nullptr, FALSE);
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
        case WM_KEYDOWN: {
            if (!ui) break;
            if (wParam == VK_TAB) {
                bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                cycleKeyboardFocus(*ui, shift);
                return 0;
            }
            if ((wParam == VK_SPACE || wParam == VK_RETURN) && ui->focusedId != 0) {
                SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(ui->focusedId, BN_CLICKED), 0);
                return 0;
            }
            break;
        }
        case WM_KILLFOCUS: {
            if (ui && ui->focusedId != 0) {
                ui->focusedId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;
        }
        case WM_MOUSEMOVE: {
            if (!ui) break;
            POINT pt{
                static_cast<int>(static_cast<short>(LOWORD(lParam))),
                static_cast<int>(static_cast<short>(HIWORD(lParam)))
            };
            int hit = hitTestControls(*ui, pt);
            if (hit != ui->hoveredId) {
                ui->hoveredId = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE: {
            if (ui && (ui->hoveredId != 0 || ui->pressedId != 0)) {
                ui->hoveredId = 0;
                ui->pressedId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_SETCURSOR: {
            if (ui && LOWORD(lParam) == HTCLIENT && ui->hoveredId != 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            if (!ui) break;
            POINT pt{
                static_cast<int>(static_cast<short>(LOWORD(lParam))),
                static_cast<int>(static_cast<short>(HIWORD(lParam)))
            };
            int hit = hitTestControls(*ui, pt);
            if (hit != 0) {
                ui->pressedId = hit;
                if (hit != IDC_WIN_TRAY && hit != IDC_WIN_MIN && hit != IDC_WIN_CLOSE) {
                    ui->focusedId = hit;
                }
                SetFocus(hwnd);
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (ui->focusedId != 0) {
                ui->focusedId = 0;
                SetFocus(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (!ui) break;
            if (GetCapture() == hwnd) {
                ReleaseCapture();
            }
            POINT pt{
                static_cast<int>(static_cast<short>(LOWORD(lParam))),
                static_cast<int>(static_cast<short>(HIWORD(lParam)))
            };
            int hit = hitTestControls(*ui, pt);
            int firedId = (ui->pressedId != 0 && ui->pressedId == hit) ? ui->pressedId : 0;
            ui->pressedId = 0;
            InvalidateRect(hwnd, nullptr, FALSE);

            if (firedId != 0) {
                SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(firedId, BN_CLICKED), 0);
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

            if ((id == IDC_EDIT_TITLE || id == IDC_COMBO_WINDOWS) &&
                (code == EN_SETFOCUS || code == EN_KILLFOCUS || code == CBN_SETFOCUS || code == CBN_KILLFOCUS)) {
                ui->focusedId = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            auto toggleBit = [&](uint32_t bit) {
                if (!shm) return;
                atomicXorFlags(&shm->activeFlags, static_cast<LONG>(bit));
                InvalidateRect(hwnd, nullptr, FALSE);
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
                    InvalidateRect(hwnd, nullptr, FALSE);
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
                        InvalidateRect(hwnd, nullptr, FALSE);
                        ui->bridge.pushLog(L"KLON", L"Canli pencere klonlama kapatildi.");
                    } else {
                        const auto& chosen = ui->openWindows[static_cast<size_t>(sel - 1)];
                        if (!IsWindow(chosen.hwnd)) {
                            ui->bridge.pushLog(L"UYARI", L"Secilen pencere artik acik degil; liste yenileniyor.");
                            refreshWindowCombo(*ui);
                        } else {
                            shm->cloneTargetHwnd = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(chosen.hwnd));
                            atomicOrFlags(&shm->activeFlags, static_cast<LONG>(mirage::FLAG_LIVE_CLONE));
                            InvalidateRect(hwnd, nullptr, FALSE);
                            ui->bridge.pushLog(L"KLON", L"Canli klon hedefi secildi! Arka plandaki pencere yayinlaniyor.");
                        }
                    }
                }
            } else if (id == IDC_BTN_TRAY || id == IDC_WIN_TRAY) {
                ShowWindow(hwnd, SW_HIDE);
            } else if (id == IDC_WIN_MIN) {
                ShowWindow(hwnd, SW_MINIMIZE);
            } else if (id == IDM_TRAY_SHOW) {
                showAndRestoreWindow(hwnd);
            } else if (id == IDM_TRAY_EXIT || id == IDC_WIN_CLOSE) {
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
                AppendMenuW(menu, MF_STRING, IDM_TRAY_SHOW,   L"Pencereyi Göster (Ctrl+Alt+H)");
                AppendMenuW(menu, MF_STRING, IDM_TRAY_TOGGLE, L"Korumayı Aç/Kapat (Ctrl+Alt+L)");
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT,   L"Güvenli Çıkış");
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
            paintScene(*ui, hdc, rc.right - rc.left, rc.bottom - rc.top);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            if (ui) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetTextColor(hdc, theme::TEXT_PRIMARY);
                SetBkColor(hdc, theme::BG_WELL);
                return reinterpret_cast<LRESULT>(ui->brWellBg);
            }
            break;
        }
        case WM_CLOSE: {
            KillTimer(hwnd, TIMER_TELEMETRY_ID);
            KillTimer(hwnd, TIMER_WATCHDOG_ID);
            if (ui) {
                if (ui->bridge.data()) {
                    InterlockedExchange(&ui->bridge.data()->activeFlags, 0);
                    Sleep(100);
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
                ui->buffer.destroy();
                if (ui->hAppIcon) { DestroyIcon(ui->hAppIcon);  ui->hAppIcon = nullptr; }
                if (ui->brWellBg) { DeleteObject(ui->brWellBg); ui->brWellBg = nullptr; }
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

    // Kilit 1: Yönetici (Admin / runas) Yetkisi Kontrolü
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
        MessageBoxW(nullptr, errMsg, L"Mirage Yetki Hatası", MB_OK | MB_ICONWARNING);
        return 1;
    }

    // Kilit 2: SYSTEM Seviyesi Süreç Erişimi için SeDebugPrivilege Alma
    DWORD dbgErr = ERROR_SUCCESS;
    bool dbgOk = enableDebugPrivilege(dbgErr);

    // Kilit 3: Tek Örnek (Single-Instance) Mutex Kontrolü
    MutexGuard singleInstance{};
    singleInstance.handle = CreateMutexW(nullptr, TRUE, MIRAGE_MUTEX_NAME);
    if (!singleInstance.handle) {
        MessageBoxW(nullptr, L"Tek ornek kilidi (Mutex) olusturulamadi.", L"Mirage Hata", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND hExisting = FindWindowW(MIRAGE_WND_CLASS, nullptr);
        if (hExisting) {
            showAndRestoreWindow(hExisting);
        } else {
            MessageBoxW(nullptr, L"Mirage zaten calisiyor.", L"Mirage", MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    }
    singleInstance.owned = true;

    MirageGui ui{};
    ui.baseDir = getExeDir();
    ui.hAppIcon = createMirageAppIcon(64);

    if (!ui.bridge.openOrCreate(true)) {
        if (ui.hAppIcon) DestroyIcon(ui.hAppIcon);
        MessageBoxW(nullptr, L"Shared Memory IPC olusturulamadi.", L"Mirage Hata", MB_OK | MB_ICONERROR);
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
        ui.bridge.pushLog(L"HAZIR", L"Mirage v3.1 hazir (Watchdog + Inline Hook + PEB Cloak).");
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
        MessageBoxW(nullptr, L"Pencere sinifi kaydedilemedi.", L"Mirage Hata", MB_OK | MB_ICONERROR);
        return 1;
    }

    int initDpi = getWindowDpi(nullptr);
    int initW = MulDiv(740, initDpi, 96);
    int initH = MulDiv(640, initDpi, 96);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Mirage v3.1",
                                WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, initW, initH,
                                nullptr, nullptr, hInstance, &ui);
    if (!hwnd) {
        ui.bridge.close();
        if (ui.hAppIcon) DestroyIcon(ui.hAppIcon);
        MessageBoxW(nullptr, L"Ana pencere olusturulamadi.", L"Mirage Hata", MB_OK | MB_ICONERROR);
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