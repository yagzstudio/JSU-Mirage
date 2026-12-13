// JSU-MIRAGE v3.1 - Ghost Armor Hook Engine (Inline Trampoline + PEB Unlink + NT Process Cloak + DXGI + SHM Live Clone)
//
// Derleme (64-bit): g++.exe MirageHook.cpp -o ..\build\MirageHook64.dll -shared -std=c++17 -O2 -DUNICODE -D_UNICODE -static -lgdi32 -luser32
// Derleme (32-bit): g++.exe MirageHook.cpp -o ..\build\MirageHook32.dll -shared -m32 -std=c++17 -O2 -DUNICODE -D_UNICODE -static -lgdi32 -luser32

#include "MirageShared.hpp"
#include <tlhelp32.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <climits>
#include <vector>
#include <string>
#include <memory>
#include <algorithm>
#include <cwctype>

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif

namespace mirage {

// Derleyici/SDK bagimsiz sabit COM GUID tanimlari
static const GUID MIRAGE_IID_IDXGIDevice            = {0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}};
static const GUID MIRAGE_IID_IDXGIOutput1           = {0x00cddea8, 0x939b, 0x4b83, {0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc}};
static const GUID MIRAGE_IID_IDXGIResource          = {0x035f3ab4, 0x482e, 0x4e50, {0xb4, 0x1f, 0x8a, 0x7f, 0x8b, 0xd8, 0x96, 0x0b}};
static const GUID MIRAGE_IID_ID3D11Texture2D        = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};
static const GUID MIRAGE_IID_IDXGIFactory1          = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};

// ============================================================================
// 0. Global Yasam Dongusu, Session Tespiti ve Aktif Kanca Referans Koruyucu
// ============================================================================
enum EngineInitState : LONG {
    INIT_NOT_STARTED = 0,
    INIT_RUNNING     = 1,
    INIT_DONE        = 2
};

static std::atomic<LONG> g_initState{INIT_NOT_STARTED};
static std::atomic<LONG> g_shuttingDown{0};
static std::atomic<LONG> g_hooksDisabled{0};
static std::atomic<LONG> g_activeHookCalls{0};
static std::atomic<LONG> g_shutdownDone{0};

struct HookCallGuard {
    HookCallGuard() {
        g_activeHookCalls.fetch_add(1, std::memory_order_acq_rel);
    }
    ~HookCallGuard() {
        g_activeHookCalls.fetch_sub(1, std::memory_order_acq_rel);
    }
    HookCallGuard(const HookCallGuard&) = delete;
    HookCallGuard& operator=(const HookCallGuard&) = delete;
};

static bool isHooksBypassed() {
    return g_hooksDisabled.load(std::memory_order_acquire) != 0 ||
           g_shuttingDown.load(std::memory_order_acquire) != 0;
}

static bool isSession0() {
    static int cached = -1;
    if (cached == -1) {
        DWORD sessionId = 1;
        if (ProcessIdToSessionId(GetCurrentProcessId(), &sessionId)) {
            cached = (sessionId == 0) ? 1 : 0;
        } else {
            cached = 0;
        }
    }
    return cached == 1;
}

static uint64_t monotonicMs() {
    using GetTickCount64Fn = ULONGLONG(WINAPI*)();
    static GetTickCount64Fn pGtc64 = []() -> GetTickCount64Fn {
        HMODULE hK32 = GetModuleHandleA("kernel32.dll");
        return hK32 ? reinterpret_cast<GetTickCount64Fn>(GetProcAddress(hK32, "GetTickCount64")) : nullptr;
    }();
    if (pGtc64) {
        return static_cast<uint64_t>(pGtc64());
    }
    return static_cast<uint64_t>(GetTickCount());
}

static void cpuRelax() {
#if defined(__i386__) || defined(__x86_64__)
    asm volatile("pause" ::: "memory");
#else
    SwitchToThread();
#endif
}

// ============================================================================
// 0.5 MirageUI -> MirageHook Shared Memory Canli Klon Kare Protokolu
//     (Session 0 / Session 1 arasi siyah ekransiz BGRA kare aktarimi)
// ============================================================================
static constexpr uint32_t LIVE_FRAME_SHM_MAGIC    = 0x4D524C46U; // 'MRLF'
static constexpr uint32_t LIVE_FRAME_SHM_VERSION  = 1U;
static constexpr wchar_t  LIVE_FRAME_SHM_GLOBAL[] = L"Global\\JSU_MIRAGE_LIVE_FRAME_V1";
static constexpr wchar_t  LIVE_FRAME_SHM_LOCAL[]  = L"Local\\JSU_MIRAGE_LIVE_FRAME_V1";

struct LiveFrameShmHeader {
    uint32_t      magic;
    uint32_t      version;
    volatile LONG seq;          // Cift = kararli kare, tek = MirageUI yaziyor (seqlock)
    uint32_t      width;
    uint32_t      height;
    uint32_t      stride;       // Satir basina byte (>= width * 4)
    uint32_t      maxPixelBytes;
    uint64_t      timestampMs;  // GetTickCount64()
    // Hemen ardindan top-down 32-bit BGRA piksel verisi baslar
};

class LiveFrameReader {
public:
    ~LiveFrameReader() { close(); }

    void close() {
        if (view_) {
            UnmapViewOfFile(view_);
            view_ = nullptr;
        }
        if (hMap_) {
            CloseHandle(hMap_);
            hMap_ = nullptr;
        }
        mappedBytes_ = 0;
    }

    bool readFrame(std::vector<uint8_t>& outBgra, uint32_t& outW, uint32_t& outH) {
        if (!ensureMapped()) return false;
        if (mappedBytes_ <= sizeof(LiveFrameShmHeader)) return false;

        auto* hdr = reinterpret_cast<const LiveFrameShmHeader*>(view_);
        if (hdr->magic != LIVE_FRAME_SHM_MAGIC || hdr->version != LIVE_FRAME_SHM_VERSION) {
            return false;
        }

        const auto* srcBase = reinterpret_cast<const uint8_t*>(view_) + sizeof(LiveFrameShmHeader);
        const size_t availBytes = mappedBytes_ - sizeof(LiveFrameShmHeader);

        for (int attempt = 0; attempt < 3; ++attempt) {
            LONG seq1 = InterlockedCompareExchange(const_cast<volatile LONG*>(&hdr->seq), 0, 0);
            if ((seq1 & 1) != 0) {
                cpuRelax();
                continue;
            }
            std::atomic_thread_fence(std::memory_order_acquire);

            uint32_t w      = hdr->width;
            uint32_t h      = hdr->height;
            uint32_t stride = hdr->stride;
            uint64_t ts     = hdr->timestampMs;

            if (w < 16 || h < 16 || w > 7680 || h > 4320) return false;
            if (stride < w * 4U) return false;

            uint64_t totalSrc = static_cast<uint64_t>(stride) * static_cast<uint64_t>(h);
            if (totalSrc > availBytes) return false;

            // 3 saniyeden eski kareyi bayat say ve statik dekora dus
            uint64_t now = monotonicMs();
            if (ts != 0 && now > ts && (now - ts) > 3000ULL) {
                return false;
            }

            size_t tightRow = static_cast<size_t>(w) * 4U;
            size_t tightTotal = tightRow * static_cast<size_t>(h);
            if (outBgra.size() < tightTotal) {
                outBgra.resize(tightTotal);
            }

            if (stride == tightRow) {
                std::memcpy(outBgra.data(), srcBase, tightTotal);
            } else {
                for (uint32_t y = 0; y < h; ++y) {
                    std::memcpy(outBgra.data() + static_cast<size_t>(y) * tightRow,
                                srcBase + static_cast<size_t>(y) * stride,
                                tightRow);
                }
            }

            std::atomic_thread_fence(std::memory_order_acquire);
            LONG seq2 = InterlockedCompareExchange(const_cast<volatile LONG*>(&hdr->seq), 0, 0);
            if (seq1 == seq2) {
                outW = w;
                outH = h;
                return true;
            }
        }
        return false;
    }

private:
    bool ensureMapped() {
        if (view_) return true;

        uint64_t now = monotonicMs();
        if (now - lastOpenTryMs_ < 500ULL) return false;
        lastOpenTryMs_ = now;

        hMap_ = OpenFileMappingW(FILE_MAP_READ, FALSE, LIVE_FRAME_SHM_GLOBAL);
        if (!hMap_) {
            hMap_ = OpenFileMappingW(FILE_MAP_READ, FALSE, LIVE_FRAME_SHM_LOCAL);
        }
        if (!hMap_) return false;

        view_ = MapViewOfFile(hMap_, FILE_MAP_READ, 0, 0, 0);
        if (!view_) {
            CloseHandle(hMap_);
            hMap_ = nullptr;
            return false;
        }

        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(view_, &mbi, sizeof(mbi)) == 0 || mbi.RegionSize <= sizeof(LiveFrameShmHeader)) {
            close();
            return false;
        }
        mappedBytes_ = mbi.RegionSize;
        return true;
    }

    HANDLE   hMap_          = nullptr;
    void*    view_          = nullptr;
    size_t   mappedBytes_   = 0;
    uint64_t lastOpenTryMs_ = 0;
};

// ============================================================================
// 1. x64/x86 Mini Instruction Length Decoder (Mini-LDE)
//    Win11 24H2 CET (endbr64/endbr32) + RIP-relative + rel32 destekli
// ============================================================================
struct DecodedInst {
    size_t length        = 0;
    bool   isRipRelative = false;
    size_t dispOffset    = 0;
    bool   isRelBranch   = false;
    bool   isRel32       = false;
    bool   valid         = false;
};

DecodedInst decodeX86Inst(const uint8_t* code, bool is64Bit) {
    DecodedInst out{};
    size_t i = 0;
    bool operandSizeOverride = false;
    bool addressSizeOverride = false;
    uint8_t rex = 0;

    // 1. Legacy Prefixes
    while (i < 15) {
        uint8_t b = code[i];
        if (b == 0x66) { operandSizeOverride = true; ++i; }
        else if (b == 0x67) { addressSizeOverride = true; ++i; }
        else if (b == 0xF0 || b == 0xF2 || b == 0xF3 ||
                 b == 0x2E || b == 0x3E || b == 0x26 || b == 0x36 || b == 0x64 || b == 0x65) {
            ++i;
        } else {
            break;
        }
    }

    // 2. REX Prefix (x64)
    if (is64Bit && i < 15 && (code[i] & 0xF0) == 0x40) {
        rex = code[i++];
    }
    bool rexW = (rex & 0x08) != 0;

    if (i >= 15) return out;
    uint8_t op = code[i++];

    bool hasModRM = false;
    size_t immBytes = 0;

    if (op == 0x0F) {
        if (i >= 15) return out;
        uint8_t op2 = code[i++];
        if (op2 == 0x1E || // endbr64 (F3 0F 1E FA), endbr32 (F3 0F 1E FB), rdsspd/nop
            op2 == 0x1F || op2 == 0x18 ||
            (op2 >= 0x10 && op2 <= 0x17) ||
            (op2 >= 0x28 && op2 <= 0x2F) ||
            (op2 >= 0x40 && op2 <= 0x4F) ||
            op2 == 0xA3 || op2 == 0xAB || op2 == 0xAF ||
            op2 == 0xB0 || op2 == 0xB1 || op2 == 0xB3 ||
            op2 == 0xB6 || op2 == 0xB7 || op2 == 0xBB ||
            op2 == 0xBC || op2 == 0xBD || op2 == 0xBE || op2 == 0xBF ||
            op2 == 0xC0 || op2 == 0xC1) {
            hasModRM = true;
        } else if (op2 == 0xBA) {
            hasModRM = true;
            immBytes = 1;
        } else if (op2 >= 0x80 && op2 <= 0x8F) {
            // Jcc rel32 (veya 0x66 ile rel16)
            out.isRelBranch = true;
            out.isRel32     = !operandSizeOverride;
            out.dispOffset  = i;
            immBytes        = operandSizeOverride ? 2 : 4;
        } else if (op2 == 0x05 || op2 == 0x0B || op2 == 0x31 || op2 == 0xA2) {
            // syscall / ud2 / rdtsc / cpuid
        } else {
            return out;
        }
    } else {
        // 1-byte opcodes
        if ((op >= 0x50 && op <= 0x5F) || op == 0x90 || op == 0x98 || op == 0x99 ||
            op == 0xC3 || op == 0xCC || op == 0xC9 || op == 0xFC || op == 0xFD) {
            // push/pop, nop, cwde/cdq/cqo, ret, int3, leave, cld/std
        } else if (op >= 0xB0 && op <= 0xB7) {
            immBytes = 1;
        } else if (op >= 0xB8 && op <= 0xBF) {
            immBytes = rexW ? 8 : (operandSizeOverride ? 2 : 4);
        } else if (op == 0x68 || op == 0x05 || op == 0x0D || op == 0x15 || op == 0x1D ||
                   op == 0x25 || op == 0x2D || op == 0x35 || op == 0x3D || op == 0xA9) {
            immBytes = operandSizeOverride ? 2 : 4;
        } else if (op == 0xE8 || op == 0xE9) {
            out.isRelBranch = true;
            out.isRel32     = !operandSizeOverride;
            out.dispOffset  = i;
            immBytes        = operandSizeOverride ? 2 : 4;
        } else if (op == 0x6A || op == 0xCD || op == 0x04 || op == 0x0C || op == 0x14 ||
                   op == 0x1C || op == 0x24 || op == 0x2C || op == 0x34 || op == 0x3C || op == 0xA8) {
            immBytes = 1;
        } else if (op == 0xEB || (op >= 0x70 && op <= 0x7F) || (op >= 0xE0 && op <= 0xE3)) {
            out.isRelBranch = true;
            out.isRel32     = false;
            immBytes        = 1;
        } else if (op >= 0xA0 && op <= 0xA3) {
            // mov al/ax/eax/rax, moffs
            immBytes = is64Bit ? (addressSizeOverride ? 4 : 8) : (addressSizeOverride ? 2 : 4);
        } else if (op == 0xC2) {
            immBytes = 2;
        } else if (op == 0xC8) {
            immBytes = 3;
        } else if ((op <= 0x3B && (op & 0x07) <= 0x03) ||
                   (op >= 0x84 && op <= 0x8F) ||
                   (op >= 0xD0 && op <= 0xD3) ||
                   (is64Bit && op == 0x63) ||
                   op == 0xFE || op == 0xFF) {
            hasModRM = true;
        } else if (op == 0x6B || op == 0x80 || op == 0x82 || op == 0x83 ||
                   op == 0xC0 || op == 0xC1 || op == 0xC6) {
            hasModRM = true;
            immBytes = 1;
        } else if (op == 0x69 || op == 0x81 || op == 0xC7) {
            hasModRM = true;
            immBytes = operandSizeOverride ? 2 : 4;
        } else if (op == 0xF6 || op == 0xF7) {
            hasModRM = true;
            if (i < 15) {
                uint8_t regField = (code[i] >> 3) & 0x07;
                if (regField == 0 || regField == 1) {
                    immBytes = (op == 0xF6) ? 1 : (operandSizeOverride ? 2 : 4);
                }
            }
        } else {
            return out;
        }
    }

    if (hasModRM) {
        if (i >= 15) return out;
        uint8_t modrm = code[i++];
        uint8_t mod = (modrm >> 6) & 0x03;
        uint8_t rm  = modrm & 0x07;

        if (mod != 3) {
            bool hasDisp32 = false;
            bool hasDisp16 = false;
            bool hasDisp8  = (mod == 1);

            if (addressSizeOverride && !is64Bit) {
                if (mod == 0 && rm == 6) hasDisp16 = true;
                else if (mod == 2) hasDisp16 = true;
            } else {
                if (rm == 4) {
                    // SIB byte
                    if (i >= 15) return out;
                    uint8_t sib = code[i++];
                    uint8_t base = sib & 0x07;
                    if (mod == 0 && base == 5) hasDisp32 = true;
                } else if (mod == 0 && rm == 5) {
                    hasDisp32 = true;
                    if (is64Bit) {
                        out.isRipRelative = true;
                        out.dispOffset = i;
                    }
                }
                if (mod == 2) hasDisp32 = true;
            }

            if (hasDisp8)  i += 1;
            if (hasDisp16) i += 2;
            if (hasDisp32) i += 4;
        }
    }

    i += immBytes;
    if (i > 15) return out;
    out.length = i;
    out.valid = true;
    return out;
}

bool equalsIgnoreCaseW(const wchar_t* a, size_t aChars, const wchar_t* bNullTerm) {
    if (!a || !bNullTerm) return false;
    size_t bLen = wcslen(bNullTerm);
    if (aChars != bLen) return false;
    for (size_t i = 0; i < aChars; ++i) {
        if (std::towlower(a[i]) != std::towlower(bNullTerm[i])) return false;
    }
    return true;
}

bool equalsIgnoreCaseA(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (std::towlower(static_cast<unsigned char>(*a)) !=
            std::towlower(static_cast<unsigned char>(*b))) {
            return false;
        }
        ++a;
        ++b;
    }
    return (*a == '\0' && *b == '\0');
}

// ============================================================================
// 2. Cekirdek Kanca Yoneticisi (Inline Trampoline + Stub Takibi + IAT + COM VTable)
// ============================================================================
class HookManager {
public:
    struct SlotRecord {
        void** slot;
        void*  orig;
        void*  hook;
    };

    struct InlineRecord {
        uint8_t* targetFunc;
        uint8_t* trampoline;
        uint8_t  savedBytes[32];
        size_t   patchLen;
    };

    HookManager() { InitializeCriticalSection(&cs_); }
    ~HookManager() { DeleteCriticalSection(&cs_); }

    // Makine kodu seviyesinde Inline Trampoline Hook kurar (stub zincirlerini takip eder)
    bool installInlineHook(const char* dllName, const char* funcName,
                           void* hookFunc, void** outTrampoline) {
        if (!dllName || !funcName || !hookFunc) return false;

        HMODULE hMod = GetModuleHandleA(dllName);
        if (!hMod) hMod = LoadLibraryA(dllName);
        if (!hMod) return false;

        auto* rawTarget = reinterpret_cast<uint8_t*>(GetProcAddress(hMod, funcName));
        if (!rawTarget) return false;

        // gdi32.dll -> gdi32full.dll gibi E9 / FF 25 / 48 FF 25 stub yonlendirmelerini takip et
        uint8_t* target = resolveJumpStub(rawTarget);
        if (!target || !isExecutableAddress(target)) return false;

        EnterCriticalSection(&cs_);

        // Ayni hedef daha once kancalandiysa mevcut trampoline'i dondur
        for (const auto& existing : inlinePatches_) {
            if (existing.targetFunc == target) {
                if (outTrampoline) *outTrampoline = existing.trampoline;
                LeaveCriticalSection(&cs_);
                return true;
            }
        }

        constexpr bool is64 = (sizeof(void*) == 8);
        constexpr size_t minPatchBytes = is64 ? 14 : 5;

        // Prolog komutlarini sinirlarindan ayirmadan topla
        size_t totalLen = 0;
        std::vector<DecodedInst> insts;
        while (totalLen < minPatchBytes) {
            DecodedInst inst = decodeX86Inst(target + totalLen, is64);
            if (!inst.valid || (inst.isRelBranch && !inst.isRel32) || (totalLen + inst.length) > 28) {
                LeaveCriticalSection(&cs_);
                return false;
            }
            insts.push_back(inst);
            totalLen += inst.length;
        }

        uint8_t* tramp = allocNearExecutable(target, 64);
        if (!tramp) {
            LeaveCriticalSection(&cs_);
            return false;
        }

        // Calinan baytlari trampoline'e kopyala ve RIP-relative / rel32 komutlari yeniden adresle
        std::memcpy(tramp, target, totalLen);
        size_t cursor = 0;
        for (const auto& inst : insts) {
            if ((is64 && inst.isRipRelative) || (inst.isRelBranch && inst.isRel32)) {
                int32_t oldDisp = 0;
                std::memcpy(&oldDisp, target + cursor + inst.dispOffset, sizeof(oldDisp));
                uintptr_t absAddr = reinterpret_cast<uintptr_t>(target + cursor + inst.length) +
                                    static_cast<intptr_t>(oldDisp);
                int64_t newDisp = static_cast<int64_t>(absAddr) -
                                  static_cast<int64_t>(reinterpret_cast<uintptr_t>(tramp + cursor + inst.length));
                if (newDisp < INT32_MIN || newDisp > INT32_MAX) {
                    VirtualFree(tramp, 0, MEM_RELEASE);
                    LeaveCriticalSection(&cs_);
                    return false;
                }
                int32_t relFixed = static_cast<int32_t>(newDisp);
                std::memcpy(tramp + cursor + inst.dispOffset, &relFixed, sizeof(relFixed));
            }
            cursor += inst.length;
        }

        // Trampoline sonuna orijinal fonksiyonun devam adresine ziplama yaz
        writeAbsoluteJump(tramp + totalLen, target + totalLen);
        FlushInstructionCache(GetCurrentProcess(), tramp, 64);

        DWORD trampOldProt = 0;
        VirtualProtect(tramp, 64, PAGE_EXECUTE_READ, &trampOldProt);

        // Yama oncesi outTrampoline'i yayinla (yaris durumunda kanca nullptr gormesin)
        void* prevOut = outTrampoline ? *outTrampoline : nullptr;
        if (outTrampoline) {
            InterlockedExchangePointer(outTrampoline, tramp);
        }

        InlineRecord rec{};
        rec.targetFunc = target;
        rec.trampoline = tramp;
        rec.patchLen   = totalLen;
        std::memcpy(rec.savedBytes, target, totalLen);

        // Orijinal fonksiyonun basini kendi kanca fonksiyonumuza yonlendir
        DWORD oldProt = 0;
        if (!VirtualProtect(target, totalLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
            if (outTrampoline) InterlockedExchangePointer(outTrampoline, prevOut);
            VirtualFree(tramp, 0, MEM_RELEASE);
            LeaveCriticalSection(&cs_);
            return false;
        }
        writeAbsoluteJump(target, hookFunc);
        for (size_t k = minPatchBytes; k < totalLen; ++k) {
            target[k] = 0x90; // NOP padding
        }
        VirtualProtect(target, totalLen, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), target, totalLen);

        inlinePatches_.push_back(rec);
        LeaveCriticalSection(&cs_);
        return true;
    }

    size_t installIatHook(const char* targetDllName, const char* targetFuncName,
                          void* hookFunc, void** outOriginalFunc) {
        if (!targetDllName || !targetFuncName || !hookFunc) return 0;

        HMODULE hTargetDll = GetModuleHandleA(targetDllName);
        if (!hTargetDll) hTargetDll = LoadLibraryA(targetDllName);
        if (!hTargetDll) return 0;

        void* realProc = reinterpret_cast<void*>(GetProcAddress(hTargetDll, targetFuncName));
        if (!realProc) return 0;

        // Yama oncesi orijinal fonksiyonu yayinla
        if (outOriginalFunc && *outOriginalFunc == nullptr) {
            InterlockedCompareExchangePointer(outOriginalFunc, realProc, nullptr);
        }

        size_t patchedCount = 0;
        HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
        if (hSnap == INVALID_HANDLE_VALUE) return 0;

        EnterCriticalSection(&cs_);
        MODULEENTRY32W me{};
        me.dwSize = sizeof(MODULEENTRY32W);
        if (Module32FirstW(hSnap, &me)) {
            do {
                if (me.hModule == selfModule_) continue;
                patchedCount += patchModuleIatLocked(me.hModule, targetDllName, targetFuncName, realProc, hookFunc);
            } while (Module32NextW(hSnap, &me));
        }
        LeaveCriticalSection(&cs_);

        CloseHandle(hSnap);
        return patchedCount;
    }

    bool installVTableHook(void* comInterfacePtr, size_t methodIndex,
                           void* hookFunc, void** outOriginalFunc) {
        if (!comInterfacePtr || !hookFunc) return false;
        void** vtable = *reinterpret_cast<void***>(comInterfacePtr);
        if (!vtable || !isReadableAddress(&vtable[methodIndex])) return false;

        EnterCriticalSection(&cs_);

        void** slot = &vtable[methodIndex];
        if (*slot == hookFunc) {
            LeaveCriticalSection(&cs_);
            return true;
        }

        void* currentFn = *slot;
        // Yama oncesi orijinal metot adresini yayinla (race condition onleme)
        if (outOriginalFunc && *outOriginalFunc == nullptr) {
            InterlockedCompareExchangePointer(outOriginalFunc, currentFn, nullptr);
        }

        DWORD oldProtect = 0;
        if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
            LeaveCriticalSection(&cs_);
            return false;
        }

        void* orig = InterlockedExchangePointer(slot, hookFunc);
        VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);

        if (outOriginalFunc && *outOriginalFunc == nullptr) {
            InterlockedCompareExchangePointer(outOriginalFunc, orig, nullptr);
        }
        vtablePatches_.push_back({slot, orig, hookFunc});

        LeaveCriticalSection(&cs_);
        return true;
    }

    // Use-After-Free korumali kaldirma: aktif thread'ler bitmeden trampoline silinmez
    void uninstallAll(bool processTerminating = false) {
        g_hooksDisabled.store(1, std::memory_order_release);
        if (processTerminating) {
            return;
        }

        std::vector<uint8_t*> trampolinesToFree;

        EnterCriticalSection(&cs_);

        for (auto it = vtablePatches_.rbegin(); it != vtablePatches_.rend(); ++it) {
            if (isReadableAddress(it->slot) && *it->slot == it->hook) {
                DWORD oldProtect = 0;
                if (VirtualProtect(it->slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
                    InterlockedExchangePointer(it->slot, it->orig);
                    VirtualProtect(it->slot, sizeof(void*), oldProtect, &oldProtect);
                }
            }
        }
        vtablePatches_.clear();

        for (auto it = iatPatches_.rbegin(); it != iatPatches_.rend(); ++it) {
            if (isReadableAddress(it->slot) && *it->slot == it->hook) {
                DWORD oldProtect = 0;
                if (VirtualProtect(it->slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
                    InterlockedExchangePointer(it->slot, it->orig);
                    VirtualProtect(it->slot, sizeof(void*), oldProtect, &oldProtect);
                }
            }
        }
        iatPatches_.clear();

        for (auto it = inlinePatches_.rbegin(); it != inlinePatches_.rend(); ++it) {
            if (isExecutableAddress(it->targetFunc)) {
                DWORD oldProt = 0;
                if (VirtualProtect(it->targetFunc, it->patchLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
                    std::memcpy(it->targetFunc, it->savedBytes, it->patchLen);
                    VirtualProtect(it->targetFunc, it->patchLen, oldProt, &oldProt);
                    FlushInstructionCache(GetCurrentProcess(), it->targetFunc, it->patchLen);
                }
            }
            if (it->trampoline) {
                trampolinesToFree.push_back(it->trampoline);
            }
        }
        inlinePatches_.clear();

        LeaveCriticalSection(&cs_);

        // Kanca icinden gecen tum thread'lerin cikmasini bekle (en fazla ~800ms)
        bool drained = false;
        for (int waitIter = 0; waitIter < 80; ++waitIter) {
            if (g_activeHookCalls.load(std::memory_order_acquire) == 0) {
                drained = true;
                break;
            }
            Sleep(10);
        }

        if (drained) {
            // Trampoline'in son ziplama komutunu bitiren thread'ler icin ek guvenlik payi
            Sleep(100);
            if (g_activeHookCalls.load(std::memory_order_acquire) == 0) {
                for (uint8_t* tramp : trampolinesToFree) {
                    VirtualFree(tramp, 0, MEM_RELEASE);
                }
            }
        }
        // Not: Hala kanca/trampoline icinde bloke bir thread varsa (orn. AcquireNextFrame bekleyen),
        // hedef sureci UAF ile cokertmemek icin trampoline sayfasi bilincli olarak serbest birakilmaz.
    }

    void setSelfModule(HMODULE hMod) { selfModule_ = hMod; }
    HMODULE selfModule() const { return selfModule_; }

private:
    static bool isExecutableAddress(const void* ptr) {
        if (!ptr) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(ptr, &mbi, sizeof(mbi)) == 0) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
        DWORD p = mbi.Protect & 0xFF;
        return (p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ ||
                p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY);
    }

    static bool isReadableAddress(const void* ptr) {
        if (!ptr) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(ptr, &mbi, sizeof(mbi)) == 0) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
        return true;
    }

    static uint8_t* resolveJumpStub(uint8_t* addr) {
        if (!addr) return nullptr;
        uint8_t* cur = addr;

        for (int depth = 0; depth < 8; ++depth) {
            if (!isExecutableAddress(cur)) break;

            uint8_t* p = cur;
            // Opsiyonel Win11 24H2 CET (endbr64/endbr32) veya x86 hotpatch NOP (mov edi, edi)
            if (p[0] == 0xF3 && p[1] == 0x0F && p[2] == 0x1E && (p[3] == 0xFA || p[3] == 0xFB)) {
                p += 4;
            } else if (sizeof(void*) == 4 && p[0] == 0x8B && p[1] == 0xFF) {
                p += 2;
            }

            uint8_t* next = nullptr;
            if (p[0] == 0xE9) {
                // jmp rel32
                int32_t rel = 0;
                std::memcpy(&rel, p + 1, sizeof(rel));
                next = p + 5 + rel;
            } else if (p[0] == 0xEB) {
                // jmp rel8
                int8_t rel = static_cast<int8_t>(p[1]);
                next = p + 2 + rel;
            } else if constexpr (sizeof(void*) == 8) {
                if (p[0] == 0xFF && p[1] == 0x25) {
                    // jmp qword ptr [rip + disp32]
                    int32_t disp = 0;
                    std::memcpy(&disp, p + 2, sizeof(disp));
                    uint8_t* slotAddr = p + 6 + disp;
                    if (isReadableAddress(slotAddr)) {
                        std::memcpy(&next, slotAddr, sizeof(next));
                    }
                } else if (p[0] == 0x48 && p[1] == 0xFF && p[2] == 0x25) {
                    // rex.w jmp qword ptr [rip + disp32]
                    int32_t disp = 0;
                    std::memcpy(&disp, p + 3, sizeof(disp));
                    uint8_t* slotAddr = p + 7 + disp;
                    if (isReadableAddress(slotAddr)) {
                        std::memcpy(&next, slotAddr, sizeof(next));
                    }
                }
            } else {
                if (p[0] == 0xFF && p[1] == 0x25) {
                    // x86: jmp dword ptr [imm32]
                    uintptr_t slotPtr = 0;
                    std::memcpy(&slotPtr, p + 2, sizeof(slotPtr));
                    auto* slotAddr = reinterpret_cast<const void*>(slotPtr);
                    if (isReadableAddress(slotAddr)) {
                        std::memcpy(&next, slotAddr, sizeof(next));
                    }
                }
            }

            if (!next || next == cur || !isExecutableAddress(next)) {
                break;
            }
            cur = next;
        }
        return cur;
    }

    static uint8_t* allocNearExecutable(void* target, size_t size) {
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        uintptr_t base = reinterpret_cast<uintptr_t>(target);
        uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;

        if constexpr (sizeof(void*) == 8) {
            // RIP-relative uyumlulugu icin hedef DLL'in +-1GB yakininda bellek ara
            for (uintptr_t offset = gran; offset < 0x38000000ULL; offset += gran) {
                if (base > offset) {
                    uintptr_t candLow = (base - offset) & ~(gran - 1);
                    if (candLow >= 0x10000) {
                        void* p = VirtualAlloc(reinterpret_cast<void*>(candLow),
                                               size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                        if (p) return static_cast<uint8_t*>(p);
                    }
                }
                if (UINTPTR_MAX - base > offset) {
                    uintptr_t candHigh = (base + offset) & ~(gran - 1);
                    void* p = VirtualAlloc(reinterpret_cast<void*>(candHigh),
                                           size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                    if (p) return static_cast<uint8_t*>(p);
                }
            }
        }
        return static_cast<uint8_t*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    }

    static void writeAbsoluteJump(uint8_t* dst, void* targetAddr) {
        if constexpr (sizeof(void*) == 8) {
            // FF 25 00 00 00 00 [8-byte address] (14 bytes, hicbir yazmaci bozmaz)
            dst[0] = 0xFF;
            dst[1] = 0x25;
            dst[2] = 0x00;
            dst[3] = 0x00;
            dst[4] = 0x00;
            dst[5] = 0x00;
            uint64_t addr = reinterpret_cast<uint64_t>(targetAddr);
            std::memcpy(dst + 6, &addr, sizeof(addr));
        } else {
            // E9 [rel32] (5 bytes)
            dst[0] = 0xE9;
            int32_t rel = static_cast<int32_t>(
                reinterpret_cast<uintptr_t>(targetAddr) - (reinterpret_cast<uintptr_t>(dst) + 5));
            std::memcpy(dst + 1, &rel, sizeof(rel));
        }
    }

    size_t patchModuleIatLocked(HMODULE hMod, const char* targetDllName,
                                const char* targetFuncName, void* realProc, void* hookFunc) {
        auto* base = reinterpret_cast<uint8_t*>(hMod);
        if (!isReadableAddress(base)) return 0;

        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
        if (dos->e_lfanew <= 0 || dos->e_lfanew > 0x100000) return 0;

        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        if (!isReadableAddress(nt) || nt->Signature != IMAGE_NT_SIGNATURE) return 0;

        IMAGE_DATA_DIRECTORY importDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (importDir.VirtualAddress == 0 || importDir.Size == 0) return 0;

        auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + importDir.VirtualAddress);
        size_t count = 0;

        for (; isReadableAddress(desc) && desc->Name != 0; ++desc) {
            const char* dllName = reinterpret_cast<const char*>(base + desc->Name);
            if (!isReadableAddress(dllName) || !equalsIgnoreCaseA(dllName, targetDllName)) continue;

            auto* origThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(
                base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
            auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);

            for (; isReadableAddress(origThunk) && isReadableAddress(iatThunk) &&
                   origThunk->u1.AddressOfData != 0; ++origThunk, ++iatThunk) {
                bool match = false;
                if (!(origThunk->u1.Ordinal & IMAGE_ORDINAL_FLAG)) {
                    auto* impByName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                        base + origThunk->u1.AddressOfData);
                    if (isReadableAddress(impByName) && std::strcmp(impByName->Name, targetFuncName) == 0) {
                        match = true;
                    }
                } else if (reinterpret_cast<void*>(iatThunk->u1.Function) == realProc) {
                    match = true;
                }

                if (match) {
                    void** slot = reinterpret_cast<void**>(&iatThunk->u1.Function);
                    if (*slot == hookFunc) continue;
                    DWORD oldProtect = 0;
                    if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
                        void* prev = InterlockedExchangePointer(slot, hookFunc);
                        VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
                        iatPatches_.push_back({slot, prev, hookFunc});
                        ++count;
                    }
                }
            }
        }
        return count;
    }

    CRITICAL_SECTION          cs_{};
    HMODULE                   selfModule_ = nullptr;
    std::vector<InlineRecord> inlinePatches_;
    std::vector<SlotRecord>   vtablePatches_;
    std::vector<SlotRecord>   iatPatches_;
};

// ============================================================================
// 3. Ortak Goruntu Birlestirici (DecoyCompositor: SHM Live Clone + BMP + Saat HUD)
// ============================================================================
class DecoyCompositor {
public:
    using RawBitBltFn     = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, DWORD);
    using RawStretchBltFn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);

    DecoyCompositor() { InitializeCriticalSection(&cs_); }
    ~DecoyCompositor() {
        EnterCriticalSection(&cs_);
        liveShmReader_.close();
        release();
        LeaveCriticalSection(&cs_);
        DeleteCriticalSection(&cs_);
    }

    void setRawGdi(RawBitBltFn bb, RawStretchBltFn sb) {
        rawBitBlt_ = bb;
        rawStretchBlt_ = sb;
    }

    void lock() { EnterCriticalSection(&cs_); }
    void unlock() { LeaveCriticalSection(&cs_); }

    HDC dc() const { return memDc_; }
    const uint8_t* bgraPixels() const { return static_cast<const uint8_t*>(dibBits_); }
    int width() const { return width_; }
    int height() const { return height_; }

    void shutdownResources() {
        lock();
        liveShmReader_.close();
        release();
        unlock();
    }

    bool renderFrame(int w, int h, const SharedControlBlock* shm, SharedBridge* logBridge = nullptr) {
        if (w <= 0 || h <= 0) return false;

        // Shared memory string'ini yerel tampona guvenle kopyala
        wchar_t pathBuf[MAX_PATH]{};
        if (shm && shm->decoyBmpPath[0] != L'\0') {
            std::wcsncpy(pathBuf, shm->decoyBmpPath, MAX_PATH - 1);
            pathBuf[MAX_PATH - 1] = L'\0';
        }
        std::wstring bmpPath(pathBuf);

        LONG flags = shm ? shm->activeFlags : 0;
        bool cloneEnabled = ((flags & FLAG_LIVE_CLONE) != 0);
        HWND targetWnd = (cloneEnabled && shm && shm->cloneTargetHwnd != 0)
            ? reinterpret_cast<HWND>(static_cast<uintptr_t>(shm->cloneTargetHwnd))
            : nullptr;

        if (!memDc_ || !hDib_ || width_ != w || height_ != h) {
            release();
            if (!allocateDib(w, h)) return false;
            cachedBmpPath_.clear();
            hasStaticBase_ = false;
            lastClockStamp_ = -1;
        }

        bool renderedLive = false;

        if (cloneEnabled) {
            // 1. Oncelik: MirageUI tarafindan yakalanip Shared Memory ile aktarilan BGRA karesi
            //    (Session 0 servislerinde PrintWindow siyah dondugu icin tek guvenilir yol budur)
            uint32_t shmW = 0;
            uint32_t shmH = 0;
            if (liveShmReader_.readFrame(shmScratch_, shmW, shmH)) {
                if (static_cast<int>(shmW) == w && static_cast<int>(shmH) == h) {
                    std::memcpy(dibBits_, shmScratch_.data(),
                                static_cast<size_t>(w) * static_cast<size_t>(h) * 4U);
                } else {
                    BITMAPINFO srcBmi{};
                    srcBmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
                    srcBmi.bmiHeader.biWidth       = static_cast<LONG>(shmW);
                    srcBmi.bmiHeader.biHeight      = -static_cast<LONG>(shmH); // top-down
                    srcBmi.bmiHeader.biPlanes      = 1;
                    srcBmi.bmiHeader.biBitCount    = 32;
                    srcBmi.bmiHeader.biCompression = BI_RGB;

                    SetStretchBltMode(memDc_, HALFTONE);
                    SetBrushOrgEx(memDc_, 0, 0, nullptr);
                    StretchDIBits(memDc_, 0, 0, w, h,
                                  0, 0, static_cast<int>(shmW), static_cast<int>(shmH),
                                  shmScratch_.data(), &srcBmi, DIB_RGB_COLORS, SRCCOPY);
                }
                forceOpaqueAlpha(w, h);
                renderedLive = true;
                hasStaticBase_ = false;
                lastClockStamp_ = -1;
            } else if (isSession0()) {
                // Session 0 icinden Session 1 penceresine PrintWindow atmak siyah ekran doner; atla
                if (!loggedSession0CloneNote_ && logBridge) {
                    loggedSession0CloneNote_ = true;
                    logBridge->pushLog(L"BILGI", L"Session 0 canli klon SHM akisi bekliyor (PrintWindow devre disi).");
                }
            } else if (targetWnd && IsWindow(targetWnd) && !IsIconic(targetWnd)) {
                // 2. Yedek (yalnizca etkilesimli Session >= 1): PrintWindow + siyah ekran dogrulamasi
                RECT wrc{};
                if (GetWindowRect(targetWnd, &wrc)) {
                    int winW = wrc.right - wrc.left;
                    int winH = wrc.bottom - wrc.top;
                    if (winW > 16 && winH > 16 && winW <= 7680 && winH <= 4320) {
                        HDC wndDc = CreateCompatibleDC(memDc_);
                        if (wndDc) {
                            BITMAPINFO wBmi{};
                            wBmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
                            wBmi.bmiHeader.biWidth       = winW;
                            wBmi.bmiHeader.biHeight      = -winH;
                            wBmi.bmiHeader.biPlanes      = 1;
                            wBmi.bmiHeader.biBitCount    = 32;
                            wBmi.bmiHeader.biCompression = BI_RGB;

                            void* wBits = nullptr;
                            HBITMAP wndBmp = CreateDIBSection(wndDc, &wBmi, DIB_RGB_COLORS, &wBits, nullptr, 0);
                            if (wndBmp && wBits) {
                                HGDIOBJ oldW = SelectObject(wndDc, wndBmp);

                                BOOL printed = PrintWindow(targetWnd, wndDc, PW_RENDERFULLCONTENT);
                                if (!printed) printed = PrintWindow(targetWnd, wndDc, 0);
                                GdiFlush();

                                if (printed && !isFrameAllBlack(static_cast<const uint32_t*>(wBits), winW, winH)) {
                                    SetStretchBltMode(memDc_, HALFTONE);
                                    SetBrushOrgEx(memDc_, 0, 0, nullptr);
                                    if (rawStretchBlt_) {
                                        rawStretchBlt_(memDc_, 0, 0, w, h, wndDc, 0, 0, winW, winH, SRCCOPY);
                                    } else {
                                        StretchBlt(memDc_, 0, 0, w, h, wndDc, 0, 0, winW, winH, SRCCOPY);
                                    }
                                    forceOpaqueAlpha(w, h);
                                    renderedLive = true;
                                    hasStaticBase_ = false;
                                    lastClockStamp_ = -1;
                                }
                                SelectObject(wndDc, oldW);
                            }
                            if (wndBmp) DeleteObject(wndBmp);
                            DeleteDC(wndDc);
                        }
                    }
                }
            }
        }

        if (!renderedLive) {
            if (!hasStaticBase_ || cachedBmpPath_ != bmpPath) {
                buildStaticBase(w, h, bmpPath);
                cachedBmpPath_ = bmpPath;
                hasStaticBase_ = true;
                lastClockStamp_ = -1;
            }
        }

        if ((flags & FLAG_LIVE_CLOCK_HUD) != 0 && w >= 200 && h >= 100) {
            SYSTEMTIME st{};
            GetLocalTime(&st);
            int clockStamp = (static_cast<int>(st.wDay) << 16) |
                             (static_cast<int>(st.wHour) << 8) |
                             static_cast<int>(st.wMinute);
            if (renderedLive || clockStamp != lastClockStamp_) {
                drawClockHud(w, h, st);
                lastClockStamp_ = clockStamp;
            }
        }

        GdiFlush();
        return true;
    }

private:
    static bool isFrameAllBlack(const uint32_t* px, int w, int h) {
        if (!px || w <= 0 || h <= 0) return true;
        // 64 ornek nokta kontrolu (tamamen siyah PrintWindow yakalamasini reddet)
        int stepX = std::max(1, w / 8);
        int stepY = std::max(1, h / 8);
        for (int y = stepY / 2; y < h; y += stepY) {
            for (int x = stepX / 2; x < w; x += stepX) {
                if ((px[static_cast<size_t>(y) * w + x] & 0x00FFFFFFU) != 0) {
                    return false;
                }
            }
        }
        return true;
    }

    void forceOpaqueAlpha(int w, int h) {
        auto* px = static_cast<uint32_t*>(dibBits_);
        size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
        for (size_t i = 0; i < count; ++i) {
            px[i] |= 0xFF000000U;
        }
    }

    bool allocateDib(int w, int h) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = w;
        bmi.bmiHeader.biHeight      = -h;
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        memDc_ = CreateCompatibleDC(nullptr);
        hDib_  = CreateDIBSection(memDc_, &bmi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);

        if (!memDc_ || !hDib_ || !dibBits_) {
            release();
            return false;
        }
        oldBmp_ = SelectObject(memDc_, hDib_);
        width_  = w;
        height_ = h;
        return true;
    }

    void buildStaticBase(int w, int h, const std::wstring& bmpPath) {
        bool loaded = false;
        if (!bmpPath.empty()) {
            HBITMAP fileBmp = static_cast<HBITMAP>(
                LoadImageW(nullptr, bmpPath.c_str(), IMAGE_BITMAP, w, h, LR_LOADFROMFILE));
            if (fileBmp) {
                HDC tmpDc = CreateCompatibleDC(memDc_);
                if (tmpDc) {
                    HGDIOBJ oldTmp = SelectObject(tmpDc, fileBmp);
                    if (rawBitBlt_) {
                        rawBitBlt_(memDc_, 0, 0, w, h, tmpDc, 0, 0, SRCCOPY);
                    } else {
                        BitBlt(memDc_, 0, 0, w, h, tmpDc, 0, 0, SRCCOPY);
                    }
                    SelectObject(tmpDc, oldTmp);
                    DeleteDC(tmpDc);
                    loaded = true;
                }
                DeleteObject(fileBmp);
            }
        }

        if (!loaded) {
            RECT full{0, 0, w, h};
            HBRUSH bg = CreateSolidBrush(RGB(28, 30, 36));
            FillRect(memDc_, &full, bg);
            DeleteObject(bg);

            RECT topBar{0, 0, w, 34};
            HBRUSH topBr = CreateSolidBrush(RGB(20, 22, 28));
            FillRect(memDc_, &topBar, topBr);
            DeleteObject(topBr);

            RECT taskBar{0, h - 40, w, h};
            HBRUSH tbBr = CreateSolidBrush(RGB(16, 20, 27));
            FillRect(memDc_, &taskBar, tbBr);
            DeleteObject(tbBr);

            SetBkMode(memDc_, TRANSPARENT);
            SetTextColor(memDc_, RGB(175, 215, 250));
            RECT codeRc{52, 62, w - 52, h - 62};
            DrawTextW(memDc_,
                      L"// JSU-MIRAGE v3.1 Ghost Armor Workstation\r\n"
                      L"#include <iostream>\r\n#include <vector>\r\n#include <algorithm>\r\n\r\n"
                      L"int main() {\r\n"
                      L"    std::vector<int> dataset = { 12, 45, 78, 91, 104 };\r\n"
                      L"    std::sort(dataset.begin(), dataset.end());\r\n"
                      L"    for (int val : dataset) {\r\n"
                      L"        std::cout << \"Processed: \" << val << \"\\n\";\r\n"
                      L"    }\r\n"
                      L"    return 0;\r\n"
                      L"}",
                      -1, &codeRc, DT_LEFT | DT_TOP | DT_WORDBREAK);
        }

        forceOpaqueAlpha(w, h);
    }

    void drawClockHud(int w, int h, const SYSTEMTIME& st) {
        wchar_t buf[64];
        wsprintfW(buf, L"%02u:%02u\r\n%02u.%02u.%04u",
                  st.wHour, st.wMinute, st.wDay, st.wMonth, st.wYear);

        RECT rcClock{w - 115, h - 38, w - 12, h - 2};
        HBRUSH bg = CreateSolidBrush(RGB(16, 20, 27));
        FillRect(memDc_, &rcClock, bg);
        DeleteObject(bg);

        SetBkMode(memDc_, TRANSPARENT);
        SetTextColor(memDc_, RGB(235, 242, 250));
        DrawTextW(memDc_, buf, -1, &rcClock, DT_RIGHT | DT_VCENTER);

        auto* px = static_cast<uint32_t*>(dibBits_);
        for (int y = std::max(0, h - 40); y < h; ++y) {
            for (int x = std::max(0, w - 120); x < w; ++x) {
                px[static_cast<size_t>(y) * w + x] |= 0xFF000000U;
            }
        }
    }

    void release() {
        if (memDc_) {
            if (oldBmp_) SelectObject(memDc_, oldBmp_);
            DeleteDC(memDc_);
            memDc_ = nullptr;
            oldBmp_ = nullptr;
        }
        if (hDib_) {
            DeleteObject(hDib_);
            hDib_ = nullptr;
        }
        dibBits_ = nullptr;
        width_ = 0;
        height_ = 0;
        hasStaticBase_ = false;
        lastClockStamp_ = -1;
    }

    CRITICAL_SECTION     cs_{};
    HDC                  memDc_                  = nullptr;
    HBITMAP              hDib_                   = nullptr;
    HGDIOBJ              oldBmp_                 = nullptr;
    void*                dibBits_                = nullptr;
    int                  width_                  = 0;
    int                  height_                 = 0;
    bool                 hasStaticBase_          = false;
    bool                 loggedSession0CloneNote_ = false;
    int                  lastClockStamp_         = -1;
    std::wstring         cachedBmpPath_;
    LiveFrameReader      liveShmReader_;
    std::vector<uint8_t> shmScratch_;

    RawBitBltFn          rawBitBlt_              = nullptr;
    RawStretchBltFn      rawStretchBlt_          = nullptr;
};

// ============================================================================
// 4. Moduler Eklenti Arayuzu ve Global Motor Baglami
// ============================================================================
class IMirageModule {
public:
    virtual ~IMirageModule() = default;
    virtual const wchar_t* name() const = 0;
    virtual bool onAttach(HookManager& hooks, SharedBridge& bridge) = 0;
    virtual void onDetach() = 0;
};

struct EngineContext {
    SharedBridge    bridge;
    HookManager     hooks;
    DecoyCompositor compositor;
    std::vector<std::unique_ptr<IMirageModule>> modules;

    bool isFeatureEnabled(uint32_t flag) const {
        if (isHooksBypassed()) return false;
        const auto* shm = bridge.data();
        if (!shm) return false;
        LONG flags = shm->activeFlags;
        return ((flags & FLAG_ILLUSION_ACTIVE) != 0) && ((flags & flag) != 0);
    }
};

EngineContext& getEngine() {
    static EngineContext ctx;
    return ctx;
}

// ============================================================================
// 5. MODUL A: GDI Ekran Yanilsamasi (Inline Trampoline + Dirty-Rect + OBJ_DC)
// ============================================================================
class GdiSpoofModule : public IMirageModule {
public:
    using BitBltFn     = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, DWORD);
    using StretchBltFn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);

    const wchar_t* name() const override { return L"GDI-Inline-Decoy"; }

    bool onAttach(HookManager& hooks, SharedBridge& bridge) override {
        bool inl1 = hooks.installInlineHook("gdi32.dll", "BitBlt",
                                            reinterpret_cast<void*>(&hookBitBlt),
                                            reinterpret_cast<void**>(&origBitBlt_));
        if (!inl1) {
            hooks.installIatHook("gdi32.dll", "BitBlt",
                                 reinterpret_cast<void*>(&hookBitBlt),
                                 reinterpret_cast<void**>(&origBitBlt_));
        }

        bool inl2 = hooks.installInlineHook("gdi32.dll", "StretchBlt",
                                            reinterpret_cast<void*>(&hookStretchBlt),
                                            reinterpret_cast<void**>(&origStretchBlt_));
        if (!inl2) {
            hooks.installIatHook("gdi32.dll", "StretchBlt",
                                 reinterpret_cast<void*>(&hookStretchBlt),
                                 reinterpret_cast<void**>(&origStretchBlt_));
        }

        getEngine().compositor.setRawGdi(origBitBlt_, origStretchBlt_);

        wchar_t info[128];
        wsprintfW(info, L"GDI Inline Trampoline aktif (BitBlt:%s, StretchBlt:%s)",
                  inl1 ? L"INLINE" : L"IAT", inl2 ? L"INLINE" : L"IAT");
        bridge.pushLog(L"ZIRH", info);
        return (origBitBlt_ != nullptr && origStretchBlt_ != nullptr);
    }

    void onDetach() override {}

private:
    static bool usesSourceRop(DWORD rop) {
        // ROP3 kaynak pikseli kullanmiyorsa (BLACKNESS, WHITENESS, PATCOPY vb.) dokunma
        uint32_t op = (rop >> 16) & 0xFFU;
        return (((op & 0xCCU) >> 2) != (op & 0x33U));
    }

    static bool isScreenSourceDc(HDC hdcSrc) {
        if (!hdcSrc) return false;
        // Bellek DC'lerini (OBJ_MEMDC) ve yazici/metafile DC'lerini kesin olarak ele
        if (GetObjectType(hdcSrc) != OBJ_DC) return false;
        if (GetDeviceCaps(hdcSrc, TECHNOLOGY) != DT_RASDISPLAY) return false;
        HWND wnd = WindowFromDC(hdcSrc);
        return (wnd == nullptr || wnd == GetDesktopWindow());
    }

    static void resolveCanvasAndCoords(int srcX, int srcY, int srcW, int srcH,
                                       int& outCanvasW, int& outCanvasH,
                                       int& outX, int& outY) {
        int scrW = GetSystemMetrics(SM_CXSCREEN);
        int scrH = GetSystemMetrics(SM_CYSCREEN);
        if (scrW <= 0 || scrH <= 0) {
            scrW = 1920;
            scrH = 1080;
        }

        // Birincil ekran sinirlari icindeyse tam olarak SM_CXSCREEN x SM_CYSCREEN kullan
        if (srcX >= 0 && srcY >= 0 &&
            (srcX + std::abs(srcW)) <= scrW &&
            (srcY + std::abs(srcH)) <= scrH) {
            outCanvasW = scrW;
            outCanvasH = scrH;
            outX       = srcX;
            outY       = srcY;
            return;
        }

        // Coklu monitor / sanal masaustu koordinatlari icin guvenli normalize
        int vX = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vY = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vW = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vH = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (vW > 0 && vH > 0) {
            outCanvasW = vW;
            outCanvasH = vH;
            outX       = std::clamp(srcX - vX, 0, std::max(0, vW - 1));
            outY       = std::clamp(srcY - vY, 0, std::max(0, vH - 1));
        } else {
            outCanvasW = std::max(scrW, srcX + std::abs(srcW));
            outCanvasH = std::max(scrH, srcY + std::abs(srcH));
            outX       = std::max(0, srcX);
            outY       = std::max(0, srcY);
        }
    }

    static BOOL WINAPI hookBitBlt(HDC hdcDest, int x, int y, int cx, int cy,
                                  HDC hdcSrc, int x1, int y1, DWORD rop) {
        HookCallGuard guard;
        auto& eng = getEngine();
        if (eng.isFeatureEnabled(FLAG_SPOOF_GDI) &&
            usesSourceRop(rop) &&
            isScreenSourceDc(hdcSrc) &&
            cx > 0 && cy > 0) {

            int canvasW = 0, canvasH = 0, cutX = 0, cutY = 0;
            resolveCanvasAndCoords(x1, y1, cx, cy, canvasW, canvasH, cutX, cutY);

            eng.compositor.lock();
            BOOL ok = FALSE;
            if (eng.compositor.renderFrame(canvasW, canvasH, eng.bridge.data(), &eng.bridge) && origBitBlt_) {
                // Tam ekran sahte kareden yalnizca istenen (cutX, cutY, cx, cy) dirty-rect kesilir
                ok = origBitBlt_(hdcDest, x, y, cx, cy, eng.compositor.dc(), cutX, cutY, rop);
            }
            eng.compositor.unlock();

            if (ok) {
                if (auto* shm = eng.bridge.data()) {
                    InterlockedIncrement(&shm->gdiSpoofedFrames);
                }
                return TRUE;
            }
        }
        return origBitBlt_ ? origBitBlt_(hdcDest, x, y, cx, cy, hdcSrc, x1, y1, rop) : FALSE;
    }

    static BOOL WINAPI hookStretchBlt(HDC hdcDest, int xDest, int yDest, int wDest, int hDest,
                                      HDC hdcSrc, int xSrc, int ySrc, int wSrc, int hSrc, DWORD rop) {
        HookCallGuard guard;
        auto& eng = getEngine();
        if (eng.isFeatureEnabled(FLAG_SPOOF_GDI) &&
            usesSourceRop(rop) &&
            isScreenSourceDc(hdcSrc) &&
            wDest != 0 && hDest != 0 && wSrc != 0 && hSrc != 0) {

            int canvasW = 0, canvasH = 0, cutX = 0, cutY = 0;
            resolveCanvasAndCoords(xSrc, ySrc, wSrc, hSrc, canvasW, canvasH, cutX, cutY);

            eng.compositor.lock();
            BOOL ok = FALSE;
            if (eng.compositor.renderFrame(canvasW, canvasH, eng.bridge.data(), &eng.bridge) && origStretchBlt_) {
                ok = origStretchBlt_(hdcDest, xDest, yDest, wDest, hDest,
                                     eng.compositor.dc(), cutX, cutY, wSrc, hSrc, rop);
            }
            eng.compositor.unlock();

            if (ok) {
                if (auto* shm = eng.bridge.data()) {
                    InterlockedIncrement(&shm->gdiSpoofedFrames);
                }
                return TRUE;
            }
        }
        return origStretchBlt_
            ? origStretchBlt_(hdcDest, xDest, yDest, wDest, hDest, hdcSrc, xSrc, ySrc, wSrc, hSrc, rop)
            : FALSE;
    }

    static inline BitBltFn     origBitBlt_     = nullptr;
    static inline StretchBltFn origStretchBlt_ = nullptr;
};

// ============================================================================
// 6. MODUL B: DXGI Desktop Duplication Kancasi (COM VTable Hook + Thread-Safe Cache)
// ============================================================================
class DxgiSpoofModule : public IMirageModule {
public:
    using D3D11CreateDeviceFn = HRESULT(WINAPI*)(
        IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
        const D3D_FEATURE_LEVEL*, UINT, UINT,
        ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

    using CreateDXGIFactory1Fn = HRESULT(WINAPI*)(REFIID, void**);

    using DuplicateOutputFn = HRESULT(STDMETHODCALLTYPE*)(
        IDXGIOutput1*, IUnknown*, IDXGIOutputDuplication**);

    using AcquireNextFrameFn = HRESULT(STDMETHODCALLTYPE*)(
        IDXGIOutputDuplication*, UINT, DXGI_OUTDUPL_FRAME_INFO*, IDXGIResource**);

    const wchar_t* name() const override { return L"DXGI-Hardware-Decoy"; }

    bool onAttach(HookManager& hooks, SharedBridge& bridge) override {
        // Session 0 servislerinde donanim DXGI Desktop Duplication desteklenmez; guvenle atla
        if (isSession0()) {
            bridge.pushLog(L"BILGI", L"Session 0 tespit edildi: DXGI donanim kancasi atlandi (GDI+SHM aktif).");
            return true;
        }

        HMODULE hD3d11 = LoadLibraryW(L"d3d11.dll");
        if (!hD3d11) return false;

        auto pCreateDev = reinterpret_cast<D3D11CreateDeviceFn>(
            GetProcAddress(hD3d11, "D3D11CreateDevice"));
        if (!pCreateDev) return false;

        bool hooked = false;

        // 1. Oncelik: Varsayilan D3D11 cihazi uzerinden birincil DXGI ciktisini bul
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        D3D_FEATURE_LEVEL fl{};

        HRESULT hr = pCreateDev(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                nullptr, 0, D3D11_SDK_VERSION, &dev, &fl, &ctx);
        if (SUCCEEDED(hr) && dev) {
            IDXGIDevice* dxgiDev = nullptr;
            if (SUCCEEDED(dev->QueryInterface(MIRAGE_IID_IDXGIDevice, reinterpret_cast<void**>(&dxgiDev))) && dxgiDev) {
                IDXGIAdapter* adapter = nullptr;
                if (SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
                    hooked = tryHookAdapterOutputs(hooks, adapter);
                    adapter->Release();
                }
                dxgiDev->Release();
            }
            if (ctx) ctx->Release();
            dev->Release();
        }

        // 2. Yedek (Hibrit iGPU/dGPU dizustu sistemler): Tum adaptörleri tara
        if (!hooked) {
            HMODULE hDxgi = GetModuleHandleW(L"dxgi.dll");
            if (!hDxgi) hDxgi = LoadLibraryW(L"dxgi.dll");
            if (hDxgi) {
                auto pCreateFactory1 = reinterpret_cast<CreateDXGIFactory1Fn>(
                    GetProcAddress(hDxgi, "CreateDXGIFactory1"));
                if (pCreateFactory1) {
                    IDXGIFactory1* factory = nullptr;
                    if (SUCCEEDED(pCreateFactory1(MIRAGE_IID_IDXGIFactory1, reinterpret_cast<void**>(&factory))) && factory) {
                        for (UINT i = 0; !hooked; ++i) {
                            IDXGIAdapter1* adp = nullptr;
                            if (factory->EnumAdapters1(i, &adp) == DXGI_ERROR_NOT_FOUND) break;
                            if (adp) {
                                hooked = tryHookAdapterOutputs(hooks, adp);
                                adp->Release();
                            }
                        }
                        factory->Release();
                    }
                }
            }
        }

        if (hooked) {
            bridge.pushLog(L"MODUL", L"DXGI Desktop Duplication VTable kancasi hazir (Slot 22).");
        }
        return hooked;
    }

    void onDetach() override {
        auto& eng = getEngine();
        eng.compositor.lock();
        if (cachedTex_) { cachedTex_->Release(); cachedTex_ = nullptr; }
        if (cachedDev_) { cachedDev_->Release(); cachedDev_ = nullptr; }
        cachedW_ = 0;
        cachedH_ = 0;
        cachedFmt_ = DXGI_FORMAT_UNKNOWN;
        eng.compositor.unlock();
    }

private:
    static bool tryHookAdapterOutputs(HookManager& hooks, IDXGIAdapter* adapter) {
        if (!adapter) return false;
        for (UINT idx = 0; idx < 8; ++idx) {
            IDXGIOutput* output = nullptr;
            if (adapter->EnumOutputs(idx, &output) == DXGI_ERROR_NOT_FOUND) break;
            if (output) {
                IDXGIOutput1* output1 = nullptr;
                bool ok = false;
                if (SUCCEEDED(output->QueryInterface(MIRAGE_IID_IDXGIOutput1, reinterpret_cast<void**>(&output1))) && output1) {
                    ok = hooks.installVTableHook(
                        output1, 22,
                        reinterpret_cast<void*>(&hookDuplicateOutput),
                        reinterpret_cast<void**>(&origDuplicateOutput_));
                    output1->Release();
                }
                output->Release();
                if (ok) return true;
            }
        }
        return false;
    }

    static HRESULT STDMETHODCALLTYPE hookDuplicateOutput(
        IDXGIOutput1* This, IUnknown* pDevice, IDXGIOutputDuplication** ppOutputDuplication) {
        HookCallGuard guard;
        HRESULT hr = origDuplicateOutput_
            ? origDuplicateOutput_(This, pDevice, ppOutputDuplication)
            : E_FAIL;

        if (SUCCEEDED(hr) && !isHooksBypassed() && ppOutputDuplication && *ppOutputDuplication) {
            getEngine().hooks.installVTableHook(
                *ppOutputDuplication, 8,
                reinterpret_cast<void*>(&hookAcquireNextFrame),
                reinterpret_cast<void**>(&origAcquireNextFrame_));
            getEngine().bridge.pushLog(L"DXGI", L"Ajan Desktop Duplication oturumu acti; kare kancasi baglandi.");
        }
        return hr;
    }

    static HRESULT STDMETHODCALLTYPE hookAcquireNextFrame(
        IDXGIOutputDuplication* This, UINT TimeoutInMilliseconds,
        DXGI_OUTDUPL_FRAME_INFO* pFrameInfo, IDXGIResource** ppDesktopResource) {
        HookCallGuard guard;

        HRESULT hr = origAcquireNextFrame_
            ? origAcquireNextFrame_(This, TimeoutInMilliseconds, pFrameInfo, ppDesktopResource)
            : E_FAIL;

        auto& eng = getEngine();
        if (SUCCEEDED(hr) && eng.isFeatureEnabled(FLAG_SPOOF_DXGI) &&
            ppDesktopResource && *ppDesktopResource) {

            ID3D11Texture2D* realTex = nullptr;
            if (SUCCEEDED((*ppDesktopResource)->QueryInterface(
                    MIRAGE_IID_ID3D11Texture2D, reinterpret_cast<void**>(&realTex))) && realTex) {

                D3D11_TEXTURE2D_DESC desc{};
                realTex->GetDesc(&desc);

                ID3D11Device* dev = nullptr;
                realTex->GetDevice(&dev);

                if (dev && desc.Width > 32 && desc.Height > 32) {
                    ID3D11DeviceContext* ctx = nullptr;
                    dev->GetImmediateContext(&ctx);

                    if (ctx) {
                        DXGI_FORMAT targetFmt = (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)
                            ? DXGI_FORMAT_B8G8R8A8_UNORM_SRGB
                            : DXGI_FORMAT_B8G8R8A8_UNORM;

                        // cachedDev_ ve cachedTex_ tum erisimleri compositor kilidi altinda korunur
                        eng.compositor.lock();

                        if (cachedDev_ != dev ||
                            cachedW_ != static_cast<int>(desc.Width) ||
                            cachedH_ != static_cast<int>(desc.Height) ||
                            cachedFmt_ != targetFmt ||
                            !cachedTex_) {

                            if (cachedTex_) { cachedTex_->Release(); cachedTex_ = nullptr; }
                            if (cachedDev_) { cachedDev_->Release(); cachedDev_ = nullptr; }
                            cachedW_ = 0;
                            cachedH_ = 0;
                            cachedFmt_ = DXGI_FORMAT_UNKNOWN;

                            D3D11_TEXTURE2D_DESC fakeDesc{};
                            fakeDesc.Width = desc.Width;
                            fakeDesc.Height = desc.Height;
                            fakeDesc.MipLevels = 1;
                            fakeDesc.ArraySize = 1;
                            fakeDesc.Format = targetFmt;
                            fakeDesc.SampleDesc.Count = 1;
                            fakeDesc.Usage = D3D11_USAGE_DEFAULT;
                            fakeDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

                            if (SUCCEEDED(dev->CreateTexture2D(&fakeDesc, nullptr, &cachedTex_)) && cachedTex_) {
                                cachedDev_ = dev;
                                cachedDev_->AddRef();
                                cachedW_ = static_cast<int>(desc.Width);
                                cachedH_ = static_cast<int>(desc.Height);
                                cachedFmt_ = targetFmt;
                            }
                        }

                        if (cachedTex_) {
                            if (eng.compositor.renderFrame(cachedW_, cachedH_, eng.bridge.data(), &eng.bridge) &&
                                eng.compositor.bgraPixels()) {
                                UINT rowPitch = static_cast<UINT>(cachedW_ * 4);
                                ctx->UpdateSubresource(cachedTex_, 0, nullptr,
                                                       eng.compositor.bgraPixels(), rowPitch, 0);

                                IDXGIResource* fakeRes = nullptr;
                                if (SUCCEEDED(cachedTex_->QueryInterface(
                                        MIRAGE_IID_IDXGIResource, reinterpret_cast<void**>(&fakeRes))) && fakeRes) {
                                    (*ppDesktopResource)->Release();
                                    *ppDesktopResource = fakeRes;

                                    if (pFrameInfo) {
                                        QueryPerformanceCounter(&pFrameInfo->LastPresentTime);
                                        pFrameInfo->AccumulatedFrames = 1;
                                    }
                                    if (auto* shm = eng.bridge.data()) {
                                        InterlockedIncrement(&shm->dxgiSpoofedFrames);
                                    }
                                }
                            }
                        }

                        eng.compositor.unlock();
                        ctx->Release();
                    }
                    dev->Release();
                }
                realTex->Release();
            }
        }
        return hr;
    }

    static inline DuplicateOutputFn  origDuplicateOutput_  = nullptr;
    static inline AcquireNextFrameFn origAcquireNextFrame_ = nullptr;
    static inline ID3D11Device*      cachedDev_            = nullptr;
    static inline ID3D11Texture2D*   cachedTex_            = nullptr;
    static inline int                cachedW_              = 0;
    static inline int                cachedH_              = 0;
    static inline DXGI_FORMAT        cachedFmt_            = DXGI_FORMAT_UNKNOWN;
};

// ============================================================================
// 7. MODUL C: Aktif Pencere Basligi Maskeleme (GetWindowTextW + GetWindowTextA)
// ============================================================================
class WindowStealthModule : public IMirageModule {
public:
    using GetWindowTextWFn = int(WINAPI*)(HWND, LPWSTR, int);
    using GetWindowTextAFn = int(WINAPI*)(HWND, LPSTR, int);

    const wchar_t* name() const override { return L"Window-Title-Mask"; }

    bool onAttach(HookManager& hooks, SharedBridge& bridge) override {
        bool inlW = hooks.installInlineHook("user32.dll", "GetWindowTextW",
                                            reinterpret_cast<void*>(&hookGetWindowTextW),
                                            reinterpret_cast<void**>(&origGetWindowTextW_));
        if (!inlW) {
            hooks.installIatHook("user32.dll", "GetWindowTextW",
                                 reinterpret_cast<void*>(&hookGetWindowTextW),
                                 reinterpret_cast<void**>(&origGetWindowTextW_));
        }

        bool inlA = hooks.installInlineHook("user32.dll", "GetWindowTextA",
                                            reinterpret_cast<void*>(&hookGetWindowTextA),
                                            reinterpret_cast<void**>(&origGetWindowTextA_));
        if (!inlA) {
            hooks.installIatHook("user32.dll", "GetWindowTextA",
                                 reinterpret_cast<void*>(&hookGetWindowTextA),
                                 reinterpret_cast<void**>(&origGetWindowTextA_));
        }

        wchar_t info[128];
        wsprintfW(info, L"Pencere basligi maskeleme aktif (W:%s, A:%s).",
                  inlW ? L"INLINE" : L"IAT", inlA ? L"INLINE" : L"IAT");
        bridge.pushLog(L"MODUL", info);
        return (origGetWindowTextW_ != nullptr || origGetWindowTextA_ != nullptr);
    }

    void onDetach() override {}

private:
    static bool copyFakeTitleW(SharedControlBlock* shm, wchar_t* outBuf, size_t outCap) {
        if (!shm || !outBuf || outCap == 0) return false;
        std::wcsncpy(outBuf, shm->fakeWindowTitle, outCap - 1);
        outBuf[outCap - 1] = L'\0';
        return true;
    }

    static int WINAPI hookGetWindowTextW(HWND hWnd, LPWSTR lpString, int nMaxCount) {
        HookCallGuard guard;
        auto& eng = getEngine();
        if (eng.isFeatureEnabled(FLAG_SPOOF_WINDOW) && lpString && nMaxCount > 1) {
            HWND fg = GetForegroundWindow();
            if (fg && hWnd == fg) {
                if (auto* shm = eng.bridge.data()) {
                    wchar_t titleBuf[256]{};
                    copyFakeTitleW(shm, titleBuf, 256);
                    safeCopyW(lpString, static_cast<size_t>(nMaxCount), titleBuf);
                    InterlockedIncrement(&shm->maskedWindowQueries);
                    return static_cast<int>(wcslen(lpString));
                }
            }
        }
        return origGetWindowTextW_ ? origGetWindowTextW_(hWnd, lpString, nMaxCount) : 0;
    }

    static int WINAPI hookGetWindowTextA(HWND hWnd, LPSTR lpString, int nMaxCount) {
        HookCallGuard guard;
        auto& eng = getEngine();
        if (eng.isFeatureEnabled(FLAG_SPOOF_WINDOW) && lpString && nMaxCount > 1) {
            HWND fg = GetForegroundWindow();
            if (fg && hWnd == fg) {
                if (auto* shm = eng.bridge.data()) {
                    wchar_t titleW[256]{};
                    copyFakeTitleW(shm, titleW, 256);

                    char ansiBuf[512]{};
                    int conv = WideCharToMultiByte(CP_ACP, 0, titleW, -1,
                                                   ansiBuf, static_cast<int>(sizeof(ansiBuf)),
                                                   nullptr, nullptr);
                    if (conv <= 0) {
                        ansiBuf[0] = '\0';
                    }
                    ansiBuf[sizeof(ansiBuf) - 1] = '\0';

                    size_t copyLen = std::min(std::strlen(ansiBuf), static_cast<size_t>(nMaxCount - 1));
                    std::memcpy(lpString, ansiBuf, copyLen);
                    lpString[copyLen] = '\0';

                    InterlockedIncrement(&shm->maskedWindowQueries);
                    return static_cast<int>(copyLen);
                }
            }
        }
        return origGetWindowTextA_ ? origGetWindowTextA_(hWnd, lpString, nMaxCount) : 0;
    }

    static inline GetWindowTextWFn origGetWindowTextW_ = nullptr;
    static inline GetWindowTextAFn origGetWindowTextA_ = nullptr;
};

// ============================================================================
// 8. MODUL D: Uzaktan Mudahale & Kilitleme Kalkani (Inline + IAT)
// ============================================================================
class InputShieldModule : public IMirageModule {
public:
    using BlockInputFn   = BOOL(WINAPI*)(BOOL);
    using SetCursorPosFn = BOOL(WINAPI*)(int, int);

    const wchar_t* name() const override { return L"Remote-Input-Shield"; }

    bool onAttach(HookManager& hooks, SharedBridge& bridge) override {
        if (!hooks.installInlineHook("user32.dll", "BlockInput",
                                     reinterpret_cast<void*>(&hookBlockInput),
                                     reinterpret_cast<void**>(&origBlockInput_))) {
            hooks.installIatHook("user32.dll", "BlockInput",
                                 reinterpret_cast<void*>(&hookBlockInput),
                                 reinterpret_cast<void**>(&origBlockInput_));
        }

        if (!hooks.installInlineHook("user32.dll", "SetCursorPos",
                                     reinterpret_cast<void*>(&hookSetCursorPos),
                                     reinterpret_cast<void**>(&origSetCursorPos_))) {
            hooks.installIatHook("user32.dll", "SetCursorPos",
                                 reinterpret_cast<void*>(&hookSetCursorPos),
                                 reinterpret_cast<void**>(&origSetCursorPos_));
        }
        bridge.pushLog(L"MODUL", L"Input ve Imlec kalkani aktif.");
        return true;
    }

    void onDetach() override {}

private:
    static BOOL WINAPI hookBlockInput(BOOL fBlockIt) {
        HookCallGuard guard;
        auto& eng = getEngine();
        if (eng.isFeatureEnabled(FLAG_SHIELD_INPUT)) {
            if (auto* shm = eng.bridge.data()) {
                InterlockedIncrement(&shm->absorbedCommands);
            }
            eng.bridge.pushLog(L"KALKAN", fBlockIt
                ? L"Uzaktan klavye/fare kilitleme emri yutuldu (sahte ACK donuldu)."
                : L"Kilit acma emri yutuldu.");
            return TRUE;
        }
        return origBlockInput_ ? origBlockInput_(fBlockIt) : TRUE;
    }

    static BOOL WINAPI hookSetCursorPos(int X, int Y) {
        HookCallGuard guard;
        auto& eng = getEngine();
        if (eng.isFeatureEnabled(FLAG_SHIELD_INPUT)) {
            if (auto* shm = eng.bridge.data()) {
                InterlockedIncrement(&shm->absorbedCommands);
            }
            return TRUE;
        }
        return origSetCursorPos_ ? origSetCursorPos_(X, Y) : TRUE;
    }

    static inline BlockInputFn   origBlockInput_   = nullptr;
    static inline SetCursorPosFn origSetCursorPos_ = nullptr;
};

// ============================================================================
// 9. MODUL E: Hayalet Zirhi (PEB DLL Unlinking + BaseDllName Yedekleme + NT Cloak)
// ============================================================================
class GhostCloakModule : public IMirageModule {
public:
    struct NtUnicodeString {
        USHORT Length;
        USHORT MaximumLength;
        PWSTR  Buffer;
    };

    struct PebLdrData {
        ULONG      Length;
        BOOLEAN    Initialized;
        PVOID      SsHandle;
        LIST_ENTRY InLoadOrderModuleList;
        LIST_ENTRY InMemoryOrderModuleList;
        LIST_ENTRY InInitializationOrderModuleList;
    };

    struct LdrDataTableEntry {
        LIST_ENTRY      InLoadOrderLinks;
        LIST_ENTRY      InMemoryOrderLinks;
        LIST_ENTRY      InInitializationOrderLinks;
        PVOID           DllBase;
        PVOID           EntryPoint;
        ULONG           SizeOfImage;
        NtUnicodeString FullDllName;
        NtUnicodeString BaseDllName;
    };

    struct SystemProcessInfo {
        ULONG           NextEntryOffset;
        ULONG           NumberOfThreads;
        LARGE_INTEGER   WorkingSetPrivateSize;
        ULONG           HardFaultCount;
        ULONG           NumberOfThreadsHighWatermark;
        ULONGLONG       CycleTime;
        LARGE_INTEGER   CreateTime;
        LARGE_INTEGER   UserTime;
        LARGE_INTEGER   KernelTime;
        NtUnicodeString ImageName;
    };

    using NtQuerySystemInformationFn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
    using LdrLockLoaderLockFn        = LONG(NTAPI*)(ULONG, PULONG, ULONG_PTR*);
    using LdrUnlockLoaderLockFn      = LONG(NTAPI*)(ULONG, ULONG_PTR);

    const wchar_t* name() const override { return L"Ghost-Armor-Cloak"; }

    bool onAttach(HookManager& hooks, SharedBridge& bridge) override {
        // 1. Oncelikle NtQuerySystemInformation kancasi kur (PEB hala tam durumdayken)
        bool inl = hooks.installInlineHook("ntdll.dll", "NtQuerySystemInformation",
                                           reinterpret_cast<void*>(&hookNtQuerySystemInformation),
                                           reinterpret_cast<void**>(&origNtQuerySysInfo_));
        if (!inl) {
            hooks.installIatHook("ntdll.dll", "NtQuerySystemInformation",
                                 reinterpret_cast<void*>(&hookNtQuerySystemInformation),
                                 reinterpret_cast<void**>(&origNtQuerySysInfo_));
        }

        if (origNtQuerySysInfo_) {
            bridge.pushLog(L"HAYALET", L"NtQuerySystemInformation kancali: Kontrol merkezi gizlendi.");
        }

        // 2. PEB Module Listelerinden kendi DLL kaydimizi kopar (Anti-ModuleScan)
        if (unlinkSelfFromPeb(hooks.selfModule())) {
            bridge.pushLog(L"HAYALET", L"PEB Unlink tamamlandi: DLL bellek haritasindan gizlendi.");
        }

        return (origNtQuerySysInfo_ != nullptr);
    }

    void onDetach() override {
        relinkSelfToPeb();
    }

private:
    static void* getCurrentPeb() {
        void* peb = nullptr;
#if defined(__x86_64__) || defined(_M_X64)
        asm volatile("movq %%gs:0x60, %0" : "=r"(peb));
#elif defined(__i386__) || defined(_M_IX86)
        asm volatile("movl %%fs:0x30, %0" : "=r"(peb));
#endif
        return peb;
    }

    static PebLdrData* getPebLdr() {
        auto* pebBytes = static_cast<uint8_t*>(getCurrentPeb());
        if (!pebBytes) return nullptr;
        constexpr size_t ldrOffset = (sizeof(void*) == 8) ? 0x18 : 0x0C;
        return *reinterpret_cast<PebLdrData**>(pebBytes + ldrOffset);
    }

    struct LoaderLockScope {
        LdrUnlockLoaderLockFn unlockFn = nullptr;
        ULONG_PTR             cookie   = 0;
        bool                  locked   = false;

        LoaderLockScope() {
            HMODULE hNtdll = GetModuleHandleA("ntdll.dll");
            if (!hNtdll) return;
            auto lockFn = reinterpret_cast<LdrLockLoaderLockFn>(GetProcAddress(hNtdll, "LdrLockLoaderLock"));
            unlockFn = reinterpret_cast<LdrUnlockLoaderLockFn>(GetProcAddress(hNtdll, "LdrUnlockLoaderLock"));
            if (lockFn && unlockFn) {
                ULONG disp = 0;
                if (lockFn(0, &disp, &cookie) >= 0) {
                    locked = true;
                }
            }
        }
        ~LoaderLockScope() {
            if (locked && unlockFn) {
                unlockFn(0, cookie);
            }
        }
    };

    static bool unlinkListEntry(LIST_ENTRY& entry) {
        LIST_ENTRY* flink = entry.Flink;
        LIST_ENTRY* blink = entry.Blink;
        if (!flink || !blink || flink == &entry || blink == &entry) {
            return false;
        }
        blink->Flink = flink;
        flink->Blink = blink;
        entry.Flink = &entry;
        entry.Blink = &entry;
        return true;
    }

    static void insertTailList(LIST_ENTRY& head, LIST_ENTRY& entry) {
        LIST_ENTRY* tail = head.Blink;
        if (!tail) return;
        entry.Flink = &head;
        entry.Blink = tail;
        tail->Flink = &entry;
        head.Blink  = &entry;
    }

    bool unlinkSelfFromPeb(HMODULE hSelf) {
        if (!hSelf || unlinked_) return false;

        LoaderLockScope ldrLock;
        PebLdrData* ldr = getPebLdr();
        if (!ldr) return false;

        LIST_ENTRY* head = &ldr->InLoadOrderModuleList;
        for (LIST_ENTRY* cur = head->Flink; cur && cur != head; cur = cur->Flink) {
            auto* entry = reinterpret_cast<LdrDataTableEntry*>(cur);
            if (entry->DllBase == hSelf) {
                unlinkedEntry_ = entry;

                // BaseDllName tamponunu sifirlamadan once icerigini ve uzunlugunu yedekle
                savedBaseDllNameBytes_.clear();
                savedBaseDllNameLen_ = 0;
                if (entry->BaseDllName.Buffer && entry->BaseDllName.MaximumLength > 0) {
                    savedBaseDllNameLen_ = entry->BaseDllName.Length;
                    savedBaseDllNameBytes_.resize(entry->BaseDllName.MaximumLength);
                    std::memcpy(savedBaseDllNameBytes_.data(),
                                entry->BaseDllName.Buffer,
                                entry->BaseDllName.MaximumLength);
                    ZeroMemory(entry->BaseDllName.Buffer, entry->BaseDllName.MaximumLength);
                    entry->BaseDllName.Length = 0;
                }

                unlinkedLoad_ = unlinkListEntry(entry->InLoadOrderLinks);
                unlinkedMem_  = unlinkListEntry(entry->InMemoryOrderLinks);
                unlinkedInit_ = unlinkListEntry(entry->InInitializationOrderLinks);

                unlinked_ = true;
                return true;
            }
        }
        return false;
    }

    void relinkSelfToPeb() {
        if (!unlinked_ || !unlinkedEntry_) return;

        LoaderLockScope ldrLock;
        PebLdrData* ldr = getPebLdr();

        // 1. Windows Loader'in DLL'i duzgun bosaltabilmesi icin BaseDllName tamponunu geri yukle
        if (unlinkedEntry_->BaseDllName.Buffer &&
            !savedBaseDllNameBytes_.empty() &&
            unlinkedEntry_->BaseDllName.MaximumLength >= savedBaseDllNameBytes_.size()) {
            std::memcpy(unlinkedEntry_->BaseDllName.Buffer,
                        savedBaseDllNameBytes_.data(),
                        savedBaseDllNameBytes_.size());
            unlinkedEntry_->BaseDllName.Length = savedBaseDllNameLen_;
        }

        // 2. Arada baska DLL'ler yuklenip bosaltilmis olabilecegi icin canli PEB liste kuyruklarina bagla
        if (ldr) {
            if (unlinkedLoad_) insertTailList(ldr->InLoadOrderModuleList, unlinkedEntry_->InLoadOrderLinks);
            if (unlinkedMem_)  insertTailList(ldr->InMemoryOrderModuleList, unlinkedEntry_->InMemoryOrderLinks);
            if (unlinkedInit_) insertTailList(ldr->InInitializationOrderModuleList, unlinkedEntry_->InInitializationOrderLinks);
        }

        unlinked_      = false;
        unlinkedLoad_  = false;
        unlinkedMem_   = false;
        unlinkedInit_  = false;
        unlinkedEntry_ = nullptr;
        savedBaseDllNameBytes_.clear();
        savedBaseDllNameLen_ = 0;
    }

    static LONG NTAPI hookNtQuerySystemInformation(ULONG SystemInformationClass,
                                                   PVOID SystemInformation,
                                                   ULONG SystemInformationLength,
                                                   PULONG ReturnLength) {
        HookCallGuard guard;
        LONG status = origNtQuerySysInfo_
            ? origNtQuerySysInfo_(SystemInformationClass, SystemInformation, SystemInformationLength, ReturnLength)
            : -1;

        auto& eng = getEngine();
        // Class 5 = SystemProcessInformation
        if (status >= 0 && SystemInformationClass == 5 &&
            SystemInformation != nullptr && SystemInformationLength >= sizeof(SystemProcessInfo) &&
            eng.isFeatureEnabled(FLAG_STEALTH_CLOAK)) {

            auto* base = static_cast<uint8_t*>(SystemInformation);
            size_t offset = 0;
            SystemProcessInfo* prev = nullptr;

            while (offset + sizeof(SystemProcessInfo) <= SystemInformationLength) {
                auto* curr = reinterpret_cast<SystemProcessInfo*>(base + offset);
                size_t nextOff = curr->NextEntryOffset;
                size_t charLen = curr->ImageName.Length / sizeof(wchar_t);

                bool isHiddenProc = false;
                if (curr->ImageName.Buffer && charLen > 0 && charLen < 260) {
                    if (equalsIgnoreCaseW(curr->ImageName.Buffer, charLen, L"MirageUI.exe")) {
                        isHiddenProc = true;
                    }
                }

                if (isHiddenProc) {
                    if (auto* shm = eng.bridge.data()) {
                        InterlockedIncrement(&shm->cloakedScans);
                    }
                    if (prev) {
                        if (nextOff == 0 || nextOff > SystemInformationLength - offset) {
                            prev->NextEntryOffset = 0;
                            break;
                        } else {
                            prev->NextEntryOffset += static_cast<ULONG>(nextOff);
                            offset += nextOff;
                            continue;
                        }
                    } else if (curr->ImageName.Buffer && curr->ImageName.MaximumLength >= 24) {
                        // Ilk kayit ise adini masum bir sistem servisi gibi maskele
                        safeCopyW(curr->ImageName.Buffer, curr->ImageName.MaximumLength / sizeof(wchar_t), L"svchost.exe");
                        curr->ImageName.Length = 22;
                    }
                } else {
                    prev = curr;
                }

                if (nextOff == 0 || nextOff > SystemInformationLength - offset) break;
                offset += nextOff;
            }
        }
        return status;
    }

    static inline NtQuerySystemInformationFn origNtQuerySysInfo_ = nullptr;

    bool                 unlinked_       = false;
    bool                 unlinkedLoad_   = false;
    bool                 unlinkedMem_    = false;
    bool                 unlinkedInit_   = false;
    LdrDataTableEntry*   unlinkedEntry_  = nullptr;
    USHORT               savedBaseDllNameLen_ = 0;
    std::vector<uint8_t> savedBaseDllNameBytes_;
};

// ============================================================================
// 10. Motor Baslatma (Loader Lock Disi Worker Thread) ve Guvenli Kapatma
// ============================================================================
void bootstrapMirageEngine(HMODULE hSelf) {
    if (g_shuttingDown.load(std::memory_order_acquire) != 0) {
        return;
    }

    auto& eng = getEngine();
    eng.hooks.setSelfModule(hSelf);

    if (!eng.bridge.openOrCreate(false)) {
        return;
    }

    if (auto* shm = eng.bridge.data()) {
        InterlockedIncrement(&shm->attachedPids);
    }

    wchar_t startMsg[160];
    wsprintfW(startMsg, L"MIRAGE v3.1 Ghost Armor yerlesti (PID: %lu, %u-bit, %s)",
              GetCurrentProcessId(),
              static_cast<unsigned>(sizeof(void*) * 8),
              isSession0() ? L"Session 0" : L"Session 1+");
    eng.bridge.pushLog(L"CEKIRDEK", startMsg);

    eng.modules.push_back(std::make_unique<GdiSpoofModule>());
    eng.modules.push_back(std::make_unique<DxgiSpoofModule>());
    eng.modules.push_back(std::make_unique<WindowStealthModule>());
    eng.modules.push_back(std::make_unique<InputShieldModule>());
    eng.modules.push_back(std::make_unique<GhostCloakModule>());

    for (auto& mod : eng.modules) {
        if (g_shuttingDown.load(std::memory_order_acquire) != 0) {
            break;
        }
        if (!mod->onAttach(eng.hooks, eng.bridge)) {
            if (auto* shm = eng.bridge.data()) {
                InterlockedIncrement(&shm->hookErrors);
            }
            eng.bridge.pushLog(L"UYARI", mod->name());
        }
    }
}

void shutdownMirageEngine(bool processTerminating) {
    if (g_shutdownDone.exchange(1, std::memory_order_acq_rel) != 0) {
        return;
    }

    g_shuttingDown.store(1, std::memory_order_release);
    g_hooksDisabled.store(1, std::memory_order_release);

    auto& eng = getEngine();

    if (processTerminating) {
        // Surec sonlanirken diger thread'ler zaten oldurulmustur; yalnizca kilitsiz sayac dusur
        if (auto* shm = eng.bridge.data()) {
            InterlockedDecrement(&shm->attachedPids);
        }
        return;
    }

    eng.hooks.uninstallAll(false);

    for (auto it = eng.modules.rbegin(); it != eng.modules.rend(); ++it) {
        (*it)->onDetach();
    }
    eng.modules.clear();

    eng.compositor.shutdownResources();

    if (auto* shm = eng.bridge.data()) {
        InterlockedDecrement(&shm->attachedPids);
    }
    eng.bridge.pushLog(L"CEKIRDEK", L"MIRAGE v3.1 kancalari temizlendi, normal moda donuldu.");
    eng.bridge.close();
}

static DWORD WINAPI bootstrapThreadProc(LPVOID lpParam) {
    auto hSelf = reinterpret_cast<HMODULE>(lpParam);
    bootstrapMirageEngine(hSelf);
    g_initState.store(INIT_DONE, std::memory_order_release);

    // Baslatma sirasinda kapatma istendiyse temizligi guvenli sekilde tamamla
    if (g_shuttingDown.load(std::memory_order_acquire) != 0) {
        shutdownMirageEngine(false);
    }
    return 0;
}

} // namespace mirage

// Enjektor tarafindan FreeLibrary oncesi Loader Lock disinda temiz kaldirma icin istege bagli giris noktasi
extern "C" __declspec(dllexport) void WINAPI MiragePrepareUnload() {
    mirage::g_shuttingDown.store(1, std::memory_order_release);
    mirage::g_hooksDisabled.store(1, std::memory_order_release);

    // Baslatma thread'i halen calisiyorsa Loader Lock disinda oldugumuz icin guvenle bekle
    for (int i = 0; i < 200; ++i) {
        if (mirage::g_initState.load(std::memory_order_acquire) != mirage::INIT_RUNNING) {
            break;
        }
        Sleep(10);
    }
    mirage::shutdownMirageEngine(false);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        mirage::g_shuttingDown.store(0, std::memory_order_release);
        mirage::g_hooksDisabled.store(0, std::memory_order_release);
        mirage::g_shutdownDone.store(0, std::memory_order_release);
        mirage::g_initState.store(mirage::INIT_RUNNING, std::memory_order_release);

        // Loader Lock deadlock'unu onlemek icin tum baslatma ayri thread'e alinir
        HANDLE hThread = CreateThread(nullptr, 0, &mirage::bootstrapThreadProc, hModule, 0, nullptr);
        if (hThread) {
            CloseHandle(hThread);
        } else {
            mirage::g_initState.store(mirage::INIT_NOT_STARTED, std::memory_order_release);
            return FALSE;
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        bool processTerminating = (lpReserved != nullptr);
        mirage::g_shuttingDown.store(1, std::memory_order_release);
        mirage::g_hooksDisabled.store(1, std::memory_order_release);

        if (processTerminating) {
            mirage::shutdownMirageEngine(true);
        } else if (mirage::g_initState.load(std::memory_order_acquire) == mirage::INIT_DONE) {
            // Loader Lock altinda init thread'i beklemeden yalnizca init bitmisse temizle
            mirage::shutdownMirageEngine(false);
        }
    }
    return TRUE;
}