# Guvenlik Politikasi

## Kapsam

JSU-MIRAGE bilincli olarak **baska sureclere DLL enjekte eden**, **fonksiyon
kancalayan (inline trampoline / IAT / COM vtable)** ve **PEB modul listesini
degistiren** bir arastirma aracidir. Bu davranislar antivirus ve EDR urunleri
tarafindan dogal olarak "supheli" siniflandirilir. Bu bir hata degil, aracin
tasariminin dogal sonucudur.

Bu depo yalnizca **kaynak kodu** icerir. Derlenmis ikili dosyalar, sistem
ikilileri ve kisisel ekran goruntuleri depoya dahil edilmez.

## Desteklenen Surumler

| Bilesen | Surum |
| --- | --- |
| JSU-MIRAGE (Hook Engine) | v3.1 |
| MirageUI | v3.1 |
| DummyAgent | v2.0 |

Yalnizca `main` dalindaki en guncel kaynak desteklenir.

## Guvenlik Acigi Bildirimi

Bir guvenlik acigi bulduysaniz lutfen **herkese acik issue acmayin**.

1. GitHub uzerinden **private security advisory** olusturun
   (`Security` sekmesi -> `Advisories` -> `New draft security advisory`).
2. Advisory olusturulamazsa depo sahibine GitHub profili uzerinden ulasin.
3. Bildirime su bilgileri ekleyin:
   - Etkilenen bilesen ve surum,
   - Yeniden uretme adimlari,
   - Beklenen / gerceklesen davranis,
   - Varsa PoC veya ekran goruntusu (gizli bilgi icermeyecek sekilde).

Geri bildirim hedefi: **72 saat icinde ilk yanit**, dogrulanan bulgular icin
duzeltme yayinlandiginda advisory uzerinden tesekkur.

## Tasarimdan Kaynaklanan Bilinen Riskler

Bu maddeler "guvenlik acigi" degil, aracin dogasi geregi kabul edilen
tasarim kararlaridir. Kullanmadan once okuyun:

1. **Yonetici yetkisi:** `MirageUI.exe` UAC ile yukseltilmis olarak calisir,
   `SeDebugPrivilege` acar ve SYSTEM sureclerine DLL enjekte edebilir. Bu,
   uygulamanin sahip oldugu yetki seviyesini sistem yoneticisi seviyesine
   cikarir. Yalnizca sahibi oldugunuz makinelerde calistirin.
2. **`Global\` isimli paylasimli bellek:** `Global\JSU_MIRAGE_SHM_V3`
   bolumu, oturumlar arasi (Session 0 <-> Session 1) haberlesme icin
   **NULL DACL** ile olusturulur. Bu nedenle ayni makinedeki her yerel surec
   kontrol blogunu okuyabilir/yazabilir. Cok kullanicili, terminal sunucusu
   veya RDP oturumlarinin paylasildigi sistemlerde kullanmayin.
3. **Imzasiz ikililer:** Derlenen cikti kod imzalanmaz. Ikili dosyalari
   yalnizca kaynaktan kendiniz derleyerek uretin; internetten indirdiginiz
   "hazir exe" dosyalarina guvenmeyin.
4. **DLL arama yolu / yetki yukseltme:** Uygulama, `MirageHook*.dll`
   dosyalarini kendi klasorunden yukler. Klasor standart kullanicilar
   tarafindan yazilabilir bir konumdaysa (orn. `Downloads`), dusuk yetkili
   bir kullanici DLL'i degistirip yonetici tarafindan SYSTEM sureclerine
   enjekte edilmesini saglayabilir. **Kurulumu `C:\Program Files\JSU-Mirage`
   gibi yalnizca yoneticinin yazabildigi bir klasore yapin.**
5. **EDR / AV etkilesimi:** PEB unlinking ve `NtQuerySystemInformation`
   kancasi guvenlik urunlerinin surec gorunurlugunu bozabilir. Test
   makinelerinde veya sanal makinede calistirin.
6. **Kaynak kod enjeksiyonu:** Arac, hedef surecin adres alanina kod
   yazmaz; yalnizca `LoadLibraryW` ile DLL yukler ve fonksiyon girizgahlarini
   yamalar. Yine de hedef surec icinde kod calistirdigi icin kararsizlik
   (crash) riski vardir.

## Sorumlu Kullanim

Bu arac **egitim, arastirma ve kendi sisteminizde yaptiginiz izleme testleri**
icin tasarlanmistir. Baskasinin bilgisayarinda izinsiz kullanmak, sinav /
okul izleme sistemlerini atlatmak veya calisanlari denetlemek amaciyla
kullanmak yasadisi ve etik disi olabilir. Tum sorumluluk kullaniciya aittir.

## Bu Depoda Tutulmayanlar

- Derlenmis `.exe` / `.dll` dosyalari (`build/` .gitignore'dadir),
- `assets/*.bmp` gibi kisisel ekran goruntuleri,
- Sertifika, anahtar, token veya parola iceren dosyalar,
- Sistem ikilileri (orn. `cmd.exe`) ve arsiv dosyalari.
