# TODO: jalan menuju pengganti Joplin

Dikerjakan bertahap; tiap tahap harus sudah bisa dipakai. Acuan perilaku:
[laurent22/joplin](https://github.com/laurent22/joplin), folder `readme/`.

Aturan main:
- Ikuti **format data** Joplin (nama kolom, ID 32 heksa, waktu ms UTC), supaya impor dan sinkronisasi cocok.
- Joplin berlisensi AGPL-3.0 dan mereknya terdaftar: tulis kode sendiri dari spesifikasinya, jangan salin kode, logo, atau ikonnya.
- Setiap fitur harus jalan di desktop **dan** Android.

## Tahap 1: mencatat (0.1)
- [x] Penyimpanan SQLite, simpan otomatis
- [x] Buku catatan bertingkat: buat, ganti nama, buang
- [x] Catatan dan to-do, pindah buku, urutkan
- [x] Tempat sampah: pulihkan, hapus permanen, kosongkan
- [x] Pencarian: kata, `"frasa"`, `-kecuali`
- [x] Editor Markdown, pratinjau, tampilan berdampingan, checklist yang bisa dicentang
- [x] Material 3: tema terang/gelap, warna aksen, ukuran teks; tata letak 1/2/3 panel
- [x] APK Android
- [ ] Pindahkan buku catatan ke dalam buku lain
- [ ] Enter melanjutkan daftar (`- `, `1. `, `- [ ] `), juga di keyboard Android

## Tahap 2: pindah dari Joplin (0.2)
Syarat minimum agar datamu bisa dibawa.
- [ ] Baca dan tulis format item Joplin (judul, isi, `kunci: nilai`); properti yang belum dikenal ikut disimpan
- [ ] Impor JEX (tar) dan folder RAW, termasuk tag dan lampiran
- [ ] Ekspor JEX, diuji bolak-balik dengan Joplin asli
- [ ] Impor/ekspor folder Markdown (+ front matter)
- [ ] Tag: tambah, hapus, daftar di bilah sisi

## Tahap 3: lampiran (0.3)
- [ ] Tabel `resources`, tautan `:/id`, gambar tampil di pratinjau
- [ ] Lampirkan berkas, tempel gambar, kamera di Android
- [ ] Bagikan ke Qroku dari aplikasi Android lain

## Tahap 4: sinkronisasi yang kompatibel dengan Joplin (0.4)
**Syarat utama proyek ini:** Qroku dan Joplin asli bisa memakai target sinkronisasi yang sama pada saat yang sama.
Sinkronisasi sendiri tetap pilihan pengguna: tanpa server, Qroku berfungsi penuh.
Acuan: `readme/dev/spec/sync.md`, `sync_lock.md`, `server_delta_sync.md`.
- [ ] Skema: `sync_items`, `deleted_items`, `user_created_time`, `user_updated_time`
- [ ] `info.json`: baca versi target, `appMinVersion`, status E2EE; berhenti dengan pesan jelas bila belum didukung
- [ ] Kunci SYNC/EXCLUSIVE beserta penyegarannya
- [ ] Target folder lokal, untuk uji otomatis bolak-balik dengan Joplin CLI
- [ ] WebDAV dan Nextcloud
- [ ] Lampiran (`.resource/`) ikut tersinkron
- [ ] Konflik: salinan disimpan di buku "Conflicts", tidak pernah ditimpa diam-diam
- [ ] Item yang belum dikenal dibiarkan utuh di server
- [ ] Sinkron berkala dan saat catatan berubah; kata sandi di penyimpanan aman (Keystore/Secret Service)
- [ ] Opsional, boleh tidak ada: Joplin Server (sesi login, `api/items/root:/…:`, `delta` dengan kursor, `api/batch_items`, `api/locks`)
- [ ] Opsional: Joplin Cloud, S3, Dropbox, OneDrive

## Tahap 5: enkripsi dan riwayat (0.5)
- [ ] E2EE yang cocok dengan Joplin (spesifikasi: `readme/dev/spec/e2ee`)
- [ ] Riwayat catatan (revisi)

## Tahap 6: nyaman dipakai (0.6)
- [ ] Filter pencarian: `tag:`, `notebook:`, `type:`, `iscompleted:`, `created:`, `updated:`, `any:`
- [ ] Indeks FTS5 bila pencarian mulai lambat
- [ ] Lompat ke mana saja (Ctrl+P)
- [ ] Pewarnaan sintaks di editor; huruf monospace dan latar untuk kode di pratinjau
- [ ] Alarm to-do (notifikasi desktop dan Android)
- [ ] Tautan antarcatatan dan daftar tautan balik
- [ ] KaTeX dan Mermaid
- [ ] Coretan tangan, disimpan sebagai SVG seperti alat gambar Joplin

## Tahap 7: rilis
- [ ] Ikon adaptif Android dan APK bertanda tangan
- [ ] Bahasa Jepang dan Tionghoa, seperti Suzune dan Koemori
- [ ] Paket: Flatpak, AppImage, Copr, OBS, Arch, Debian; metainfo AppStream
- [ ] CI di GitHub Actions

## Belum direncanakan
Plugin, web clipper, editor WYSIWYG, OCR, chat AI, berbagi buku/publikasi. Ditinjau lagi setelah tahap 6.
