# DigiSTV

**Digital SSTV untuk Quansheng UV-K5 V3 / UV-K1 dengan firmware F4HWN (overlay app)**

**BELUM DICOBA PADA LINUX DAN LAIN LAIN, PASANG FILE APP SAJA DAN LAKUKAN INSTALASI PADA WEB UVSTUDIO F4HWN!**

**Digital SSTV for the Quansheng UV-K5 V3 / UV-K1 running F4HWN firmware (overlay app)**

**NOT YET TESTED ON LINUX OR OTHER SYSTEMS; SIMPLY LOAD THE APP FILE AND PROCEED WITH THE INSTALLATION ON THE UVSTUDIO F4HWN WEBSITE!**

---

## Bahasa Indonesia

<p align="center">
  <img src="docs/images/display_main.png" width="512" alt="main display">
</p>

DigiSTV mengirim dan menerima gambar **128×64 piksel (1 bit)**, yaitu resolusi layar HT, lewat
**AFSK 1200 baud** (Bell 202, seperti APRS). Gambar yang dikirim adalah logo boot radio.
Gambar dipecah menjadi unit, dan **setiap unit adalah satu frame HDLC** dengan indeks dan CRC-16 sendiri,
sehingga penerima bisa menghitung berapa unit yang **ok** dan berapa yang **bad**.

### Mode kirim

| Mode | Cara kirim |
|---|---|
| `SEQ` | unit (MCU) berurutan |
| `RND` | unit dalam urutan acak |
| `LINE` | satu strip per frame, atas ke bawah (4 atau 8 frame) |
| `FULL` | seluruh layar dalam satu frame (satu bit error = gambar hilang) |

Ukuran MCU (tombol 2): 16×16 (32 unit @ 32 B) atau 8×8 (128 unit @ 8 B).
Perkiraan durasi kirim 8-16 detik, lihat [docs/PROTOCOL.md](docs/PROTOCOL.md).

<p align="center">
  <img src="docs/images/image.png" width="512" alt="gambar dari boot on logo">
</p>

<video src="https://github.com/user-attachments/assets/6694ea4a-2dc0-428d-b25f-b1ebda007612" controls width="100%"></video>

<p align="center">
  <img src="docs/images/TX_display.png" width="512" alt="transmit">
</p>

### Tombol

| Tombol | Fungsi |
|---|---|
| `1` | mode kirim |
| `2` | ukuran MCU |
| `3` | speaker (monitor) |
| `4` | ganti gambar / info |
| `5` | reset RX |
| `UP` / `DOWN` | geser frekuensi RX (langkah 12,5 kHz, maks. ±60 langkah). TX selalu di VFO |
| `MENU` (OK) atau `PTT` ditahan | kirim |
| `EXIT` | kembali / keluar / batalkan kirim |

Di kotak hasil `RX = <ok>ok <bad>bad`, tekan `OK` atau `EXIT` untuk menyimpan gambar di layar.
Mode, ukuran, dan speaker tersimpan otomatis saat aplikasi ditutup.
Pengirim menyertakan callsign dari pesan boot radio di frame identitas.

### Isi repositori

```
digistv/
  digistv_app.c   kode aplikasi (modem AFSK, HDLC, UI)
  gen_assets.py   membuat digistv_assets.h + digistv_assets.bin (teks, tabel sinus, ikon)
  app.ld          linker script (overlay 4 KiB di RAM)
  build.sh        build + pack menjadi DigiSTV.app
  DigiSTV.app     application
docs/PROTOCOL.md  format frame di udara, tabel unit, durasi
```

`digistv_assets.h` **tidak** disimpan di repo: dibuat otomatis oleh `gen_assets.py` setiap kali build.

### Build

cukup mudah, seharusnya bisa instal manual melalui website uvstudio f4hwn karena itu satu satunya cara praktis untuk melakukan instalassi aplikasinya

DigiSTV memakai kerangka overlay dari repo firmware
[armel/uv-k1-k5v3-firmware-custom](https://github.com/armel/uv-k1-k5v3-firmware-custom)
(`app_api.h`, `app_overlay.h`, `app_assets.py`, `pack_app.py`), jadi folder `digistv/` harus diletakkan di dalamnya:

```bash
git clone https://github.com/armel/uv-k1-k5v3-firmware-custom
git clone https://github.com/<akun-anda>/digistv
cp -r digistv/digistv uv-k1-k5v3-firmware-custom/App/apps/digistv

cd uv-k1-k5v3-firmware-custom
./compile-app.sh digistv          # lewat Docker, seperti app lain
# atau manual, dengan arm-none-eabi-gcc di PATH:
cd App/apps/digistv && ./build.sh
```

Hasilnya `DigiSTV.app`. Pasang ke radio lewat menu pemasangan aplikasi di UV Studio, lalu jalankan dari menu Apps.

Catatan build:

- Target `cortex-m0plus`, `-Os`, dikompilasi dengan arm-none-eabi-gcc 13.2.1 terhadap `app_api.h` API level 4 (ABI 1)
  dari cabang `main` repo firmware. Hasil: **4048 B dari 4096 B (98 %)**, tanpa peringatan kompiler.
  Sisanya hanya 48 B, jadi setiap penambahan fitur harus dihitung ukurannya.
- API minimum yang dibutuhkan: level 3 (`--api-min 3`).
- Dipakai dengan overlay RAM di `0x20000280`. Jika layout RAM firmware Anda berbeda, berikan
  `APP_VMA=0x...` saat build (alamat `__mb_workspace_start` dari file `.map` firmware).
- Build ini diverifikasi sampai tahap `.app`; uji di radio dan di udara adalah tanggung jawab pengguna.

### Penggunaan yang bertanggung jawab

Memancar membutuhkan izin. Gunakan hanya pada frekuensi dan mode yang diizinkan lisensi amatir radio Anda
dan aturan setempat, dan jangan membebani kanal yang sedang dipakai.

### Lisensi

Apache License 2.0, lihat [LICENSE](LICENSE) dan [NOTICE](NOTICE).
Struktur, pemakaian API, dan band-pass RX berasal dari `sstv_app.c` © 2026 Armel F4HWN (Apache 2.0).
Proyek komunitas tidak resmi, tidak berafiliasi dengan F4HWN maupun Quansheng.

---

## English

<p align="center">
  <img src="docs/images/display_main.png" width="512" alt="main display">
</p>


DigiSTV sends and receives a **128×64, 1-bit picture** (the radio's LCD resolution) over **AFSK 1200 baud**
(Bell 202, as APRS). The picture is the boot logo. It is split into units and **every unit is one HDLC frame**
with its own index and CRC-16, so the receiver counts how many units are **ok** and how many are **bad**.

**Modes:** `SEQ` (units in order), `RND` (scattered order), `LINE` (one strip per frame, 4 or 8 frames),
`FULL` (whole screen in one frame: one bit error loses the picture). MCU size: 16×16 (32 units) or 8×8 (128 units).
Airtime is roughly 8-16 s. Frame format: [docs/PROTOCOL.md](docs/PROTOCOL.md).

<p align="center">
  <img src="docs/images/image.png" width="512" alt="image source from boot on logo">
</p>

<video src="https://github.com/user-attachments/assets/6694ea4a-2dc0-428d-b25f-b1ebda007612" controls width="100%"></video>

<p align="center">
  <img src="docs/images/TX_display.png" width="512" alt="transmit">
</p>

**Keys:** `1` mode · `2` MCU size · `3` speaker · `4` picture/info · `5` reset RX · `UP`/`DOWN` tune RX ·
`MENU`(OK) or held `PTT` = transmit · `EXIT` back/quit/abort.

**Build:** 

It’s quite straightforward; you should be able to install it manually via the UVStudio F4HWN website, as that is the only practical way to install the application.

DigiSTV is an overlay app of the
[F4HWN firmware](https://github.com/armel/uv-k1-k5v3-firmware-custom). Copy `digistv/` to
`App/apps/digistv/` in a clone of that repo and run `./compile-app.sh digistv`, or `./build.sh` inside the folder
with `arm-none-eabi-gcc` in `PATH`. Output: `DigiSTV.app` (4048 of 4096 B with GCC 13.2.1 `-Os`, API level 3 required),
installed with UV Studio. The build was verified up to the `.app` stage; testing on a radio is up to you.
`digistv_assets.h` is generated by `gen_assets.py` at build time.

**Use responsibly:** transmit only where your amateur radio licence and local rules allow it.

**License:** Apache-2.0, see [LICENSE](LICENSE) and [NOTICE](NOTICE). Based on `sstv_app.c`,
© 2026 Armel F4HWN (Apache 2.0). Unofficial community project, not affiliated with F4HWN or Quansheng.
