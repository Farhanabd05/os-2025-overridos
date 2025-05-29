<p align="center">
  <img src="extras/makima.png" alt="Makima" width="400" height="400">
</p>

[![Review Assignment Due Date](https://classroom.github.com/assets/deadline-readme-button-22041afd0340ce965d47ae6ef1cefeee28c7c493a6346c4f15d667ab976d596c.svg)](https://classroom.github.com/a/RYoGTaJ4)

# Sistem Operasi Overridos

>Proyek ini merupakan bagian dari tugas besar mata kuliah IF2130 Sistem Operasi, yang berfokus pada implementasi dasar sistem operasi dalam *Protected Mode x86*. Tujuan utama dari tugas ini adalah memahami dan menerapkan konsep-konsep fundamental sistem operasi seperti manajemen memori, penjadwalan proses, dan interaksi hardware tingkat rendah.

## Developer Overridos
1. Rafizan Muhammad Syawalazmi - 13523034
2. Abdullah Farhan - 13523042
3. Adhimas Aryo Bimo - 13523052
4. Darrel Adinarya Sunanda - 13523061

## Overview Tugas

>Tugas besar ini mengharuskan Anda untuk membangun sebuah sistem operasi mini yang dapat berjalan pada arsitektur x86 dalam *Protected Mode*. Anda akan mengimplementasikan komponen-komponen inti yang membentuk dasar dari sebuah sistem operasi fungsional, memanfaatkan pemahaman tentang arsitektur hardware dan mekanisme *booting*.

## Teknologi dan Lingkungan Pengembangan

* **Bahasa Pemrograman:** C (untuk kernel) dan Assembly (untuk bagian *bootloader* dan interaksi hardware tingkat rendah).
* **Arsitektur Target:** x86.
* **Emulator:** QEMU.
* **Alat Kompilasi:** GCC, NASM.
* **Debugging:** GDB.

## Struktur Proyek
├── bin/     
├── iso/boot/grub/              
├── other         
├── src  
│ ├── external    
│ ├── header   
│ ├── stdlib   
│ └── user  
└── makefile   
└── README.md     

## Cara Kompilasi dan Menjalankan

**Kompilasi proyek:**
```bash
make all
```
**Jalankan di QEMU:**
```bash
make run
```

## Fungsionalitas *Shell* / Perintah yang Diimplementasikan

Sistem operasi ini akan menyediakan serangkaian perintah *shell* untuk interaksi dengan pengguna, meliputi:

* `help`           - Menampilkan daftar perintah yang tersedia.
* `clear`          - Membersihkan tampilan layar.
* `ls`             - Menampilkan daftar file dan direktori di direktori saat ini.
* `cat <file>`     - Menampilkan isi dari sebuah file.
* `mkdir <dir>`    - Membuat direktori baru.
* `cp <src> <dst>` - Menyalin file atau direktori.
* `rm <file>`      - Menghapus sebuah file.
* `mv <src> <dst>` - Memindahkan atau mengganti nama file/direktori.
* `find <name>`    - Mencari file atau direktori berdasarkan nama.
* `cd <dir>`       - Mengubah direktori kerja saat ini.
* `stat <name>`    - Menampilkan tipe (file/direktori) dari suatu entitas.
* `exec <file>`    - Mengeksekusi program atau *executable* dari file.
* `kill <pid>`     - Menghentikan proses berdasarkan Process ID (PID).
* `ps`             - Menampilkan daftar proses yang sedang berjalan.
* `cpdir <src> <dst>` - Menyalin direktori secara rekursif.
* `rmdir <dir>`    - Menghapus sebuah direktori.

Adapun fungsionalitas lain dalam sistem operasi seperti:

* executable `clock` untuk bisa melihat waktu
* auto completion dengan menggunakan `tab`

#
# Akhirnya selesaii

