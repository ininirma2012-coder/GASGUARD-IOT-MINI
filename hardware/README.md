# GasGuard IoT Mini

Prototipe pendeteksi kebocoran gas berbasis ESP32 dan sensor MQ-5, dengan buzzer, dashboard web, dan notifikasi Telegram.

## Wiring

![Wiring GasGuard](images/wiring.png)

| Dari | Ke |
|---|---|
| MQ-5 VCC | ESP32 VIN (5V) |
| MQ-5 GND | GND (jalur biru breadboard) |
| MQ-5 DO | resistor 1 kΩ, lalu ESP32 D27 |
| ESP32 D27 | resistor 2 kΩ, lalu GND |
| MQ-5 AO | tidak dipakai |
| Buzzer + (kaki panjang) | ESP32 D26 |
| Buzzer - | GND |
| ESP32 GND | jalur biru breadboard |

Resistor 1 kΩ dan 2 kΩ menurunkan sinyal DO 5V menjadi sekitar 3,3V agar aman untuk ESP32.

## Komponen

### ESP32 DevKit (30 pin)
<img src="images/esp32.png" width="300">

Mikrokontroler utama: membaca sensor, mengatur buzzer, dan terhubung ke WiFi.

### Sensor Gas MQ-5
<img src="images/mq5.png" width="300">

Mendeteksi LPG dan gas alam. Output DO bernilai LOW saat gas terdeteksi. Kepekaan diatur dengan potensiometer biru.

### Buzzer
<img src="images/buzzer.png" width="300">

Alarm suara saat status BAHAYA.

### Breadboard 400 lubang
<img src="images/breadboard.png" width="300">

Tempat merangkai komponen tanpa solder.

### Kabel Jumper
<img src="images/jumper.png" width="300">

Penghubung antar komponen. Foto menunjukkan tipe male-male; untuk pin modul MQ-5 gunakan kabel female-male.

### Resistor 1 kΩ dan 2 kΩ
Pembagi tegangan untuk jalur DO.

## Catatan

Prototipe edukasi, bukan pengganti detektor gas bersertifikat.
