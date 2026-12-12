# Testler Nasıl Yapılır?

Bu rehberi takip etmek için yazılım bilmen gerekmez. Her adımdaki gri kutunun içindeki komutu kopyala, PowerShell'e yapıştır ve **Enter**'a bas.

---

## Adım 1 — PowerShell'i aç

1. Klavyede **Windows** tuşuna bas.
2. `powershell` yaz.
3. Çıkan **Windows PowerShell** uygulamasına tıkla.

Mavi ya da siyah bir pencere açılacak. Bütün komutları bu pencereye yapıştıracaksın.

> **Yapıştırma ipucu:** PowerShell penceresinde **farenin sağ tuşuna** tıklamak, kopyaladığın komutu yapıştırır.

---

## Adım 2 — Oyunun klasörüne geç

```powershell
cd "$env:USERPROFILE\OneDrive - Yildiz Technical University\Masaüstü\Game_of_Life"
```

Hata çıkmadıysa bu adım tamamdır; ekranda bir şey yazmaması normaldir.

> **Yeni bir PowerShell penceresi açarsan** bu adımı tekrar yapman gerekir.

---

## Adım 3 — Kod doğru çalışıyor mu? (birim testleri)

```powershell
python -m unittest test_game_of_life -v
```

**Doğru çalışıyorsa:** Satırların sonunda `ok` yazar, en altta da şuna benzer bir sonuç görünür:

```
Ran 13 tests in 0.5s

OK
```

**Bir sorun varsa:** En altta `FAILED` yazar.

> **`python` tanınmadı hatası alırsan:** Komutta `python` yerine `py` yazıp tekrar dene. Bu rehberdeki bütün komutlar için aynısı geçerli.

---

## Adım 4 — Gerekli ek programları kur (sadece bir kez)

Ölçüm ve grafik adımları için iki ek paket gerekir. Bu komutu yalnızca ilk seferde çalıştırman yeterli:

```powershell
python -m pip install numpy matplotlib
```

Kurulum bittiğinde en altta `Successfully installed` yazar. Paketler zaten kuruluysa `Requirement already satisfied` yazar; bu da sorun değildir.

---

## Adım 5 — Hız ve bellek ölçümünü yap

```powershell
python benchmark.py
```

- Ölçüm **birkaç dakika** sürer. Ekranda satırlar akmaya devam ettiği sürece bekle.
- Ölçüm sırasında bilgisayarda başka bir şey yapma; tarayıcıyı ve diğer programları kapatmak daha doğru sonuç verir.
- Ölçüm bittiğinde en altta `Sonuçlar:` yazar.

Sonuçlar klasörün içinde yeni oluşan **`results`** klasörüne kaydedilir.

> **Daha kısa bir deneme yapmak istersen** (yaklaşık 1 dakika sürer):
> ```powershell
> python benchmark.py --sizes 100 200 400 --generations 50
> ```

---

## Adım 6 — Tabloyu ve grafikleri oluştur

```powershell
python plot_results.py
```

Bu komut ekrana bir tablo yazar ve `results` klasörüne şu dosyaları kaydeder:

| Dosya | İçeriği |
|---|---|
| `tablo.md` | Sonuç tablosu |
| `sure_grafik.png` | Çalışma süresi grafiği |
| `hucre_basi_sure.png` | Hücre başına düşen süre grafiği |
| `bellek_grafik.png` | Bellek kullanımı grafiği |

`results` klasörünü açmak için:

```powershell
explorer results
```

---

## Sonuç dosyaları ne anlatıyor?

| Dosya | Ne işe yarar |
|---|---|
| `system_info.txt` | Bilgisayarın özellikleri: işlemci, RAM ve Python sürümü. Raporda "deney ortamı" kısmına yazılır. |
| `python_summary.csv` | Her ızgara boyutu için 3 ölçümün ortalaması. Excel ile açılabilir. |
| `python_raw.csv` | Her ölçümün tek tek sonucu. |

CSV dosyalarındaki önemli sütunlar:

| Sütun | Anlamı |
|---|---|
| `size` | Izgaranın boyutu (örneğin 400, 400×400 hücre demektir) |
| `sim_s` | Çalışma süresi, saniye cinsinden. Asıl karşılaştırılacak değer budur. |
| `peak_mem_mb` | Kullanılan en yüksek bellek, MB cinsinden |
| `cpu_pct` | İşlemci kullanım yüzdesi |
| `population` | Oyunun sonunda kalan canlı hücre sayısı |

---

## C++ yazan arkadaş için not

Ölçümde tahtanın dışı ölü kabul edilir (kenardaki hücrenin tahta dışına düşen komşuları 0 sayılır). C++ sürümü aynı ayarlarla (aynı kenar kuralı, aynı ızgara boyutları, aynı nesil sayısı ve aynı başlangıç ızgarası) çalıştırılırsa, `population` sütunundaki değerlerin iki dilde de **aynı** çıkması gerekir. Değerler farklı çıkıyorsa iki program aynı işi yapmıyor demektir.

C++ sonuçları `results` klasörüne `cpp_summary.csv` adıyla ve aynı sütunlarla kaydedilir, `impl` sütununa da `cpp` yazılırsa, Adım 6'daki grafikler iki dili birlikte gösterir.
