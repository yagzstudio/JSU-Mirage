# assets / Varliklar

Bu klasor **kullaniciya ozel** gorsel varliklar icin ayrilmistir ve depoya
bos olarak eklenir (`.gitignore` icindeki `assets/*.bmp` kurali sayesinde
kisisel ekran goruntuleri yanlislikla commit edilmez).

## `decoy.bmp`

Uygulama acilirken `assets\decoy.bmp` dosyasini otomatik olarak arar. Dosya
varsa `MirageUI` bunu paylasimli bellege yazar ve kanca motoru yakalama
sirasinda bu goruntuyu "sahte ekran" olarak kullanir.

- **Format:** 24 veya 32-bit, sikistirilmamis BMP (`BI_RGB`).
- **Boyut:** Yakalanan hedef alanla ayni olmak zorunda degildir; motor
  `StretchBlt` ile olceklendirir. Yine de en iyi sonuc icin hedef ekran
  cozunurlugune yakin bir gorsel kullanin.
- **Icerik:** Kisisel bilgi, gercek ekran goruntusu, kimlik fotografi vb.
  **koymayin.** Not defteri, bos masaustu veya notr bir arka plan tercih edin.

Dosyayi arayuzden de secebilirsiniz:

> **BMP Sec...** -> istediginiz `.bmp` dosyasini secin. Secim yalnizca calisma
> aninda gecerlidir; diske yazilmaz.

## Logo

Depo kokundeki `mirage.svg` projenin prizma temali logosudur ve README
dosyasinda kullanilir. SVG oldugu icin her cozunurlukte bozulmadan olceklenir.
