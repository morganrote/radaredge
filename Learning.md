# Belajar FMCW Radar DSP pada PSoC Edge E84
## Jurnal Investigasi Register, Konfigurasi PLL, dan Pengolahan Sinyal Radar

**Platform:** Infineon PSoC Edge E84 AI Kit  
**Radar:** Infineon BGT60TR13C  
**Core pemroses:** ARM Cortex-M55  
**Bahasa pemrograman:** C  
**Tahap proyek:** Investigasi konfigurasi radar sebelum implementasi Range FFT

---

# 1. Tujuan Proyek

Tujuan utama proyek ini adalah membangun sistem pengolahan sinyal radar FMCW menggunakan PSoC Edge E84.

Kita ingin agar mikrokontroler dapat melakukan pengolahan sinyal radar secara mandiri, mulai dari mengambil data ADC hingga menghasilkan estimasi jarak objek.

Alur sistem yang ingin dibangun:

```text
BGT60TR13C
     |
     v
ADC Samples
     |
     v
Raw Radar Data
     |
     v
DC Removal
     |
     v
Hann Window
     |
     v
128-point Range FFT
     |
     v
Magnitude Calculation
     |
     v
Chirp Integration
     |
     v
Peak Detection
     |
     v
Range Calculation
     |
     v
USB CDC Serial Output
```

Setelah algoritma dasar berhasil, kita akan membandingkan implementasi:

- Scalar C.
- ARM Helium / MVE.
- CMSIS-DSP jika sesuai dengan toolchain dan konfigurasi perangkat.

Tujuannya bukan sekadar membuat radar bekerja, tetapi juga memahami performa DSP pada Cortex-M55.

---

# 2. Memahami Konfigurasi Radar

File yang pertama kali kita investigasi:

```text
proj_cm55/driver/radar/radar_settings.h
```

File ini berisi konfigurasi radar, termasuk frekuensi awal, frekuensi akhir, jumlah sampel, jumlah chirp, dan sampling rate.

Konfigurasi saat ini:

```c
#define XENSIV_BGT60TRXX_CONF_DEVICE \
    (XENSIV_DEVICE_BGT60TR13C)

#define XENSIV_BGT60TRXX_CONF_START_FREQ_HZ \
    (61020000000)

#define XENSIV_BGT60TRXX_CONF_END_FREQ_HZ \
    (61480000000)

#define XENSIV_BGT60TRXX_CONF_NUM_SAMPLES_PER_CHIRP \
    (128)

#define XENSIV_BGT60TRXX_CONF_NUM_CHIRPS_PER_FRAME \
    (16)

#define XENSIV_BGT60TRXX_CONF_NUM_RX_ANTENNAS \
    (1)

#define XENSIV_BGT60TRXX_CONF_SAMPLE_RATE \
    (2352941)
```

## 2.1 Menghitung bandwidth

Bandwidth merupakan selisih antara frekuensi akhir dan frekuensi awal.

\[
B=f_{\text{end}}-f_{\text{start}}
\]

Dengan konfigurasi kita:

\[
B=61.48-61.02=0.46\text{ GHz}
\]

Jadi:

\[
B=460\text{ MHz}
\]

### Mengapa kita menghitung bandwidth?

Bandwidth menentukan kemampuan radar membedakan dua objek yang berdekatan dalam arah jarak.

Resolusi jarak teoritis FMCW:

\[
\Delta R=\frac{c}{2B}
\]

Dengan:

- \(c\) = kecepatan cahaya.
- \(B\) = bandwidth chirp.

Hasilnya:

\[
\Delta R=
\frac{299792458}{2(460\times10^6)}
\]

\[
\boxed{\Delta R\approx0.326\text{ m}}
\]

Artinya, berdasarkan bandwidth penuh tersebut, resolusi jarak teoritis sekitar 32,6 cm.

Perlu diingat bahwa resolusi ini berbeda dari akurasi pengukuran jarak. Akurasi juga dipengaruhi SNR, konfigurasi radar, pemrosesan sinyal, dan kalibrasi.

---

# 3. Memahami Jumlah Sampel dan Struktur Data

Konfigurasi kita:

- 128 sampel per chirp.
- 16 chirp per frame.
- 1 kanal penerima (RX).

Jumlah sampel per frame:

\[
N_{\text{frame}}=
N_{\text{sample}}\times N_{\text{chirp}}\times N_{\text{RX}}
\]

\[
N_{\text{frame}}=128\times16\times1
\]

\[
\boxed{N_{\text{frame}}=2048}
\]

Karena setiap sampel disimpan sebagai `uint16_t`, kebutuhan memori:

\[
2048\times2=4096\text{ byte}
\]

Inilah alasan mengapa payload raw radar kita berukuran 4096 byte.

## 3.1 Mengapa kita harus memahami struktur data?

Sebelum melakukan FFT, kita harus mengetahui bagaimana sampel disusun di dalam memori.

Jika susunannya adalah:

```text
Frame
 ├── Chirp 0: 128 samples
 ├── Chirp 1: 128 samples
 ├── Chirp 2: 128 samples
 ...
 └── Chirp 15: 128 samples
```

Maka pengambilan chirp ke-\(i\) dapat dilakukan dengan:

```c
uint16_t *chirp_data = &radar_data[i * 128];
```

Namun, susunan ini tetap harus dikonfirmasi dari implementasi FIFO driver dan data aktual. Jangan langsung menganggap layout memori pasti sesuai dengan asumsi tersebut.

---

# 4. Menelusuri Fungsi Pembacaan Radar

File yang kita periksa:

```text
proj_cm55/driver/radar/radar.c
```

Fungsi penting:

```c
radar_read_data()
```

Di dalam fungsi tersebut terdapat pemanggilan:

```c
xensiv_bgt60trxx_get_fifo_data(
    &bgt60_obj.dev,
    data,
    num_samples
);
```

## 4.1 Apa itu FIFO?

FIFO adalah singkatan dari First In, First Out.

FIFO merupakan buffer yang mengeluarkan data berdasarkan urutan masuknya.

Dalam konteks radar:

1. Radar melakukan akuisisi sinyal.
2. ADC mengubah sinyal analog menjadi sampel digital.
3. Sampel disimpan dalam FIFO radar.
4. Mikrokontroler membaca sampel melalui SPI.

Mengapa kita menelusuri fungsi ini?

Karena kita harus memahami bagaimana data berpindah dari perangkat radar ke RAM PSoC Edge E84.

Kita perlu memastikan:

- Jumlah sampel yang dibaca.
- Format sampel.
- Urutan sampel.
- Hubungan sampel dengan chirp.
- Apakah data perlu dikonversi atau diproses sebelum FFT.

## 4.2 Lokasi penyisipan algoritma DSP

Pada `main.c`, alur saat ini adalah:

```c
if (radar_is_data_available())
{
    radar_read_data(
        radar_data,
        radar_num_samples
    );

    // Existing USB streaming
}
```

Tempat yang ideal untuk eksperimen DSP adalah setelah pembacaan radar berhasil.

```text
radar_read_data()
       |
       v
DSP Processing
       |
       v
Existing USB Streaming
```

Untuk tahap awal, jalur streaming raw sebaiknya dipertahankan sebagai baseline. Dengan demikian, kita bisa membandingkan hasil pemrosesan dengan data mentah.

---

# 5. Memahami register radar

Kita kemudian menemukan file konfigurasi register:

```text
proj_cm55/driver/radar/radar_settings.h
```

Di dalamnya terdapat:

```c
const uint32_t register_list[] = {
    0x11e8270UL,
    0x3088210UL,
    0x9e967fdUL,
    // ...
    0x61f51fe8UL,
    0x630000a4UL,
    0x65000252UL,
    0x67000080UL,
    0x69000000UL,
    0x6b000000UL,
    0x6d000000UL,
    0x6f092910UL,
    // ...
};
```

Pertanyaan awal kita:

**Apakah angka-angka ini merupakan alamat register biasa atau data konfigurasi yang dikodekan?**

Untuk menjawabnya, kita menelusuri driver Infineon.

Lokasi dependency:

```text
../mtb_shared/sensor-xensiv-bgt60trxx/release-v2.0.0/
```

File yang diperiksa:

```text
xensiv_bgt60trxx.c
xensiv_bgt60trxx.h
xensiv_bgt60trxx_regs.h
```

## 5.1 Mengapa kita memeriksa source code dependency?

Dokumentasi konfigurasi tingkat aplikasi tidak selalu menjelaskan format data secara lengkap.

Source code driver menunjukkan bagaimana data benar-benar diproses sebelum dikirim ke perangkat.

Dalam engineering, ini disebut source-code inspection atau reverse tracing terhadap implementasi driver.

Kita tidak menebak format data berdasarkan bentuk angka. Kita mencari fungsi yang menggunakannya.

---

# 6. Memahami format encoded register word

Kita menemukan fungsi:

```c
int32_t xensiv_bgt60trxx_config(
    xensiv_bgt60trxx_t* dev,
    const uint32_t* regs,
    uint32_t len
)
```

Di dalam fungsi tersebut:

```c
uint32_t val = regs[reg_idx];

uint32_t reg_addr =
    ((val & XENSIV_BGT60TRXX_SPI_REGADR_MSK) >>
     XENSIV_BGT60TRXX_SPI_REGADR_POS);

uint32_t reg_data =
    ((val & XENSIV_BGT60TRXX_SPI_DATA_MSK) >>
     XENSIV_BGT60TRXX_SPI_DATA_POS);
```

Ini merupakan temuan penting.

Artinya, setiap elemen `register_list[]` terdiri dari dua bagian:

1. Alamat register.
2. Data yang akan ditulis ke register tersebut.

## 6.1 Mencari definisi mask dan posisi bit

Awalnya kita menjalankan:

```bash
grep -n -A8 -B5 \
"SPI_REGADR_MSK\|SPI_REGADR_POS\|SPI_DATA_MSK\|SPI_DATA_POS" \
../mtb_shared/sensor-xensiv-bgt60trxx/release-v2.0.0/xensiv_bgt60trxx_regs.h
```

Perintah tersebut tidak menghasilkan output.

Mengapa?

Karena definisi macro ternyata berada di `xensiv_bgt60trxx.c`, bukan `xensiv_bgt60trxx_regs.h`.

Kita kemudian memperluas pencarian:

```bash
grep -R -n -E \
"SPI_REGADR_MSK|SPI_REGADR_POS|SPI_DATA_MSK|SPI_DATA_POS" \
../mtb_shared/sensor-xensiv-bgt60trxx/release-v2.0.0
```

Hasilnya:

```c
#define XENSIV_BGT60TRXX_SPI_REGADR_MSK \
    (0xFE000000UL)

#define XENSIV_BGT60TRXX_SPI_REGADR_POS \
    (25U)

#define XENSIV_BGT60TRXX_SPI_DATA_MSK \
    (0x00FFFFFFUL)

#define XENSIV_BGT60TRXX_SPI_DATA_POS \
    (0U)
```

## 6.2 Teori bit masking

Bit masking adalah teknik untuk mengambil atau mengubah bagian tertentu dari sebuah bilangan biner.

Operator AND (`&`) digunakan untuk mempertahankan bit yang mask-nya bernilai 1.

Contoh sederhana:

```text
Data : 10110110
Mask : 11110000
       --------
Hasil: 10110000
```

Dengan demikian, kita dapat mengambil sebagian bit dari sebuah register atau bilangan.

Operator shift kanan (`>>`) kemudian menggeser bit ke posisi yang lebih mudah digunakan.

## 6.3 Rumus decoding

Alamat register:

\[
A=(W\ \&\ 0xFE000000)\gg25
\]

Data register:

\[
D=W\ \&\ 0x00FFFFFF
\]

Keterangan:

- \(W\) = encoded register word.
- \(A\) = register address.
- \(D\) = register data.

Inilah dasar matematis untuk mendekode konfigurasi register radar.

---

# 7. Hasil decoding PLL1

Kita menemukan bahwa BGT60TR13C memiliki definisi alamat PLL1:

```c
#define XENSIV_BGT60TRXX_REG_PLL1_0 (0x30U)
#define XENSIV_BGT60TRXX_REG_PLL1_1 (0x31U)
#define XENSIV_BGT60TRXX_REG_PLL1_2 (0x32U)
#define XENSIV_BGT60TRXX_REG_PLL1_3 (0x33U)
#define XENSIV_BGT60TRXX_REG_PLL1_4 (0x34U)
#define XENSIV_BGT60TRXX_REG_PLL1_5 (0x35U)
#define XENSIV_BGT60TRXX_REG_PLL1_6 (0x36U)
#define XENSIV_BGT60TRXX_REG_PLL1_7 (0x37U)
```

Kita mencocokkannya dengan encoded register word.

Hasilnya:

| Index | Encoded word | Register address | Register data |
|---:|---:|---:|---:|
| 25 | `0x61F51FE8` | `0x30` | `0xF51FE8` |
| 26 | `0x630000A4` | `0x31` | `0x0000A4` |
| 27 | `0x65000252` | `0x32` | `0x000252` |
| 28 | `0x67000080` | `0x33` | `0x000080` |
| 29 | `0x69000000` | `0x34` | `0x000000` |
| 30 | `0x6B000000` | `0x35` | `0x000000` |
| 31 | `0x6D000000` | `0x36` | `0x000000` |
| 32 | `0x6F092910` | `0x37` | `0x092910` |

**Kesimpulan:** konfigurasi radar kita memang memuat delapan register PLL1, yaitu alamat `0x30` sampai `0x37`.

Perlu diperhatikan: kita sudah mengetahui alamat dan nilai register, tetapi belum mengetahui arti setiap field bit di dalam register tersebut.

Jangan langsung menyimpulkan nilai register tertentu merupakan chirp slope. Kita harus mempelajari definisi field register terlebih dahulu.

---

# 8. Mengapa kita perlu memahami PLL?

PLL merupakan singkatan dari Phase-Locked Loop.

PLL adalah rangkaian elektronik yang digunakan untuk menghasilkan dan mengendalikan frekuensi sinyal.

Pada radar FMCW, frekuensi pemancar berubah mengikuti pola chirp.

Contoh konseptual:

```text
Frequency
   ^
   |
   |              /
   |            /
   |          /
   |        /
   |      /
   |    /
   +--------------------> Time
```

Frekuensi naik terhadap waktu.

Kemiringan garis tersebut disebut chirp slope:

\[
S=\frac{\Delta f}{\Delta t}
\]

Satuannya:

\[
\text{Hz/s}
\]

Mengapa chirp slope penting?

Karena jarak objek dihitung dari frekuensi beat yang dihasilkan setelah sinyal pantulan dibandingkan dengan sinyal referensi.

Untuk FMCW:

\[
f_b=S\cdot\tau
\]

Dengan:

- \(f_b\) = beat frequency.
- \(S\) = chirp slope.
- \(\tau\) = waktu tunda perjalanan sinyal.

Waktu tunda untuk objek pada jarak \(R\):

\[
\tau=\frac{2R}{c}
\]

Sehingga:

\[
f_b=\frac{2SR}{c}
\]

Maka:

\[
\boxed{R=\frac{cf_b}{2S}}
\]

Inilah persamaan fundamental yang akan kita gunakan untuk mengubah hasil FFT menjadi estimasi jarak.

---

# 9. Hubungan FFT dengan pengukuran jarak

Kita menggunakan 128 sampel per chirp.

Sampling rate:

\[
F_s=2.352941\times10^6
\]

Jumlah titik FFT:

\[
N=128
\]

Resolusi frekuensi FFT:

\[
\Delta f=\frac{F_s}{N}
\]

\[
\Delta f=
\frac{2352941}{128}
\]

\[
\boxed{\Delta f\approx18382.35\text{ Hz}}
\]

Setiap indeks FFT mewakili frekuensi:

\[
f_k=k\frac{F_s}{N}
\]

Maka estimasi jarak:

\[
\boxed{
R_k=\frac{c\,k\,F_s}{2NS}
}
\]

Contohnya, jika kita mengetahui chirp slope, indeks FFT dapat dikonversi menjadi jarak.

Namun, nilai \(S\) belum boleh ditetapkan hanya dari bandwidth dan chirp repetition time.

Kita harus mengetahui durasi ramp aktif yang sebenarnya.

---

# 10. Mengapa chirp repetition time tidak sama dengan ramp duration?

Di konfigurasi terdapat:

```c
#define XENSIV_BGT60TRXX_CONF_CHIRP_REPETITION_TIME_S \
    (6.945e-05)
```

Nilainya:

\[
T_{\text{chirp}}=69.45\ \mu s
\]

Tetapi nilai tersebut merupakan chirp repetition time, bukan otomatis durasi ramp aktif.

Secara konseptual, satu periode chirp dapat memiliki beberapa bagian:

```text
| Ramp aktif | Idle / settling | Bagian lainnya |
```

Durasi ramp aktif menentukan berapa lama frekuensi berubah.

Karena itu, kita tidak boleh langsung menghitung:

\[
S=\frac{460\text{ MHz}}{69.45\ \mu s}
\]

sebelum memastikan bahwa seluruh periode tersebut memang merupakan durasi ramp aktif.

Kesalahan pada parameter ini akan menyebabkan semua estimasi jarak menjadi salah secara sistematis.

---

# 11. Tahap investigasi berikutnya

Kita perlu mengetahui field bit PLL1 dari header register Infineon.

Perintah pertama:

```bash
grep -n -i -E \
"PLL1_0|PLL1_1|PLL1_2|PLL1_3|PLL1_4|PLL1_5|PLL1_6|PLL1_7" \
../mtb_shared/sensor-xensiv-bgt60trxx/release-v2.0.0/xensiv_bgt60trxx_regs.h
```

**Alasan:** menemukan definisi register PLL1 dan kemungkinan mask serta posisi bit setiap field.

Perintah kedua:

```bash
grep -n -i -E \
"FSD|FSC|RAMP|START_FREQ|STOP_FREQ|FREQUENCY|PLL" \
../mtb_shared/sensor-xensiv-bgt60trxx/release-v2.0.0/xensiv_bgt60trxx_regs.h
```

**Alasan:** mencari definisi field yang berkaitan dengan frekuensi, ramp, dan pengaturan PLL.

Jika hasil pencarian belum cukup, kita akan memeriksa datasheet dan dokumentasi konfigurasi resmi BGT60TR13C.

Setelah field register diketahui, kita akan:

1. Mendekode nilai setiap field.
2. Memahami cara PLL menghasilkan frekuensi chirp.
3. Menghitung ramp duration.
4. Menghitung chirp slope.
5. Memastikan parameter tersebut sesuai dengan konfigurasi radar aktual.

---

# 12. Rencana implementasi DSP

Setelah parameter radar terverifikasi, kita mulai membangun DSP secara bertahap.

## Tahap 1 — Raw ADC inspection

Tujuan:

Memahami karakteristik sampel mentah.

Yang diperiksa:

- Minimum dan maksimum ADC.
- Mean.
- Standard deviation.
- DC offset.
- Jumlah nilai nol.
- Struktur sampel per chirp.

Mengapa?

Karena FFT yang baik dimulai dari pemahaman data masukan. Kita harus mengetahui apakah data sudah berupa signed/unsigned, apakah terdapat offset, dan bagaimana sampel disusun.

## Tahap 2 — DC removal

Menghilangkan komponen DC:

\[
x_{\text{DC}}[n]=x[n]-\bar{x}
\]

Dengan:

\[
\bar{x}=\frac{1}{N}\sum_{n=0}^{N-1}x[n]
\]

Mengapa?

Komponen DC dapat menghasilkan puncak besar di frekuensi nol dan mengganggu analisis spektrum.

## Tahap 3 — Hann window

Persamaan Hann window:

\[
w[n]=0.5\left(1-\cos\left(\frac{2\pi n}{N-1}\right)\right)
\]

Sinyal setelah windowing:

\[
x_w[n]=x_{\text{DC}}[n]\cdot w[n]
\]

Mengapa?

FFT menganggap sinyal yang dianalisis merupakan satu periode yang berulang. Jika batas awal dan akhir sinyal tidak cocok, muncul spectral leakage.

Hann window mengurangi efek tersebut.

## Tahap 4 — Range FFT

Menghitung FFT 128 titik:

\[
X[k]=\sum_{n=0}^{N-1}x_w[n]e^{-j2\pi kn/N}
\]

Mengapa?

FFT mengubah representasi sinyal dari domain waktu menjadi domain frekuensi.

Pada radar FMCW, frekuensi beat berkaitan dengan jarak objek.

## Tahap 5 — Magnitude

Menghitung magnitudo:

\[
|X[k]|=\sqrt{\operatorname{Re}(X[k])^2+
\operatorname{Im}(X[k])^2}
\]

Mengapa?

Magnitude menunjukkan kekuatan komponen frekuensi.

Untuk implementasi awal, kita dapat menggunakan magnitude squared agar tidak perlu melakukan operasi square root:

\[
P[k]=\operatorname{Re}(X[k])^2+
\operatorname{Im}(X[k])^2
\]

## Tahap 6 — Peak detection

Mencari bin dengan magnitude terbesar pada rentang frekuensi yang relevan.

Mengapa?

Puncak spektrum dapat menunjukkan komponen beat yang dominan.

Namun, kita perlu mengabaikan DC dan menentukan rentang bin yang sesuai dengan jarak minimum dan maksimum yang ingin diukur.

## Tahap 7 — Range calculation

Setelah peak bin ditemukan:

\[
R_k=\frac{c\,k\,F_s}{2NS}
\]

Hasilnya akan dikirim melalui USB CDC.

---

# 13. Strategi pengembangan: Scalar dahulu, Helium kemudian

Kita tidak langsung mengoptimalkan DSP menggunakan ARM Helium.

Urutan yang benar:

1. Implementasi scalar C.
2. Verifikasi hasil FFT.
3. Verifikasi estimasi jarak.
4. Ukur waktu eksekusi.
5. Implementasi menggunakan instruksi MVE/Helium.
6. Bandingkan akurasi dan waktu eksekusi.

Mengapa?

Jika algoritma belum benar, optimasi hanya akan membuat algoritma yang salah berjalan lebih cepat.

Kita membutuhkan baseline yang benar untuk mengukur manfaat optimasi.

Parameter benchmark:

| Parameter | Scalar C | Helium / MVE |
|---|---|---|
| Waktu DC removal | Diukur | Diukur |
| Waktu windowing | Diukur | Diukur |
| Waktu FFT | Diukur | Diukur |
| Waktu magnitude | Diukur | Diukur |
| Total waktu | Diukur | Diukur |
| Hasil numerik | Referensi | Dibandingkan |

---

# 14. Prinsip engineering yang kita pelajari

Dari investigasi ini ada beberapa prinsip penting.

**1. Jangan menebak format data.**

Cari fungsi yang membaca, mengubah, dan mengirim data.

**2. Jangan mengasumsikan nama variabel menggambarkan seluruh perilaku sistem.**

Contohnya, `CHIRP_REPETITION_TIME` tidak otomatis berarti ramp duration.

**3. Pahami representasi bit sebelum memanipulasi register.**

Gunakan mask dan shift sesuai implementasi driver.

**4. Pisahkan konfigurasi perangkat dari algoritma DSP.**

Konfigurasi radar harus diverifikasi sebelum algoritma pengukuran jarak dibuat.

**5. Pertahankan baseline.**

Raw streaming harus tetap berfungsi selama pengembangan DSP.

**6. Ukur sebelum mengoptimalkan.**

Bandingkan scalar C dan Helium berdasarkan pengukuran aktual, bukan asumsi performa.

---

# 15. Glosarium

| Istilah | Penjelasan |
|---|---|
| FMCW | Frequency-Modulated Continuous Wave |
| ADC | Analog-to-Digital Converter |
| FIFO | First In, First Out |
| PLL | Phase-Locked Loop |
| Chirp | Sinyal dengan frekuensi yang berubah terhadap waktu |
| Chirp slope | Perubahan frekuensi per satuan waktu |
| Beat frequency | Frekuensi hasil pencampuran sinyal transmit dan receive |
| FFT | Fast Fourier Transform |
| DC offset | Komponen konstan pada sinyal |
| Windowing | Mengalikan sinyal dengan fungsi window |
| Spectral leakage | Energi spektrum menyebar ke bin lain |
| MVE | M-Profile Vector Extension |
| Helium | Nama teknologi SIMD Arm yang menggunakan MVE |
| Scalar DSP | Pemrosesan satu elemen data pada satu waktu |
| SIMD | Single Instruction, Multiple Data |

---

# 16. Status investigasi

| Pekerjaan | Status |
|---|---|
| Memahami konfigurasi radar | Selesai |
| Menghitung bandwidth | Selesai |
| Menghitung jumlah sampel per frame | Selesai |
| Menemukan fungsi pembacaan FIFO | Selesai |
| Menemukan format encoded register | Selesai |
| Menemukan mask dan posisi bit | Selesai |
| Mendekode alamat dan data PLL1 | Selesai |
| Memahami field bit PLL1 | Belum |
| Memastikan ramp duration | Belum |
| Menghitung chirp slope aktual | Belum |
| Memverifikasi struktur sampel | Belum |
| Implementasi scalar Range FFT | Belum |
| Implementasi Helium/MVE | Belum |
| Benchmark | Belum |

---

# 17. Referensi teknis

Dokumentasi dan source code yang menjadi titik awal:

1. Infineon `sensor-xensiv-bgt60trxx`, release v2.0.0.
2. `xensiv_bgt60trxx.c` — implementasi driver radar.
3. `xensiv_bgt60trxx_regs.h` — definisi register.
4. `radar_settings.h` — konfigurasi radar aplikasi.
5. `radar.c` — integrasi driver radar.
6. Dokumentasi BGT60TR13C — untuk memahami register dan karakteristik sensor.
7. Dokumentasi Arm Cortex-M55 dan MVE — untuk optimasi DSP.

**Catatan:** nilai register yang sudah didekode merupakan hasil parsing encoded word. Makna field dan parameter timing belum boleh dianggap final sebelum diverifikasi menggunakan dokumentasi register resmi.

---

## Penutup

Proyek ini bukan hanya latihan menggunakan FFT.

Kita sedang membangun pemahaman menyeluruh dari lapisan hardware hingga algoritma:

```text
RF Hardware
     |
     v
PLL Configuration
     |
     v
FMCW Chirp
     |
     v
ADC Sampling
     |
     v
Digital Signal Processing
     |
     v
FFT
     |
     v
Range Estimation
     |
     v
Embedded Optimization
```

Prinsip utama pembelajaran kita:

**Understand the hardware, verify the data, derive the mathematics, implement the algorithm, and optimize only after correctness is established.**
