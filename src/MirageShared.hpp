#pragma once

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
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mirage {

constexpr uint32_t SHM_MAGIC            = 0x4D495247; // "MIRG"
constexpr uint32_t SHM_INIT_IN_PROGRESS = 0x494E4954; // "INIT"
constexpr uint32_t SHM_VERSION          = 3;
constexpr wchar_t  SHM_NAME[]           = L"Global\\JSU_MIRAGE_SHM_V3";

constexpr uint32_t LOG_RING_CAPACITY = 64;
constexpr uint32_t LOG_LINE_MAX_LEN  = 220;

static_assert((LOG_RING_CAPACITY & (LOG_RING_CAPACITY - 1)) == 0,
              "LOG_RING_CAPACITY must be a power of 2");
static_assert(sizeof(LONG) == sizeof(uint32_t), "LONG must be 32-bit");
static_assert(sizeof(LONG64) == sizeof(uint64_t), "LONG64 must be 64-bit");
static_assert(sizeof(wchar_t) == 2, "wchar_t must be 16-bit UTF-16 on Windows");

inline void safeCopyW(wchar_t* dst, size_t cap, const wchar_t* src) {
    if (!dst || cap == 0) return;
    size_t i = 0;
    if (src) {
        for (; i + 1 < cap && src[i] != L'\0'; ++i) {
            dst[i] = src[i];
        }
    }
    dst[i] = L'\0';
}

// user32.dll (wsprintfW) bagimliligi ve buffer overflow riski olmadan formatlama
inline void formatLogLineW(wchar_t* dst, size_t cap, const SYSTEMTIME& st,
                           const wchar_t* tag, const wchar_t* msg) {
    if (!dst || cap == 0) return;

    auto appendChar = [&](size_t& pos, wchar_t ch) {
        if (pos + 1 < cap) dst[pos++] = ch;
    };
    auto appendTwoDigits = [&](size_t& pos, WORD val) {
        appendChar(pos, static_cast<wchar_t>(L'0' + ((val / 10) % 10)));
        appendChar(pos, static_cast<wchar_t>(L'0' + (val % 10)));
    };
    auto appendStr = [&](size_t& pos, const wchar_t* s) {
        if (!s) return;
        for (; *s != L'\0' && pos + 1 < cap; ++s) {
            dst[pos++] = *s;
        }
    };

    size_t pos = 0;
    appendChar(pos, L'[');
    appendTwoDigits(pos, st.wHour);
    appendChar(pos, L':');
    appendTwoDigits(pos, st.wMinute);
    appendChar(pos, L':');
    appendTwoDigits(pos, st.wSecond);
    appendStr(pos, L"] [");
    appendStr(pos, tag ? tag : L"SYS");
    appendStr(pos, L"] ");
    appendStr(pos, msg ? msg : L"");
    dst[pos] = L'\0';
}

// x86 / x64 ortak atomik yardimcilar (tam bellek bariyerli)
inline uint32_t atomicLoadU32(uint32_t* ptr) {
    return static_cast<uint32_t>(
        InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(ptr), 0, 0));
}

inline void atomicStoreU32(uint32_t* ptr, uint32_t val) {
    InterlockedExchange(reinterpret_cast<volatile LONG*>(ptr), static_cast<LONG>(val));
}

inline uint32_t atomicCasU32(uint32_t* ptr, uint32_t exchangeVal, uint32_t comparand) {
    return static_cast<uint32_t>(
        InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(ptr),
                                   static_cast<LONG>(exchangeVal),
                                   static_cast<LONG>(comparand)));
}

inline uint64_t atomicLoadU64(uint64_t* ptr) {
    return static_cast<uint64_t>(
        InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(ptr), 0, 0));
}

inline void atomicStoreU64(uint64_t* ptr, uint64_t val) {
    volatile LONG64* p = reinterpret_cast<volatile LONG64*>(ptr);
    LONG64 target = static_cast<LONG64>(val);
    LONG64 prev = InterlockedCompareExchange64(p, 0, 0);
    while (InterlockedCompareExchange64(p, target, prev) != prev) {
        prev = InterlockedCompareExchange64(p, 0, 0);
    }
}

// Modul Bazli Canli Kontrol Bayraklari
enum FeatureFlags : uint32_t {
    FLAG_NONE            = 0,
    FLAG_ILLUSION_ACTIVE = 1 << 0, // Ana yanilsama salteri
    FLAG_SPOOF_GDI       = 1 << 1, // Inline + IAT GDI ekran kancasi
    FLAG_SPOOF_DXGI      = 1 << 2, // DXGI Desktop Duplication VTable kancasi
    FLAG_SPOOF_WINDOW    = 1 << 3, // Aktif pencere basligi maskeleme
    FLAG_SHIELD_INPUT    = 1 << 4, // Uzaktan BlockInput / SetCursorPos kalkani
    FLAG_LIVE_CLONE      = 1 << 5, // Arka plandaki secili pencereyi canli klonla
    FLAG_LIVE_CLOCK_HUD  = 1 << 6, // Sag alt koseye canli sistem saati bas
    FLAG_STEALTH_CLOAK   = 1 << 7  // PEB DLL Unlink + NtQuerySystemInformation gizleme
};

// x86 (32-bit DLL) ve x64 (64-bit UI) arasinda birebir ayni bellek hizalamasi
#pragma pack(push, 8)
struct LogEntry {
    uint32_t seq;
    wchar_t  text[LOG_LINE_MAX_LEN];
};

struct SharedControlBlock {
    uint32_t magic;
    uint32_t version;
    volatile LONG activeFlags;         // FeatureFlags bitmask
    volatile LONG attachedPids;        // Kancalanan hedef surec sayisi

    // Canli Telemetri Sayaclari
    volatile LONG gdiSpoofedFrames;    // GDI (Inline + IAT) uzerinden basilan sahte kare
    volatile LONG dxgiSpoofedFrames;   // DXGI uzerinden basilan sahte kare
    volatile LONG maskedWindowQueries; // Maskelenen pencere basligi sorgusu
    volatile LONG absorbedCommands;    // Yutulan kilitleme / mudahale emri
    volatile LONG cloakedScans;        // Engellenen Anti-Tamper / surec taramasi
    volatile LONG hookErrors;          // Kanca hata sayaci

    // Canli Klonlama Hedef Penceresi
    uint64_t cloneTargetHwnd;

    // Yapilandirma Verileri
    wchar_t decoyBmpPath[MAX_PATH];    // Ozel sahte BMP yolu
    wchar_t fakeWindowTitle[128];      // Hocaya bildirilecek masum pencere basligi

    // Lock-Free Log Ring-Buffer
    volatile LONG logWriteIndex;
    LogEntry logRing[LOG_RING_CAPACITY];
};
#pragma pack(pop)

static_assert(sizeof(LogEntry) == 444, "LogEntry ABI mismatch");
static_assert(offsetof(SharedControlBlock, cloneTargetHwnd) == 40,
              "cloneTargetHwnd must remain 8-byte aligned across x86/x64");
static_assert(offsetof(SharedControlBlock, logWriteIndex) == 824,
              "logWriteIndex offset mismatch");
static_assert(sizeof(SharedControlBlock) == 29248,
              "SharedControlBlock ABI size mismatch");

class SharedBridge {
public:
    SharedBridge() = default;
    ~SharedBridge() { close(); }

    SharedBridge(const SharedBridge&) = delete;
    SharedBridge& operator=(const SharedBridge&) = delete;

    // isHost = true (MirageUI): mevcut SHM'ye tekrar baglanildiginda eski loglari bastan basmaz
    bool openOrCreate(bool isHost, bool skipExistingLogs = true) {
        if (view_) return true;

        bool alreadyExists = false;

        // 1) Once mevcut Global\ nesnesini acmayi dene
        hMap_ = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SHM_NAME);
        if (hMap_) {
            alreadyExists = true;
        } else {
            // 2) Yoksa NULL DACL (her oturum/SYSTEM erisimli) ile olustur
            SECURITY_DESCRIPTOR sd{};
            SECURITY_ATTRIBUTES sa{};
            sa.nLength = sizeof(SECURITY_ATTRIBUTES);
            sa.bInheritHandle = FALSE;

            if (!InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) ||
                !SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE)) {
                return false;
            }
            sa.lpSecurityDescriptor = &sd;

            hMap_ = CreateFileMappingW(
                INVALID_HANDLE_VALUE,
                &sa,
                PAGE_READWRITE,
                0,
                static_cast<DWORD>(sizeof(SharedControlBlock)),
                SHM_NAME);
            if (!hMap_) return false;

            alreadyExists = (GetLastError() == ERROR_ALREADY_EXISTS);
        }

        view_ = static_cast<SharedControlBlock*>(
            MapViewOfFile(hMap_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedControlBlock)));
        if (!view_) {
            CloseHandle(hMap_);
            hMap_ = nullptr;
            return false;
        }

        // 3) Atomik baslatma protokolu (Host ve Client ayni anda acarsa yaris olusmaz)
        uint32_t curMagic = atomicLoadU32(&view_->magic);
        if (curMagic != SHM_MAGIC) {
            if (atomicCasU32(&view_->magic, SHM_INIT_IN_PROGRESS, 0) == 0) {
                std::memset(reinterpret_cast<uint8_t*>(view_) + sizeof(view_->magic),
                            0,
                            sizeof(SharedControlBlock) - sizeof(view_->magic));
                view_->version = SHM_VERSION;
                InterlockedExchange(
                    &view_->activeFlags,
                    FLAG_SPOOF_GDI | FLAG_SPOOF_DXGI | FLAG_SPOOF_WINDOW |
                    FLAG_SHIELD_INPUT | FLAG_LIVE_CLOCK_HUD | FLAG_STEALTH_CLOAK);
                safeCopyW(view_->fakeWindowTitle, 128, L"Visual Studio Code - Ders_Notlari.cpp");

                // Tum alanlar yazildiktan sonra magic yayinla (release barrier)
                atomicStoreU32(&view_->magic, SHM_MAGIC);
            } else {
                // Diger surec baslatiyorsa tamamlanmasini bekle
                for (int i = 0; i < 200; ++i) {
                    curMagic = atomicLoadU32(&view_->magic);
                    if (curMagic != SHM_INIT_IN_PROGRESS) break;
                    Sleep(1);
                }
                if (atomicLoadU32(&view_->magic) != SHM_MAGIC) {
                    close();
                    return false;
                }
            }
        }

        // Farkli surumlu bir bellek bloguna yanlislikla yazmayi engelle
        if (atomicLoadU32(&view_->version) != SHM_VERSION) {
            close();
            return false;
        }

        // 4) MirageUI yeniden acildiginda tampondaki eski loglarin tekrarini engelle
        if (isHost && alreadyExists && skipExistingLogs) {
            discardExistingLogs();
        } else {
            lastSeenLogSeq_ = 0;
            stalledSeq_ = 0;
            stallTicks_ = 0;
        }

        return true;
    }

    void close() {
        if (view_) {
            UnmapViewOfFile(view_);
            view_ = nullptr;
        }
        if (hMap_) {
            CloseHandle(hMap_);
            hMap_ = nullptr;
        }
        lastSeenLogSeq_ = 0;
        stalledSeq_ = 0;
        stallTicks_ = 0;
    }

    bool isOpen() const { return view_ != nullptr; }
    SharedControlBlock* data() const { return view_; }

    // 32-bit ve 64-bit arasi guvenli atomik HWND erisimi
    void setCloneTargetHwnd(HWND hwnd) {
        if (!view_) return;
        atomicStoreU64(&view_->cloneTargetHwnd,
                       static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hwnd)));
    }

    HWND getCloneTargetHwnd() const {
        if (!view_) return nullptr;
        return reinterpret_cast<HWND>(
            static_cast<uintptr_t>(atomicLoadU64(&view_->cloneTargetHwnd)));
    }

    uint32_t getLatestLogSeq() const {
        if (!view_) return 0;
        return static_cast<uint32_t>(
            InterlockedCompareExchange(&view_->logWriteIndex, 0, 0));
    }

    uint32_t getLastSeenLogSeq() const { return lastSeenLogSeq_; }

    void syncLogCursorToLatest() {
        lastSeenLogSeq_ = getLatestLogSeq();
        stalledSeq_ = 0;
        stallTicks_ = 0;
    }

    // Tampondaki mevcut (eski) loglari yeni gelenlere dokunmadan atomik olarak susturur
    void discardExistingLogs() {
        if (!view_) return;
        uint32_t cutoff = getLatestLogSeq();
        for (uint32_t i = 0; i < LOG_RING_CAPACITY; ++i) {
            uint32_t s = atomicLoadU32(&view_->logRing[i].seq);
            if (s != 0 && static_cast<int32_t>(s - cutoff) <= 0) {
                atomicCasU32(&view_->logRing[i].seq, 0, s);
            }
        }
        lastSeenLogSeq_ = cutoff;
        stalledSeq_ = 0;
        stallTicks_ = 0;
    }

    void pushLog(const wchar_t* tag, const wchar_t* msg) {
        if (!view_) return;

        LONG rawIdx = InterlockedIncrement(&view_->logWriteIndex);
        uint32_t seqNum = static_cast<uint32_t>(rawIdx);
        if (seqNum == 0) {
            // 32-bit tasmada 0 sentinel degerini atla
            rawIdx = InterlockedIncrement(&view_->logWriteIndex);
            seqNum = static_cast<uint32_t>(rawIdx);
        }

        uint32_t slot = (seqNum - 1) & (LOG_RING_CAPACITY - 1);

        SYSTEMTIME st{};
        GetLocalTime(&st);

        wchar_t tempBuf[LOG_LINE_MAX_LEN]{};
        formatLogLineW(tempBuf, LOG_LINE_MAX_LEN, st, tag, msg);

        // Once sloti yaziliyor (0) olarak isaretle, sonra metni yaz, en son seq yayinla
        atomicStoreU32(&view_->logRing[slot].seq, 0);
        safeCopyW(view_->logRing[slot].text, LOG_LINE_MAX_LEN, tempBuf);
        atomicStoreU32(&view_->logRing[slot].seq, seqNum);
    }

    // Yirtik okuma korumali, kronolojik ve tekrar etmeyen log okuyucu
    // Kullanim: bridge.pollLogs([](const wchar_t* line, uint32_t seq) { ... });
    template <typename Fn>
    uint32_t pollLogs(Fn&& onLog) {
        if (!view_) return 0;

        uint32_t currentSeq = getLatestLogSeq();
        if (currentSeq == lastSeenLogSeq_) return 0;

        uint32_t behind = currentSeq - lastSeenLogSeq_;
        if (behind > LOG_RING_CAPACITY) {
            lastSeenLogSeq_ = currentSeq - LOG_RING_CAPACITY;
        }

        uint32_t delivered = 0;
        wchar_t localText[LOG_LINE_MAX_LEN]{};

        while (lastSeenLogSeq_ != currentSeq) {
            uint32_t targetSeq = lastSeenLogSeq_ + 1;
            if (targetSeq == 0) {
                lastSeenLogSeq_ = 0;
                continue;
            }

            uint32_t slot = (targetSeq - 1) & (LOG_RING_CAPACITY - 1);
            uint32_t seqBefore = atomicLoadU32(&view_->logRing[slot].seq);

            if (seqBefore == 0) {
                // Yazici su an bu slota yaziyor; bir sonraki tick'te tekrar dene
                // (Yazici surec oldurulduyse 3 tick sonra atla)
                if (stalledSeq_ == targetSeq) {
                    if (++stallTicks_ >= 3) {
                        stalledSeq_ = 0;
                        stallTicks_ = 0;
                        lastSeenLogSeq_ = targetSeq;
                        continue;
                    }
                } else {
                    stalledSeq_ = targetSeq;
                    stallTicks_ = 1;
                }
                break;
            }

            stalledSeq_ = 0;
            stallTicks_ = 0;

            if (seqBefore != targetSeq) {
                // Slot daha yeni bir logla ezilmis veya temizlenmis
                lastSeenLogSeq_ = targetSeq;
                continue;
            }

            safeCopyW(localText, LOG_LINE_MAX_LEN, view_->logRing[slot].text);

            // Seqlock dogrulamasi: kopyalama sirasinda uzerine yazilmadiysa teslim et
            uint32_t seqAfter = atomicLoadU32(&view_->logRing[slot].seq);
            if (seqAfter != targetSeq) {
                lastSeenLogSeq_ = targetSeq;
                continue;
            }

            onLog(localText, targetSeq);
            lastSeenLogSeq_ = targetSeq;
            ++delivered;
        }

        return delivered;
    }

private:
    HANDLE hMap_ = nullptr;
    SharedControlBlock* view_ = nullptr;
    uint32_t lastSeenLogSeq_ = 0;
    uint32_t stalledSeq_ = 0;
    uint32_t stallTicks_ = 0;
};

} // namespace mirage