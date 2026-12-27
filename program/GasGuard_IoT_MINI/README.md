# Program Utama ESP32

Dikerjakan oleh: Muhamad Gaos Mulyadi

## Fungsi
- Membaca sensor MQ-5 (GPIO 27) dan menyalakan buzzer (GPIO 26)
- Mengirim notifikasi Telegram
- Menampilkan dashboard web lokal di ESP32

## Cara menjalankan
1. Salin `secrets.example.h` menjadi `secrets.h`, lalu isi.
2. Buka file `.ino` di Arduino IDE (perlu library ArduinoJson).
3. Pilih board ESP32, klik Verify, lalu Upload.
