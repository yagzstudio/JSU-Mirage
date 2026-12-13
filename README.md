<div align="center">

<img src="mirage.svg" alt="JSU-MIRAGE" width="140" />

# JSU-MIRAGE

### Ghost Armor — Windows Ekran Yakalama Kanca Motoru

**GDI + DXGI kancalari, PEB gizleme ve canli pencere klonlama ile
ekran yakalama / uzaktan izleme ajanlarina karsi "hayalet zırh".**

[![Platform](https://img.shields.io/badge/platform-Windows%207%20%2B%20(x64%2Fx86)-0078D4?logo=windows&logoColor=white)](#gereksinimler)
[![Dil](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)](#gereksinimler)
[![Derleyici](https://img.shields.io/badge/MinGW--w64%20%2F%20TDM--GCC-10.3%2B-orange)](#derleme)
[![Lisans](https://img.shields.io/badge/license-MIT-green)](LICENSE)
[![Surum](https://img.shields.io/badge/version-v3.1-8A2BE2)](#surum-notlari)

</div>

---

> ### ⚠️ Sorumlu Kullanim
> Bu proje **egitim, arastirma ve kendi sisteminizde yaptiginiz izleme
> testleri** icin gelistirilmistir. Baskasinin bilgisayarinda izinsiz
> kullanmak, sinav/okul izleme sistemlerini atlatmak veya calisanlari gizlice
> denetlemek **yasadisi ve etik disi** olabilir. Arac yonetici yetkisiyle
> calisir, baska sureclere DLL enjekte eder ve guvenlik urunleri tarafindan
> supheli olarak isaretlenebilir. Ayrintilar icin [SECURITY.md](SECURITY.md)
> dosyasini okuyun. **Tum sorumluluk kullaniciya aittir.**

---

## Icerik

- [Bu Nedir?](#bu-nedir)
- [Ozellikler](#ozellikler)
- [Mimari](#mimari)
- [Bilesenler](#bilesenler)
- [Nasil Calisir?](#nasil-calisir)
  - [Modul A — GDI Ekran Yanilsamasi](#modul-a--gdi-ekran-yanilsamasi)
  - [Modul B — DXGI Masaustu Kopyalama Kancasi](#modul-b--dxgi-masaustu-kopyalama-kancasi)
  - [Modul C — Pencere Basligi Maskeleme](#modul-c--pencere-basligi-maskeleme)
  - [Modul D — Uzaktan Mudahale Kalkani](#modul-d--uzaktan-mudahale-kalkani)
  - [Modul E — Hayalet Zirh (PEB Unlink + NT Cloak)](#modul-e--hayalet-zirh-peb-unlink--nt-cloak)
  - [Goruntu Birlestirici (DecoyCompositor)](#goruntu-birlestirici-decoycompositor)
- [Paylasimli Bellek (IPC) Protokolu](#paylasimli-bellek-ipc-protokolu)
- [Gereksinimler](#gereksinimler)
- [Derleme](#derleme)
- [Kullanim](#kullanim)
- [Klavye Kisayollari](#klavye-kisayollari)
- [Hedef Surecler](#hedef-surecler)
- [Log Etiketleri](#log-etiketleri)
- [Sinirlamalar](#sinirlamalar)
- [Guvenlik Notlari](#guvenlik-notlari)
- [Sorun Giderme](#sorun-giderme)
- [Depo Yapisi](#depo-yapisi)
- [Yol Haritasi](#yol-haritasi)
- [Katki](#katki)
- [Lisans](#lisans)

---

## Bu Nedir?

**JSU-MIRAGE**, Windows uzerinde calisan ekran yakalama ve uzaktan izleme
ajanlarina (NetSupport School, Veyon, TightVNC/UltraVNC, DeskIO vb.) karsi
calisan bir **gorunurluk gizleme / yanilsama** aracidir. Uc parcali bir
mimariden olusur:

1. **`MirageUI.exe`** — yonetici olarak calisan kontrol merkezi. Hedef
   surecleri bulur, icine kanca DLL'ini enjekte eder, tum ozellikleri canli
   olarak acip kapatir ve telemetriyi gosterir.
2. **`MirageHook64.dll` / `MirageHook32.dll`** — hedef surec icinde calisan
   kanca motoru. GDI/DXGI cagrilarini keser, pencere basligini maskeler,
   mudahale komutlarini yutar ve kendini surec listelerinden gizler.
3. **`DummyAgent.exe`** — NetSupport seviyesinde bir **sinif izleme
   simulatoru**. Kanca motorunu test etmek icin gercek bir izleme ajaninin
   yaptigi isi (ekran yakalama, kilit denemesi, denetim) taklit eder.

Motor, yakalanan gercek ekran goruntusunu **paylasimli bellek uzerinden**
veya **`PrintWindow`** ile alir; ardindan bunu kullanici tarafindan secilen
bir **decoy BMP** veya canli klonlanan baska bir pencere ile degistirerek
ekran yakalama ajanina **sahte bir masaustu** sunar. Amac gercek calisma
alanini degil, izleyicinin gordugu kareyi kontrol etmektir.

> **Kisa ozet:** kanca motoru "ekran goruntusu al" cagrilarini yakalar,
> yerine dekont goruntusunu / baska bir pencereyi / canli saati basar.

---

## Ozellikler

| # | Ozellik | Aciklama | Durum |
|---|---|---|---|
| 1 | **GDI Inline Hook** | `BitBlt` / `StretchBlt` fonksiyonlarini inline trampoline ile keser, IAT yedegi ile guclendirir | ✅ |
| 2 | **DXGI VTable Hook** | `IDXGIOutput1::DuplicateOutput` ve `IDXGIOutputDuplication::AcquireNextFrame` sanal tablo kancasi | ✅ |
| 3 | **Pencere Basligi Maskeleme** | Ondeki pencerenin `GetWindowTextW/A` sonucunu sahte baslikla degistirir | ✅ |
| 4 | **Uzaktan Mudahale Kalkani** | `BlockInput` / `SetCursorPos` cagrilarini yutarak uzaktan kilit/surukleme denemelerini engeller | ✅ |
| 5 | **Canli Pencere Klonlama** | Arka plandaki secili pencereyi yakalayip sahte ekran olarak yayinlar | ✅ |
| 6 | **Saat HUD** | Sag alt koseye canli sistem saatini basar (statik goruntunun "donuk" gorunmesini engeller) | ✅ |
| 7 | **Hayalet Zirh** | PEB modul listesinden kendi DLL kaydini koparir + `NtQuerySystemInformation` kancasi | ✅ |
| 8 | **SHM Telemetrisi** | Kilit-siz (lock-free) halka tampon ile canli log ve sayaclar | ✅ |
| 9 | **Tepsi / Kisayol** | Sistem tepsisi menusu, `Ctrl+Alt+L` ve `Ctrl+Alt+H` | ✅ |
| 10 | **Tek Ornek Kilidi** | Global mutex ile cift baslatma engeli | ✅ |
| 11 | **Otomatik Yukseltme (UAC)** | Yonetici degilse kendini `runas` ile yeniden baslatir | ✅ |
| 12 | **Guvenli Tahliye** | Cikista enjekte edilen DLL'leri hedef sureclerden temizler | ✅ |
| 13 | **DPI Farkindaligi** | Yuksek DPI ekranlarda dogru yerlesim ve keskin cizim | ✅ |
| 14 | **x86 + x64 Destegi** | 32-bit ve 64-bit hedef sureclere uygun DLL secimi | ✅ |

---

## Mimari

```mermaid
flowchart LR
    subgraph Admin["Yonetici Oturumu (Session 1)"]
        UI["MirageUI.exe<br/>Kontrol Merkezi<br/>Tray + Watchdog"]
        AG["DummyAgent.exe<br/>Test Tezgahi"]
    end

    SHM[("Global\\JSU_MIRAGE_SHM_V3<br/>bayraklar + telemetri + log<br/>+ decoy yolu + klon HWND")]

    subgraph Target["Hedef Surec (Session 0 / 1)"]
        HOOK["MirageHook64.dll<br/>GDI + DXGI + Baslik + Kalkan<br/>+ PEB Unlink"]
        APP["Izleme Ajani<br/>(tvnserver / veyon / ...)"]
    end

    UI -- "CreateRemoteThread<br/>LoadLibraryW" --> HOOK
    UI <== "seqlock / atomik<br/>paylasimli bellek" ==> SHM
    HOOK <== "read/write" ==> SHM
    HOOK -. "BitBlt / DuplicateOutput<br/>sahte kare" .-> APP
    AG -- "gercek ekran yakalama<br/>(test)" --> HOOK
    UI -- "PrintWindow / klon karesi" --> SHM
```

```text
+-------------------------------+                                    +----------------------------+
|        MirageUI.exe           |    Global\JSU_MIRAGE_SHM_V3        |      MirageHook64.dll      |
|  Kontrol Merkezi (x64, admin) |<========= paylasimli bellek ======>|  Hedef surec icinde calisir |
|                               |   bayraklar / sayaclar / log ring  |                            |
|  - Watchdog (800 ms)          |                                    |  - GDI Inline Trampoline   |
|  - Pencere secici             |                                    |  - DXGI COM VTable Hook    |
|  - Decoy BMP secici           |                                    |  - GetWindowText Maskesi   |
|  - Telemetri paneli           |                                    |  - BlockInput Kalkani      |
+---------------+---------------+                                    |  - PEB Unlink / NT Cloak   |
                |                                                    +-------------+--------------+
                |  CreateRemoteThread(LoadLibraryW)                                |
                +-----------------------> hedef surec <----------------------------+
```

### Katmanlar

| Katman | Dosya | Sorumluluk |
|---|---|---|
| Sunum | `MirageUI.cpp` | Win32 GUI, tepsi, layout, telemetri, kullanici etkilesimi |
| Orkestrasyon | `MirageUI.cpp` | Surec tarama, DLL enjeksiyonu/tahliyesi, watchdog, UAC |
| Kanca Cekirdegi | `MirageHook.cpp` | Inline trampoline, IAT, COM vtable, modul yonetimi |
| Ortak ABI | `MirageShared.hpp` | Paylasimli bellek yapisi, atomik yardimcilar, feature flag'leri |
| Test | `dummyagent.cpp` | Gercek izleme ajanini taklit eden test tezgahi |

---

## Bilesenler

### `MirageUI.exe` — Kontrol Merkezi

- **Yonetici zorunlu:** UAC ile yukseltme, `SeDebugPrivilege` etkinlestirme.
- **Tek ornek:** `Global\JSU_MIRAGE_V3_SINGLE_INSTANCE` mutex'i.
- **Watchdog:** Yanilsama acikken her **800 ms**'de bir hedef surec listesini
  tarar, yeni baslayan ajanlara otomatik kanca enjekte eder.
- **Telemetri:** Her **250 ms**'de bir paylasimli bellekten loglari ve
  sayaclari okur.
- **Guvenli cikis:** `WM_CLOSE` sirasinda watchdog'u durdurur, enjekte
  edilmis tum DLL'leri tahliye eder (`FreeLibrary`).

Arayuzdeki kontrol paneli:

| Buton | Islev |
|---|---|
| **MIRAGE YANILSAMASINI BASLAT** | Ana anahtar (`FLAG_ILLUSION_ACTIVE`) + hedefleri tara/kancala |
| **Kancala** | Hemen tarama yap ve uygun sureclere DLL enjekte et |
| **GDI: ON/OFF** | GDI kancasini ac/kapat |
| **DXGI: ON/OFF** | DXGI kancasini ac/kapat |
| **Baslik: ON/OFF** | Pencere basligi maskelemesini ac/kapat |
| **Kalkan: ON/OFF** | Uzaktan mudahale kalkanini ac/kapat |
| **Klon: ON/OFF** | Canli pencere klonlamayi ac/kapat |
| **Zirh: ON/OFF** | PEB unlink + NT cloak modunu ac/kapat |
| **Tepsi** | Arayuzu sistem tepsisine kucult |
| **Baslik Yaz** | Sahte pencere basligini guncelle |
| **BMP Sec...** | Decoy goruntusunu sec |
| **Pencere Yenile** | Acik pencereleri listele |

### `MirageHook64.dll` / `MirageHook32.dll` — Kanca Motoru

- Hedef surec icinde `DllMain` -> worker thread ile baslar (loader lock'a
  girmez).
- `MirageHook64.dll` 64-bit, `MirageHook32.dll` 32-bit surecler icindir.
- Ayni anda birden fazla hedefe enjekte edilebilir; her surec kendi kopyasini
  calistirir ve paylasimli bellek uzerinden merkezi kontrol merkezine baglanir.
- Kanca kaldirma sirasinda (`shutdown`) calisan kanca sayaci (`g_activeHookCalls`)
  sifira inene kadar bekler; yarim kalmis trampoline birakmaz.

### `DummyAgent.exe` — Test Tezgahi

- "NetSupport Tutor Simulator v2.0 (Agresif Ajan)" arayuzu.
- **GDI** (klasik `BitBlt`), **DYN** ve **DXGI** yakalama modlari.
- **3 saniyelik kilit** testi (`BlockInput`) ve **denetim** (audit) dugmesi.
- Kanca motorunun gercekten calisip calismadigini kanitlamak icin tasarlanmis
  kontrollu bir hedeftir. Uretimde kullanilmaz.

---

## Nasil Calisir?

### Modul A — GDI Ekran Yanilsamasi

```text
BitBlt / StretchBlt  (gdi32.dll)
        │
        ├── Inline trampoline: fonksiyon girizgahina 5-14 baytlik jmp yamasi
        └── IAT yedegi:      import tablosundaki adresleri de degistirir
                │
                ▼
        hookBitBlt()  ──►  DecoyCompositor::renderFrame()
                │              │
                │              ├── canli klon karesi (varsa)
                │              ├── decoy BMP (yoksa varsayilan masaustu)
                │              └── saat HUD (FLAG_LIVE_CLOCK_HUD)
                ▼
        origBitBlt(dc, ...)  ──►  sahte kare hedef DC'ye basilir
```

- **Mini-LDE** (Mini Length Decoder) x86/x64 komut uzunluklarini cozer;
  `endbr64`/`endbr32` (CET), RIP-relative ve `rel32` yonlendirmelerini
  destekler.
- **Dirty-rect** optimizasyonu: yalnizca degisen bolge yeniden cizilir.
- `OBJ_DC` / `MEMDC` hedefleri ayirt edilir; yalnizca ekran yakalama
  baglamlarinda devreye girer.

### Modul B — DXGI Masaustu Kopyalama Kancasi

- `IDXGIOutput1::DuplicateOutput` ve `IDXGIOutputDuplication::AcquireNextFrame`
  sanal tablo slotlari yamanir (slot **22**).
- Once varsayilan `D3D11CreateDevice` cihazi, basarisiz olursa **tum
  adaptorler** taranir (hibrit iGPU/dGPU dizustu sistemleri icin).
- **Session 0** servislerinde donanim DXGI desteklenmedigi icin modul guvenle
  atlanir; GDI + SHM yolu devreye girer.
- Yakalanan doku, `ID3D11Texture2D` -> CPU okunabilir staging texture ->
  decoy yuzeyi seklinde islenir.

### Modul C — Pencere Basligi Maskeleme

- `GetWindowTextW` ve `GetWindowTextA` kancalanir.
- Yalnizca **on plandaki** (`GetForegroundWindow`) pencere icin devreye girer.
- Sahte baslik paylasimli bellekten okunur (varsayilan:
  `Visual Studio Code - Ders_Notlari.cpp`).
- `FLAG_SPOOF_WINDOW` kapaliysa orijinal fonksiyona seffaf sekilde devredilir.

### Modul D — Uzaktan Mudahale Kalkani

- `BlockInput` ve `SetCursorPos` kancalanir.
- Uzaktan kontrol yazilimlarinin fare/klavye kilitleme ve imlec tasima
  denemeleri yutulur, cagri basarili gibi `TRUE` doner.
- Sayac: `absorbedCommands`.

### Modul E — Hayalet Zirh (PEB Unlink + NT Cloak)

1. **Once** `NtQuerySystemInformation` kancasi kurulur (PEB hala saglamken).
2. `PEB->Ldr` icindeki `InLoadOrderModuleList`, `InMemoryOrderModuleList` ve
   `InInitializationOrderModuleList` listelerinden **kendi DLL kaydi
   koparilir**.
3. DLL'in `BaseDllName` tamponu yedeklenir; `FreeLibrary` sirasinda Windows
   loader'i patlamamasi icin geri yuklenir.
4. Surec tarama API'leri (`CreateToolhelp32Snapshot`, `NtQuerySystemInformation`)
   uzerinden DLL gorunmez hale gelir.
5. Sayac: `cloakedScans`.

> Bu modul, bazi EDR/AV urunleriyle cakistigi icin varsayilan olarak **acik**
> gelir; `Zirh: OFF` ile devre disi birakilabilir.

### Goruntu Birlestirici (DecoyCompositor)

Her kare icin oncelik sirasi:

1. **Canli klon karesi** — `Global\JSU_MIRAGE_LIVE_FRAME_V1` paylasimli
   bellegi (seqlock ile tutarli okuma, 3 saniyeden eski kare bayat sayilir).
2. **`PrintWindow` + `PW_RENDERFULLCONTENT`** — yalnizca etkilesimli oturumda;
   tamamen siyah kare `isFrameAllBlack()` ile reddedilir.
3. **Decoy BMP** — `assets\decoy.bmp` veya arayuzden secilen dosya; yoksa
   yerlesik sahte masaustu cizilir.
4. **Saat HUD** — sag alt kose, `FLAG_LIVE_CLOCK_HUD` acikken.

Yuzey `CreateDIBSection` ile 32-bit top-down BGRA olarak tutulur; alfa kanali
`0xFF`'e sabitlenir.

---

## Paylasimli Bellek (IPC) Protokolu

Tum iletisim, `Global\JSU_MIRAGE_SHM_V3` adli tek bir bellek bolumu uzerinden
yapilir. Yapi `#pragma pack(push, 8)` ile hizalanir ve **x86/x64 ABI
uyumlulugu derleme zamaninda `static_assert` ile dogrulanir**.

### `SharedControlBlock` yerlesimi

| Offset | Alan | Tip | Aciklama |
|---:|---|---|---|
| `0` | `magic` | `uint32_t` | `0x4D495247` ("MIRG") — yayinlandi mi? |
| `4` | `version` | `uint32_t` | ABI surumu (**3**) |
| `8` | `activeFlags` | `volatile LONG` | Ozellik bayraklari (bitmask) |
| `12` | `attachedPids` | `volatile LONG` | Kancalanan hedef surec sayisi |
| `16` | `gdiSpoofedFrames` | `volatile LONG` | GDI ile basilan sahte kare |
| `20` | `dxgiSpoofedFrames` | `volatile LONG` | DXGI ile basilan sahte kare |
| `24` | `maskedWindowQueries` | `volatile LONG` | Maskelenen baslik sorgusu |
| `28` | `absorbedCommands` | `volatile LONG` | Yutulan kilitleme/mudahale komutu |
| `32` | `cloakedScans` | `volatile LONG` | Engellenen surec taramasi |
| `36` | `hookErrors` | `volatile LONG` | Kanca hata sayaci |
| `40` | `cloneTargetHwnd` | `uint64_t` | Canli klon hedef penceresi (x86/x64 guvenli) |
| `48` | `decoyBmpPath` | `wchar_t[260]` | Secili decoy BMP yolu |
| `568` | `fakeWindowTitle` | `wchar_t[128]` | Sahte pencere basligi |
| `824` | `logWriteIndex` | `volatile LONG` | Halka tampon yazma sirasi |
| `828` | `logRing[64]` | `LogEntry[64]` | 64 girdilik kilit-siz log halkasi |

Toplam boyut: **29.248 bayt**. `LogEntry` = `seq` (4) + `text[220]` (440) =
**444 bayt**.

### Ozellik bayraklari (`FeatureFlags`)

| Bit | Sabit | Arayuz | Islev |
|---:|---|---|---|
| 0 | `FLAG_ILLUSION_ACTIVE` | Ana anahtar | Tum motoru devreye alir |
| 1 | `FLAG_SPOOF_GDI` | GDI | Inline + IAT GDI kancasi |
| 2 | `FLAG_SPOOF_DXGI` | DXGI | DXGI VTable kancasi |
| 3 | `FLAG_SPOOF_WINDOW` | Baslik | Pencere basligi maskeleme |
| 4 | `FLAG_SHIELD_INPUT` | Kalkan | Uzaktan input kalkani |
| 5 | `FLAG_LIVE_CLONE` | Klon | Canli pencere klonlama |
| 6 | `FLAG_LIVE_CLOCK_HUD` | — | Sag alt kose canli saat |
| 7 | `FLAG_STEALTH_CLOAK` | Zirh | PEB unlink + NT cloak |

### Baslatma protokolu

1. `magic == SHM_MAGIC` ise bolum zaten hazirdir.
2. Degilse `InterlockedCompareExchange` ile `SHM_INIT_IN_PROGRESS` sahiplenilir.
3. Blok sifirlanir, `version` ve varsayilan bayraklar yazilir.
4. **Release barrier** ile `magic` yayinlanir (yaris kosulu engellenir).
5. `version != 3` ise bolum reddedilir (eski surumle karisma olmaz).

Log halkasi **tek yazici / cok okuyucu** mantigiyla calisir: yazici
`logWriteIndex`'i artirir, okuyucu `seq` alanini dogrulayarak kayipsiz tuketir.

---

## Gereksinimler

| Gereksinim | Minimum | Onerilen |
|---|---|---|
| Isletim sistemi | Windows 7 SP1 | Windows 10/11 (21H2+) |
| Mimari | x86 / x64 | x64 |
| Yetki | Yonetici | Yonetici |
| Derleyici | MinGW-w64 g++ 10+ | TDM-GCC 10.3.0 (x64 + x86) |
| SDK basliklari | `windows.h`, `d3d11.h`, `dxgi1_2.h`, `tlhelp32.h`, `commdlg.h` | MinGW-w64 icinde hazir |
| Linker kutuphaneleri | `gdi32`, `user32`, `shell32`, `advapi32`, `comdlg32` | — |

> **Not:** Windows 7 uzerinde GDI kancasi calisir; **DXGI Desktop
> Duplication** yalnizca Windows 8 ve uzerinde desteklenir.

---

## Derleme

### Tek komutla

```bat
cd src
build.bat
```

`build.bat` dort adim calistirir ve ciktilari `..\build\` klasorune yazar:

| Adim | Cikti | Komut ozeti |
|---:|---|---|
| 1 | `build\MirageUI.exe` | x64, `-mwindows -municode -static` |
| 2 | `build\MirageHook64.dll` | x64, `-shared -static` |
| 3 | `build\DummyAgent.exe` | x64, test tezgahi |
| 4 | `build\MirageHook32.dll` + `DummyAgent32.exe` | x86 (32-bit arac zinciri varsa) |

32-bit arac zinciri yoksa 4. adim atlanir ve yalnizca 64-bit hedefler
desteklenir. `MirageUI.exe` her zaman 64-bit derlenir; 32-bit bir ajan
hedefleniyorsa `MirageHook32.dll` gereklidir.

### Manuel derleme

```bat
:: Kontrol merkezi (x64)
g++ MirageUI.cpp -o ..\build\MirageUI.exe -std=c++17 -O2 -DUNICODE -D_UNICODE ^
    -static -municode -mwindows -lgdi32 -luser32 -lshell32 -ladvapi32 ^
    -lcomdlg32 -static-libgcc

:: Kanca motoru (x64)
g++ MirageHook.cpp -o ..\build\MirageHook64.dll -shared -std=c++17 -O2 ^
    -DUNICODE -D_UNICODE -static -lgdi32 -luser32

:: Test tezgahi (x64)
g++ DummyAgent.cpp -o ..\build\DummyAgent.exe -std=c++17 -O2 -DUNICODE ^
    -D_UNICODE -static -municode -mwindows -lgdi32 -luser32

:: Kanca motoru (x86 - opsiyonel)
g++ MirageHook.cpp -o ..\build\MirageHook32.dll -shared -m32 -std=c++17 -O2 ^
    -DUNICODE -D_UNICODE -static -lgdi32 -luser32
```

> Derlenmis ikili dosyalar `.gitignore` sayesinde depoya dahil edilmez.
> Dagitim yaparken `MirageUI.exe` ile ayni klasore `MirageHook64.dll`
> (ve gerekiyorsa `MirageHook32.dll`) koymayi unutmayin.

---

## Kullanim

### 1. Hazirla

```
JSU-Mirage\
├── MirageUI.exe          <-- yonetici olarak calistir
├── MirageHook64.dll      <-- ayni klasorde olmali
├── MirageHook32.dll      <-- 32-bit hedefler icin (opsiyonel)
├── DummyAgent.exe        <-- test icin (opsiyonel)
└── assets\
    └── decoy.bmp         <-- sahte ekran goruntusu (opsiyonel)
```

### 2. Baslat

1. `MirageUI.exe`'yi cift tiklayin. Yonetici degilseniz **UAC** penceresi
   cikar; onaylayin.
2. Arayuz acilir, tepsi simgesi belirir ve log panelinde
   `HAZIR | JSU-MIRAGE v3.1 Ghost Armor hazir` mesaji gorunur.

### 3. Test tezgahi (opsiyonel ama onerilir)

1. `DummyAgent.exe`'yi baslatin.
2. Arayuzde **Kancala**'ya basin. Log'da
   `ENJEKSIYON | PID xxxx | MirageHook64.dll enjekte edildi` gorunmelidir.
3. **MIRAGE YANILSAMASINI BASLAT**'a basin. Tezgahin yakaladigi goruntu
   artik decoy masaustune donusur; "Sahte Kare" sayaci artar.

### 4. Gercek kullanim

1. **MIRAGE YANILSAMASINI BASLAT** — ana anahtar. Watchdog hedef ajanlari
   otomatik bulur.
2. Isterseniz tek tek modulleri acip kapatabilirsiniz (GDI, DXGI, Baslik,
   Kalkan, Klon, Zirh).
3. **Baslik Yaz** ile sahte pencere basligini degistirin.
4. **BMP Sec...** ile decoy goruntusunu secin; bosluk birakirsaniz
   `assets\decoy.bmp` kullanilir.
5. **Klon** icin acilir listeden bir pencere secin; o pencere canli olarak
   sahte ekran yerine yayinlanir.
6. **Tepsi** ile arayuzu gizleyin. Tepsideki simgeye sag tiklayarak geri
   acabilirsiniz.

### 5. Kapat

Tepsi menusu -> **Guvenli Cikis**. Uygulama once watchdog'u durdurur, ardindan
enjekte ettigi DLL'leri hedef sureclerden tahliye eder ve kancalari geri alir.

> Pencereyi **X** ile kapatmak da guvenli cikis yapar; ancak islem uzun
> surebilir (kanca temizligi tum hedeflerde tamamlanana kadar bekler).

---

## Klavye Kisayollari

| Kisayol | Islev |
|---|---|
| `Ctrl + Alt + L` | Yanilsama modunu ac / kapat (ana anahtar) |
| `Ctrl + Alt + H` | Kontrol merkezini gizle / goster |

Kisayol baska bir uygulama tarafindan kullaniliyorsa log'a `UYARI` satiri
duser; bu durumda tepsi menusunu kullanin.

---

## Hedef Surecler

Varsayilan hedef listesi `MirageUI.cpp` icindeki `targetExes` kumesindedir.
Karsilastirma **kucuk harfe cevrilmis** `.exe` adi uzerinden yapilir.

| Surec | Urun / Rol |
|---|---|
| `client32.exe`, `runplugin.exe` | NetSupport School ogrenci/eklenti |
| `tvnserver.exe`, `winvnc.exe` | TightVNC / UltraVNC sunucu |
| `veyon-worker.exe`, `veyon-server.exe` | Veyon izleme |
| `student.exe` | Genel ogrenci ajani |
| `deskio-student.exe`, `deskio-teacher.exe`, `deskio-agent.exe`, `deskio-service.exe` | DeskIO ailesi |
| `dummyagent.exe`, `dummyagent32.exe` | JSU-MIRAGE test tezgahi |

Yeni bir hedef eklemek icin `MirageUI.cpp` icindeki `targetExes` kumesine
kucuk harfli dosya adini ekleyip yeniden derleyin.

---

## Log Etiketleri

Arayuzun alt panelinde gorunen canli telemetri su etiketlerle gelir:

| Etiket | Anlami |
|---|---|
| `SYS` | Genel sistem mesaji |
| `HAZIR` | Motor basariyla baslatildi |
| `MODUL` | Kanca modulu durumu (orn. "DXGI ... hazir") |
| `ENJEKSIYON` | DLL bir surece basariyla yuklendi |
| `HATA` | Enjeksiyon / kanca hatasi (`GetLastError` ile) |
| `TARAMA` | Hedef surec taramasi sonucu |
| `DURUM` | Ana anahtar acildi/kapandi |
| `AYAR` | Baslik gibi yapilandirma degisikligi |
| `VARLIK` | Decoy BMP yuklendi/degisti |
| `KLON` | Canli klon hedefi secildi/degisti |
| `BILGI` | Bilgilendirme (orn. Session 0 tespiti) |
| `UYARI` | Onemli ama kritik olmayan durum |
| `CEKIRDEK` | Kanca temizligi tamamlandi |

---

## Sinirlamalar

1. **Ayni bit genisligi zorunlulugu:** 32-bit bir surece yalnizca
   `MirageHook32.dll`, 64-bit bir surece yalnizca `MirageHook64.dll`
   enjekte edilebilir. `MirageUI.exe` 64-bit oldugu icin her iki hedefi de
   yonetebilir; ancak 32-bit DLL icin 32-bit arac zinciri gerekir.
2. **Korumali surecler (PPL) ve kernel anti-cheat:** `PROCESS_VM_WRITE`
   engellendigi icin enjeksiyon basarisiz olur.
3. **Session 0 sinirlari:** DXGI Desktop Duplication servis oturumunda
   calismaz; GDI + paylasimli bellek yolu kullanilir.
4. **Yakalama yontemi:** Windows Graphics Capture, fiziksel kamera, HDMI
   capture card, kernel seviyesinde ekran filtresi gibi yollar bu aracin
   kapsami disindadir. Arac yalnizca **GDI** ve **DXGI Desktop Duplication**
   yollarini etkiler.
5. **Gorsel tutarlilik:** Canli klon karesi 3 saniyeden eskiyse bayat sayilir
   ve statik decoy'a donulur; bu, donmus goruntuden kaynaklanan supheyi
   azaltmak icin tasarlanmistir.
6. **Antivirus / EDR:** Imzasiz DLL enjeksiyonu ve PEB unlinking nedeniyle
   yanlis pozitifler beklenir. Test icin sanal makine onerilir.
7. **Kararsizlik riski:** Kanca motoru baska bir surecin adres alanina kod
   yamalar; hedef uygulama surumune gore cokme yasanabilir. Guvenli cikis
   kancalari geri alir ama her zaman garanti edilemez.

---

## Guvenlik Notlari

Ayrintili tehdit modeli ve bildirim sureci icin **[SECURITY.md](SECURITY.md)**
dosyasina bakin. Ozet:

- Arac **yonetici** olarak calisir ve **SYSTEM sureclerine** DLL enjekte
  edebilir. Yalnizca sahibi oldugunuz makinelerde kullanin.
- `Global\JSU_MIRAGE_SHM_V3` bolumu oturumlar arasi erisim icin **NULL DACL**
  ile olusturulur; cok kullanicili sistemlerde kullanmayin.
- Uygulamayi `C:\Program Files\JSU-Mirage` gibi **yalnizca yoneticinin
  yazabildigi** bir klasore kurun. Aksi halde `MirageHook*.dll` degistirilerek
  yetki yukseltme yapilabilir.
- Ikili dosyalari yalnizca kaynaktan kendiniz derleyin; hazir `.exe`
  indirmeyin.
- Bu arac **sinav / okul izleme sistemlerini atlatmak** icin degil, izleme
  yazilimlarinin gorunurluk davranisini **test etmek** icin tasarlanmistir.

---

## Sorun Giderme

| Belirti | Olasi neden | Cozum |
|---|---|---|
| `UAC` istemi gelmiyor / arac yonetici baslamiyor | `relaunchAsAdmin` basarisiz | `MirageUI.exe`'ye sag tik -> **Yonetici olarak calistir** |
| `Shared Memory IPC olusturulamadi` | Oturum izinleri / guvenlik yazilimi | Yonetici olarak calistirin, AV'yi test icin devre disi birakin |
| `PID x \| OpenProcess basarisiz (5)` | Hedef SYSTEM/PPL korumali | `SeDebugPrivilege` acik mi kontrol edin; korumali surecler desteklenmez |
| Kanca yuklendi ama sayaclar `0` | Hedef surec farkli butunluk seviyesinde | Hedefi de yonetici olarak baslatin veya servis hedefleyin |
| `DXGI: ON` ama goruntu degismiyor | Session 0 servisi veya DXGI desteklenmiyor | GDI modunu kullanin; `BILGI` logunu kontrol edin |
| `Eksik DLL dosyasi: MirageHook32.dll` | 32-bit hedef var ama DLL derlenmemis | 32-bit arac zinciri kurup `-m32` ile derleyin |
| Antivirus `MirageHook64.dll`'i siliyor | Imzasiz enjeksiyon/PEB unlink | Test VM'inde calisin; depo sahibinden imza beklemeyin |
| `Ctrl+Alt+L` calismiyor | Kisayol baska uygulamada | Tepsi menusunu kullanin, cakisan uygulamayi kapatin |
| Pencere basligi degismiyor | `FLAG_SPOOF_WINDOW` kapali veya pencere on planda degil | **Baslik: ON** yapin ve pencereyi one getirin |
| Cikista `tahliye` uzun suruyor | Hedef surec mesgul / kanca icinde bekliyor | Biraz bekleyin; zorlamak icin hedefi kapatmayin |

---

## Depo Yapisi

```text
JSU-Mirage/
├── .gitattributes          # Satir sonu / ikili dosya kurallari
├── .gitignore              # build/, *.exe, *.dll, kisisel BMP'ler
├── LICENSE                 # MIT
├── README.md               # Bu dosya
├── SECURITY.md             # Tehdit modeli ve bildirim sureci
├── mirage.svg              # Prizma temali logo
├── assets/
│   └── README.md           # decoy.bmp kullanimi
└── src/
    ├── MirageShared.hpp    # Ortak ABI: SHM yapisi, atomikler, bayraklar
    ├── MirageHook.cpp      # Kanca motoru (GDI/DXGI/PEB/Input/Title)
    ├── MirageUI.cpp        # Kontrol merkezi + injector + watchdog
    ├── dummyagent.cpp      # Test tezgahi (izleme ajani simulatoru)
    └── build.bat           # x64 + x86 derleme betigi
```

---

## Yol Haritasi

- [ ] Windows Graphics Capture (WGC) kancasi
- [ ] Imaj tabanli decoy secimi (PNG/JPEG destegi)
- [ ] Coklu monutor icin ayri decoy yapilandirmasi
- [ ] Yapilandirma dosyasi (`mirage.ini`) ile hedef surec listesi
- [ ] Imzalama ve surum kontrolu
- [ ] Otomatik testler (DummyAgent senaryolari)

---

## Katki

1. Depoyu forklayin ve `main` dalindan yeni bir dal acin.
2. Degisikligi kucuk, odakli tutun; mevcut kod stiline (Turkce yorumlar,
   `mirage` namespace'i, `_snwprintf` + boyut sabiti) uyun.
3. Derlemenin hatasiz gectigini dogrulayin (`src\build.bat`).
4. Guvenlikle ilgili konulari **issue olarak acmayin**; `SECURITY.md`
   surecini izleyin.
5. Pull request aciklamasinda degisikligin amacini ve test adimlarini yazin.

---

## Lisans

Bu proje **MIT Lisansi** ile lisanslanmistir. Ayrintilar icin
[LICENSE](LICENSE) dosyasina bakin.

```text
Copyright (c) 2026 yagzstudio
```

---

<div align="center">

**JSU-MIRAGE v3.1 — Ghost Armor**

*Bu arac yalnizca egitim, arastirma ve yetkili testler icin tasarlanmistir.*

</div>
