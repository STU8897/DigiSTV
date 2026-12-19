# Format di udara / Air format

Semua angka di bawah ini diambil langsung dari `digistv/digistv_app.c`.
All values below are taken from `digistv/digistv_app.c`.

## Lapisan fisik / Physical layer

| Item | Nilai |
|---|---|
| Modulasi | AFSK Bell 202, **mark 1200 Hz = 1**, **space 2200 Hz = 0** |
| Baud | 1200 (40 000 siklus pada 48 MHz per bit) |
| Pengkodean | NRZI: bit 0 = ganti nada, bit 1 = nada sama (awal: 1200 Hz) |
| Framing | HDLC: flag `0x7E`, bit-stuffing (0 setelah lima 1), CRC-16/X.25 (LSB dulu) |
| TX | generator nada BK4829: `REG_71` = 12389 (1200 Hz) / 22714 (2200 Hz), `REG_51` = 0 (tanpa CTCSS) |
| RX | ADC 9,6 kHz (8 sampel/bit), band-pass biquad, korelator kuadratur mark/space, DPLL |
| Gambar | 128×64, 1 bit, tata letak LCD: 8 halaman × 128 kolom, 1 byte = 8 piksel vertikal (bit 0 di atas), total 1024 B. Halaman 0 = status line, 1-7 = frame buffer |

## Urutan transmisi / Frame sequence

```
300 ms flag                    preamble 1   (45 flag = 360 bit)
'I' frame                      identitas pengirim
300 ms flag                    preamble 2   (penerima menghapus layar)
{5 flag, unit}  x N            satu frame per unit gambar
{5 flag, 'E' frame} x 2        akhir
2 flag
```

Setiap frame = `payload + CRC16 (LSB dulu) + flag penutup`.
Jeda antar frame: **5 flag** (`GAP_FLAGS`). Catatan: komentar di kepala file sumber masih menyebut 3 flag;
kode yang dipakai adalah 5.

### Frame `I` (identitas)

| Byte | Isi |
|---|---|
| 0 | `'I'` |
| 1 | bit 0 = ukuran MCU (0: 16×16, 1: 8×8), bit 1-2 = mode (0 SEQ, 1 RND, 2 LINE, 3 FULL) |
| 2.. | callsign dari pesan boot radio (maks. 11 karakter) |

### Frame unit

| Byte | Isi |
|---|---|
| 0 | `'a' + shape` |
| 1 | indeks unit |
| 2.. | data piksel: untuk tiap halaman unit, berurutan, `lebar` kolom |

Unit menyatakan sendiri posisinya, jadi SEQ / RND / LINE / FULL tidak butuh perintah lain.

| shape | Karakter | Mode | Ukuran unit | Data | Jumlah unit |
|---|---|---|---|---|---|
| 0 | `a` | SEQ/RND, MCU 16×16 | 16 kolom × 2 halaman | 32 B | 32 |
| 1 | `b` | SEQ/RND, MCU 8×8 | 8 kolom × 1 halaman | 8 B | 128 |
| 2 | `c` | LINE, 16 | 128 kolom × 2 halaman | 256 B | 4 |
| 3 | `d` | LINE, 8 | 128 kolom × 1 halaman | 128 B | 8 |
| 4 | `e` | FULL | 128 kolom × 8 halaman | 1024 B | 1 |

Urutan kirim: SEQ = 0,1,2,…; RND = `idx = (i·k + o) mod N` dengan `k` ganjil
(13 untuk 32 unit, 37 untuk 128 unit) dan `o` acak dari `ticks_ms`, jadi tiap unit terkirim tepat sekali.

### Frame `E` (akhir)

`'E'`, lalu `N` (jumlah unit). Dikirim dua kali.

## Penerima / Receiver

- Unit ditulis langsung ke gambar saat datang (frame FULL = 1 KB, tidak ada ruang untuk buffer);
  unit yang CRC-nya gagal tetap sebagai sampah dan dihitung **bad**, unit yang sudah diterima tidak ditimpa.
- Preamble dikenali dari 10 flag berturut-turut. Preamble 2 = hapus layar dan mulai menerima.
- Frame lebih panjang dari 8240 bit dianggap noise. Tanpa frame selama 6 detik saat gambar masuk = selesai.
- Hasil ditampilkan sebagai `RX = <ok>ok <bad>bad`.

## Perkiraan durasi / Estimated airtime

Perkiraan, tanpa bit-stuffing dan tanpa jeda gambar-ulang di LCD pengirim (± 2-12 ms per unit).

| Mode | Unit | Durasi |
|---|---|---|
| SEQ/RND 16×16 | 32 | ≈ 10 s |
| SEQ/RND 8×8 | 128 | ≈ 16 s |
| LINE 16 | 4 | ≈ 8 s |
| LINE 8 | 8 | ≈ 8 s |
| FULL | 1 | ≈ 8 s |

Mode MCU kecil lebih lambat tetapi satu bit error hanya merusak satu unit kecil; FULL tercepat tetapi satu
bit error membuang seluruh gambar.
