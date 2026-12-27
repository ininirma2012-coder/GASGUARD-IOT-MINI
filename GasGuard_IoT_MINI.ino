#include <WiFi.h>
#include <WebServer.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <time.h>

// Wi-Fi, token, dan kunci ada di secrets.h (tidak di-upload)
#include "secrets.h"

const uint16_t SERVER_PORT = 5000;

// ================= 4. PIN =================
#define MQ5_PIN 27
#define BUZZER_PIN 26
#define GAS_DETECTED LOW   // modul MQ-5 digital aktif LOW

// ================= 5. KONFIGURASI =================
const unsigned long DETEKSI_MS = 3000;
const unsigned long NORMAL_MS = 5000;
const unsigned long RETRY_TELEGRAM = 30000;
const int MAX_PENERIMA = 20;
const int JUMLAH_LOG = 10;
const int MAX_ANTREAN = 12;
const unsigned long JEDA_HISTORY_MS = 3000;
const unsigned long RETRY_WHATSAPP = 30000;

// Timer sederhana (pengganti BlynkTimer)
struct TimerSederhana {
  unsigned long jeda[8], terakhir[8];
  void (*fungsi[8])();
  int n = 0;

  void setInterval(unsigned long ms, void (*f)()) {
    if (n >= 8) return;
    jeda[n] = ms;
    terakhir[n] = millis();
    fungsi[n] = f;
    n++;
  }

  void run() {
    for (int i = 0; i < n; i++) {
      if (millis() - terakhir[i] >= jeda[i]) {
        terakhir[i] = millis();
        fungsi[i]();
      }
    }
  }
};

TimerSederhana timer;
Preferences prefs;
WebServer server(80);
int nilaiDOGlobal = HIGH;

// ================= 6. STATUS SISTEM =================
bool simulasi = false;
bool alarmSensor = false;
bool alarmAktif = false;
bool telegramTerkirim = false;
bool whatsappTerkirim = false;
bool wifiSebelumnya = false;

unsigned long mulaiBahaya = 0;
unsigned long mulaiNormal = 0;
unsigned long waktuTelegram = 0;
unsigned long terakhirCobaHistory = 0;
unsigned long terakhirCobaWA = 0;

String daftarChat[MAX_PENERIMA];
int jumlahPenerima = 0;
long lastUpdateId = 0;

// ================= 7. ANTREAN RIWAYAT KE WEBSITE =================
String antreanJenis[MAX_ANTREAN];
String antreanCatatan[MAX_ANTREAN];
int headAntrean = 0;
int jumlahAntrean = 0;

void antreKejadianWeb(const String& jenis, const String& catatan) {
  if (jumlahAntrean == MAX_ANTREAN) {
    headAntrean = (headAntrean + 1) % MAX_ANTREAN;
    jumlahAntrean--;
    Serial.println("Antrean penuh, catatan terlama diganti");
  }

  int posisi = (headAntrean + jumlahAntrean) % MAX_ANTREAN;
  antreanJenis[posisi] = jenis;
  antreanCatatan[posisi] = catatan;
  jumlahAntrean++;
}

// ================= 8. KIRIM RIWAYAT KE DASHBOARD WEB =================
void prosesAntreanWeb() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (jumlahAntrean == 0) return;
  if (String(HISTORY_KEY).startsWith("ISI_")) return;
  if (terakhirCobaHistory != 0 &&
      millis() - terakhirCobaHistory < JEDA_HISTORY_MS) return;

  terakhirCobaHistory = millis();

  HTTPClient http;
  http.setTimeout(2500);

  String url = "http://";
  url += SERVER_IP;
  url += ":";
  url += String(SERVER_PORT);
  url += "/api/events";

  if (!http.begin(url)) return;

  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Gasguard-Key", HISTORY_KEY);

  DynamicJsonDocument doc(512);
  doc["type"] = antreanJenis[headAntrean];
  doc["note"] = antreanCatatan[headAntrean];

  String payload;
  serializeJson(doc, payload);

  int status = http.POST(payload);
  http.end();

  Serial.print("Dashboard HTTP: ");
  Serial.println(status);

  if (status == 201) {
    headAntrean = (headAntrean + 1) % MAX_ANTREAN;
    jumlahAntrean--;
  }
}

// ================= 9. NOTIFIKASI WHATSAPP =================
void cekWhatsApp() {
  if (!alarmAktif || whatsappTerkirim) return;
  if (WiFi.status() != WL_CONNECTED) return;
  if (String(WHATSAPP_KEY).startsWith("ISI_")) return;
  if (terakhirCobaWA != 0 &&
      millis() - terakhirCobaWA < RETRY_WHATSAPP) return;

  terakhirCobaWA = millis();

  HTTPClient http;
  http.setTimeout(2500);

  String url = "http://";
  url += SERVER_IP;
  url += ":";
  url += String(SERVER_PORT);
  url += "/gasguard/alert";

  if (!http.begin(url)) return;

  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Key", WHATSAPP_KEY);

  int status = http.POST("{\"status\":\"BAHAYA\"}");
  http.end();

  Serial.print("WhatsApp HTTP: ");
  Serial.println(status);

  if (status == 202 || status == 429) whatsappTerkirim = true;
}

// ================= 10. WAKTU OTOMATIS WIB =================
String waktuSekarang() {
  struct tm waktu;

  if (getLocalTime(&waktu, 100) && waktu.tm_year >= 124) {
    char buffer[24];
    strftime(buffer, sizeof(buffer), "%d-%m-%Y %H:%M:%S", &waktu);
    return String(buffer) + " WIB";
  }

  return "Waktu belum tersinkron";
}

// ================= 11. RIWAYAT KEJADIAN =================
void catatKejadian(const String& kejadian) {
  int indeks = prefs.getInt("logNext", 0);
  int jumlah = prefs.getInt("logCount", 0);

  String catatan = waktuSekarang() + " | " + kejadian;
  String kunci = "log" + String(indeks);
  prefs.putString(kunci.c_str(), catatan);

  indeks = (indeks + 1) % JUMLAH_LOG;
  if (jumlah < JUMLAH_LOG) jumlah++;

  prefs.putInt("logNext", indeks);
  prefs.putInt("logCount", jumlah);

  Serial.println("[RIWAYAT] " + catatan);

  // Kirim event penting ke dashboard web
  if (kejadian == "SIMULASI ALARM AKTIF") {
    antreKejadianWeb("alarm_on", "SIMULASI - " + catatan);
  } else if (kejadian == "ALARM BAHAYA AKTIF") {
    antreKejadianWeb("alarm_on", "SENSOR - " + catatan);
  } else if (kejadian == "KONDISI KEMBALI NORMAL") {
    antreKejadianWeb("alarm_off", catatan);
  } else if (kejadian == "WI-FI TERSAMBUNG") {
    antreKejadianWeb("wifi_on", catatan);
  } else if (kejadian == "WI-FI TERPUTUS") {
    antreKejadianWeb("wifi_off", catatan);
  } else if (kejadian == "PERANGKAT DINYALAKAN / SISTEM MULAI") {
    antreKejadianWeb("boot", catatan);
  }
}

// ================= 12. TAMPILKAN RIWAYAT =================
void tampilkanRiwayat() {
  int jumlah = prefs.getInt("logCount", 0);
  int indeksBerikutnya = prefs.getInt("logNext", 0);

  Serial.println();
  Serial.println("========== RIWAYAT GASGUARD ==========");

  if (jumlah == 0) {
    Serial.println("Belum ada kejadian tercatat.");
  } else {
    int awal = (jumlah < JUMLAH_LOG) ? 0 : indeksBerikutnya;

    for (int i = 0; i < jumlah; i++) {
      int indeks = (awal + i) % JUMLAH_LOG;
      String kunci = "log" + String(indeks);
      Serial.println(prefs.getString(kunci.c_str(), "Catatan kosong"));
    }
  }

  Serial.println("======================================");
  Serial.println();
}

// ================= 13. PENDAFTARAN PENGGUNA TELEGRAM =================
bool chatTerdaftar(const String& chatId) {
  for (int i = 0; i < jumlahPenerima; i++) {
    if (daftarChat[i] == chatId) return true;
  }
  return false;
}

bool daftarkanChat(const String& chatId) {
  if (chatId.length() == 0) return false;
  if (chatTerdaftar(chatId)) return true;

  if (jumlahPenerima >= MAX_PENERIMA) {
    Serial.println("Daftar penerima penuh!");
    return false;
  }

  daftarChat[jumlahPenerima] = chatId;
  jumlahPenerima++;

  String data = "";
  for (int i = 0; i < jumlahPenerima; i++) {
    if (i > 0) data += ",";
    data += daftarChat[i];
  }

  prefs.putString("recipients", data);

  Serial.print("Penerima terdaftar: ");
  Serial.println(chatId);
  return true;
}

// ================= 14. MEMUAT DAFTAR TELEGRAM =================
void muatDaftarChat() {
  String data = prefs.getString("recipients", "");
  jumlahPenerima = 0;
  int mulai = 0;

  while (mulai < data.length() && jumlahPenerima < MAX_PENERIMA) {
    int akhir = data.indexOf(',', mulai);
    if (akhir == -1) akhir = data.length();

    String id = data.substring(mulai, akhir);
    id.trim();

    if (id.length() > 0 && !chatTerdaftar(id)) {
      daftarChat[jumlahPenerima++] = id;
    }

    mulai = akhir + 1;
  }

  Serial.print("Jumlah penerima tersimpan: ");
  Serial.println(jumlahPenerima);
}

// ================= 15. ENCODE TELEGRAM =================
String urlEncode(const String& teks) {
  String hasil;
  char hex[4];

  for (size_t i = 0; i < teks.length(); i++) {
    uint8_t c = (uint8_t)teks[i];

    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      hasil += (char)c;
    } else {
      sprintf(hex, "%%%02X", c);
      hasil += hex;
    }
  }

  return hasil;
}

// ================= 16. KIRIM TELEGRAM =================
bool kirimTelegramKe(const String& chatId, const String& pesan) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Telegram gagal: WiFi offline");
    return false;
  }

  WiFiClientSecure client;
  client.setInsecure();   // Khusus prototipe

  HTTPClient http;
  http.setTimeout(8000);

  String url = "https://api.telegram.org/bot";
  url += BOT_TOKEN;
  url += "/sendMessage";

  if (!http.begin(client, url)) {
    Serial.println("Telegram gagal koneksi");
    return false;
  }

  http.addHeader("Content-Type", "application/x-www-form-urlencoded");

  String data = "chat_id=";
  data += urlEncode(chatId);
  data += "&text=";
  data += urlEncode(pesan);

  int kode = http.POST(data);

  Serial.print("Telegram HTTP: ");
  Serial.println(kode);

  String respons = http.getString();
  if (kode != 200) Serial.println(respons);

  http.end();
  return kode == 200;
}

// ================= 17. KIRIM KE SEMUA PENGGUNA =================
bool kirimTelegramSemua(const String& pesan) {
  if (jumlahPenerima == 0) {
    Serial.println("Belum ada pengguna /start");
    return false;
  }

  bool semuaBerhasil = true;

  for (int i = 0; i < jumlahPenerima; i++) {
    if (!kirimTelegramKe(daftarChat[i], pesan)) semuaBerhasil = false;
    delay(150);
  }

  return semuaBerhasil;
}

// ================= 18. CEK PENDAFTARAN TELEGRAM =================
void cekPendaftaranTelegram() {
  if (String(BOT_TOKEN).startsWith("GANTI_")) return;
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  http.setTimeout(8000);

  String url = "https://api.telegram.org/bot";
  url += BOT_TOKEN;
  url += "/getUpdates?offset=";
  url += String(lastUpdateId);
  url += "&timeout=0";

  if (!http.begin(client, url)) return;

  int kode = http.GET();

  if (kode != 200) {
    Serial.print("getUpdates HTTP: ");
    Serial.println(kode);
    http.end();
    return;
  }

  DynamicJsonDocument doc(12288);
  DeserializationError error = deserializeJson(doc, http.getStream());
  http.end();

  if (error) {
    Serial.println("Gagal membaca JSON Telegram");
    return;
  }

  if (!(doc["ok"] | false)) return;

  JsonArray hasil = doc["result"].as<JsonArray>();

  for (JsonObject update : hasil) {
    long updateId = update["update_id"] | 0L;
    if (updateId >= lastUpdateId) lastUpdateId = updateId + 1;

    JsonObject pesan = update["message"];
    if (pesan.isNull()) continue;

    String teks = pesan["text"] | "";
    if (!teks.startsWith("/start") && !teks.startsWith("/daftar")) continue;

    String jenisChat = pesan["chat"]["type"] | "";
    if (jenisChat != "private") continue;

    String chatId = String(pesan["chat"]["id"].as<long long>());
    bool sudahAda = chatTerdaftar(chatId);

    if (daftarkanChat(chatId)) {
      String balasan;

      if (sudahAda) {
        balasan = "GASGUARD IoT MINI\nAkun Anda sudah terdaftar.";
      } else {
        balasan = "GASGUARD IoT MINI\n"
                  "Pendaftaran berhasil!\n"
                  "Anda akan menerima notifikasi kebocoran gas.";
      }

      kirimTelegramKe(chatId, balasan);

      if (!sudahAda) catatKejadian("PENGGUNA TELEGRAM BARU TERDAFTAR");
    } else {
      kirimTelegramKe(chatId,
        "Pendaftaran gagal. Kapasitas pengguna penuh.");
    }
  }
}

// ================= 19. SENSOR MQ-5 + BUZZER =================
void cekSensor() {
  unsigned long sekarang = millis();
  int nilaiDO = digitalRead(MQ5_PIN);
  nilaiDOGlobal = nilaiDO;
  bool gas = (nilaiDO == GAS_DETECTED);

  if (gas) {
    mulaiNormal = 0;
    if (mulaiBahaya == 0) mulaiBahaya = sekarang;
    if (sekarang - mulaiBahaya >= DETEKSI_MS) alarmSensor = true;
  } else {
    mulaiBahaya = 0;
    if (mulaiNormal == 0) mulaiNormal = sekarang;
    if (sekarang - mulaiNormal >= NORMAL_MS) alarmSensor = false;
  }

  bool kondisiBahaya = alarmSensor || simulasi;
  digitalWrite(BUZZER_PIN, kondisiBahaya ? HIGH : LOW);

  if (kondisiBahaya != alarmAktif) {
    alarmAktif = kondisiBahaya;

    if (alarmAktif) {
      telegramTerkirim = false;
      whatsappTerkirim = false;
      waktuTelegram = 0;
      terakhirCobaWA = 0;

      catatKejadian(simulasi ? "SIMULASI ALARM AKTIF"
                             : "ALARM BAHAYA AKTIF");
      Serial.println("ALARM GASGUARD AKTIF!");
    } else {
      catatKejadian("KONDISI KEMBALI NORMAL");
      Serial.println("ALARM GASGUARD NORMAL");
    }
  }

  Serial.print("MQ5 DO: ");
  Serial.print(nilaiDO);
  Serial.print(" | Status: ");
  Serial.println(alarmAktif ? "BAHAYA" : "NORMAL");
}

// ================= 20. NOTIFIKASI TELEGRAM OTOMATIS =================
void cekTelegram() {
  if (!alarmAktif || telegramTerkirim) return;
  if (waktuTelegram != 0 &&
      millis() - waktuTelegram < RETRY_TELEGRAM) return;

  waktuTelegram = millis();

  String pesan =
    "GASGUARD IoT MINI\n"
    "PERINGATAN!\n"
    "Potensi kebocoran gas LPG terdeteksi.\n"
    "Status: BAHAYA\n"
    "Hindari sumber api dan sakelar listrik.\n"
    "Jauhi lokasi yang dicurigai bocor.";

  if (kirimTelegramSemua(pesan)) {
    telegramTerkirim = true;
    catatKejadian("NOTIFIKASI TELEGRAM TERKIRIM KE SEMUA PENERIMA");
    Serial.println("Notifikasi Telegram berhasil");
  } else {
    catatKejadian("PENGIRIMAN NOTIFIKASI TELEGRAM GAGAL/SEBAGIAN");
    Serial.println("Notifikasi Telegram akan dicoba ulang");
  }
}

// ================= 21. CEK KONEKSI WIFI =================
void cekKoneksi() {
  bool wifiSekarang = (WiFi.status() == WL_CONNECTED);

  if (wifiSekarang != wifiSebelumnya) {
    wifiSebelumnya = wifiSekarang;
    catatKejadian(wifiSekarang ? "WI-FI TERSAMBUNG" : "WI-FI TERPUTUS");

    if (wifiSekarang) {
      Serial.print("IP Dashboard: http://");
      Serial.println(WiFi.localIP());
    }
  }

  if (!wifiSekarang) WiFi.reconnect();
}

// ================= DASHBOARD WEB LOKAL ESP32 =================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="id">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>GasGuard - Monitoring Gas</title>
<style>
:root { --bg:#f4f7fb; --card:#fff; --text:#152238; --muted:#728096; --line:#e7edf5;
  --blue:#315efb; --green:#0dba8b; --yellow:#f2a900; --red:#e63848; }
* { box-sizing:border-box; }
body { margin:0; font-family:Arial,Helvetica,sans-serif; background:var(--bg); color:var(--text); }
.header { background:#fff; border-bottom:1px solid var(--line); padding:17px 24px; display:flex;
  justify-content:space-between; align-items:center; gap:12px; flex-wrap:wrap; }
.brand { display:flex; align-items:center; gap:12px; }
.brand-icon { width:44px; height:44px; display:grid; place-items:center; background:#e9efff; border-radius:14px; font-size:23px; }
.brand h1 { font-size:20px; margin:0 0 4px; }
.brand p { font-size:12px; color:var(--muted); margin:0; }
.connection { display:flex; align-items:center; gap:8px; font-size:13px; color:var(--muted); }
.dot { width:9px; height:9px; border-radius:50%; background:#9ca3af; }
.dot.online { background:var(--green); }
.container { max-width:1200px; padding:24px; margin:auto; }
.page-heading { display:flex; justify-content:space-between; align-items:center; gap:12px; flex-wrap:wrap; margin-bottom:22px; }
.page-heading h2 { font-size:25px; margin:0 0 7px; }
.page-heading p { margin:0; font-size:13px; color:var(--muted); }
.badge { padding:10px 14px; border-radius:12px; background:#e8edf5; color:#526176; font-size:12px; font-weight:bold; }
.badge.normal { background:#dff8ee; color:#087b5b; }
.badge.warning { background:#fff2cf; color:#986600; }
.badge.danger { background:#ffe4e7; color:#b82030; }
.grid { display:grid; grid-template-columns:repeat(4,minmax(0,1fr)); gap:16px; }
.card { background:var(--card); border:1px solid var(--line); border-radius:18px; padding:21px; box-shadow:0 5px 20px rgba(28,44,76,.035); }
.metric-label { font-size:13px; color:var(--muted); }
.metric-value { font-size:30px; font-weight:800; margin-top:17px; }
.metric-note { font-size:12px; color:var(--muted); margin-top:8px; line-height:1.5; }
.content-grid { display:grid; grid-template-columns:1.4fr 1fr; gap:16px; margin-top:18px; }
.card h3 { font-size:16px; margin:0 0 18px; }
.status-panel { border-radius:16px; padding:20px; background:#f0f4fa; border:1px solid var(--line); }
.status-panel.normal { background:#e9fbf4; border-color:#c9f3e3; }
.status-panel.warning { background:#fff8e6; border-color:#f8e5ae; }
.status-panel.danger { background:#fff0f1; border-color:#ffcdd2; }
.status-title { font-size:22px; font-weight:800; margin-bottom:9px; }
.status-description { font-size:13px; color:var(--muted); line-height:1.6; }
.progress { width:100%; height:10px; border-radius:10px; background:#e9edf4; overflow:hidden; margin-top:22px; }
.progress-bar { width:0; height:100%; border-radius:10px; background:var(--blue); transition:width .35s ease; }
.legend { display:flex; justify-content:space-between; gap:8px; flex-wrap:wrap; margin-top:12px; color:var(--muted); font-size:11px; }
.indicator-list { display:grid; gap:12px; }
.indicator { display:flex; align-items:center; justify-content:space-between; padding:13px; border:1px solid var(--line); border-radius:12px; font-size:13px; }
.indicator strong { color:#66758a; }
.indicator strong.active { color:var(--green); }
.indicator strong.danger { color:var(--red); }
.table-wrap { overflow-x:auto; }
table { width:100%; border-collapse:collapse; font-size:13px; }
th,td { padding:13px 9px; text-align:left; border-bottom:1px solid var(--line); }
th { color:var(--muted); font-weight:600; }
.empty { color:var(--muted); text-align:center; padding:25px; }
.footer { text-align:center; color:var(--muted); font-size:11px; padding:25px 10px; line-height:1.7; }
.small-note { font-size:12px; line-height:1.7; color:var(--muted); margin-top:16px; }
@media (max-width:900px) {
  .grid { grid-template-columns:repeat(2,minmax(0,1fr)); }
  .content-grid { grid-template-columns:1fr; }
}
@media (max-width:520px) {
  .header { padding:15px; }
  .container { padding:15px; }
  .grid { grid-template-columns:1fr 1fr; gap:10px; }
  .card { padding:15px; border-radius:14px; }
  .metric-value { font-size:24px; }
  .page-heading h2 { font-size:21px; }
  .brand h1 { font-size:17px; }
  .metric-note { font-size:11px; }
}
</style>
</head>
<body>
<header class="header">
  <div class="brand">
    <div class="brand-icon">🛡️</div>
    <div><h1>GasGuard</h1><p>Smart Gas Monitoring System</p></div>
  </div>
  <div class="connection">
    <span class="dot" id="connectionDot"></span>
    <span id="connectionText">Menghubungkan...</span>
  </div>
</header>
<main class="container">
  <section class="page-heading">
    <div><h2>Dashboard Monitoring</h2><p>Pemantauan sensor gas secara real-time</p></div>
    <div class="badge" id="mainBadge">MENUNGGU DATA</div>
  </section>
  <section class="grid">
    <div class="card">
      <div class="metric-label">Nilai Digital MQ-5 (DO)</div>
      <div class="metric-value" id="sensorValue">--</div>
      <div class="metric-note">DO aktif LOW: 0 = gas terdeteksi, 1 = normal</div>
    </div>
    <div class="card">
      <div class="metric-label">Status Gas</div>
      <div class="metric-value" id="gasStatus" style="font-size:23px">--</div>
      <div class="metric-note" id="gasStatusNote">Menunggu pembacaan sensor</div>
    </div>
    <div class="card">
      <div class="metric-label">Koneksi Wi-Fi</div>
      <div class="metric-value" id="wifiStatus" style="font-size:23px">--</div>
      <div class="metric-note" id="wifiIP">IP: --</div>
    </div>
    <div class="card">
      <div class="metric-label">Telegram</div>
      <div class="metric-value" id="telegramStatus" style="font-size:23px">--</div>
      <div class="metric-note">Status konfigurasi bot</div>
    </div>
  </section>
  <section class="content-grid">
    <div class="card">
      <h3>Analisis Kondisi Sensor</h3>
      <div class="status-panel" id="statusPanel">
        <div class="status-title" id="panelTitle">Menunggu data...</div>
        <div class="status-description" id="panelDescription">Dashboard sedang menunggu data dari ESP32.</div>
        <div class="progress"><div class="progress-bar" id="progressBar"></div></div>
        <div class="legend">
          <span>DO = 0</span><span>DO = 1: Normal</span>
          <span>DO = 0: Gas terdeteksi</span><span>DO = 1</span>
        </div>
      </div>
      <p class="small-note">Pembacaan DO hanya menunjukkan kondisi digital modul, bukan kadar gas dalam ppm. Kalibrasi dan pengujian sensor tetap diperlukan.</p>
    </div>
    <div class="card">
      <h3>Status Perangkat</h3>
      <div class="indicator-list">
        <div class="indicator"><span>🟢 LED Normal (opsional)</span><strong id="greenLed">--</strong></div>
        <div class="indicator"><span>🔴 LED Bahaya (opsional)</span><strong id="redLed">--</strong></div>
        <div class="indicator"><span>🔊 Buzzer</span><strong id="buzzerStatus">--</strong></div>
        <div class="indicator"><span>📡 Sensor</span><strong id="sensorReady">--</strong></div>
      </div>
    </div>
  </section>
  <section class="card" style="margin-top:18px">
    <h3>Riwayat Kejadian Sistem</h3>
    <div class="table-wrap">
      <table>
        <thead><tr><th>Waktu</th><th>Data Sensor</th><th>Kejadian</th></tr></thead>
        <tbody id="historyBody">
          <tr><td colspan="3" class="empty">Belum ada riwayat kejadian.</td></tr>
        </tbody>
      </table>
    </div>
  </section>
  <div class="footer">
    GasGuard IoT Monitoring · ESP32 + MQ-5<br>
    Dashboard diperbarui otomatis melalui HTTP setiap 1 detik.<br>
    Prototipe edukasi — bukan pengganti detektor gas bersertifikat.
  </div>
</main>
<script>
function setText(id, value) {
  document.getElementById(id).textContent = value;
}

function updateDashboard(d) {
  setText('sensorValue', d.value);
  setText('gasStatus', d.status);
  setText('gasStatusNote', d.description);
  setText('wifiStatus', d.wifi ? 'Online' : 'Offline');
  setText('wifiIP', 'IP: ' + (d.ip || '--'));
  setText('telegramStatus', d.telegramConfigured ? 'Siap' : 'Belum diatur');
  setText('greenLed', 'TIDAK DIPASANG');
  setText('redLed', 'TIDAK DIPASANG');
  setText('buzzerStatus', d.buzzer ? 'AKTIF' : 'MATI');
  setText('sensorReady', d.ready ? 'AKTIF' : 'PERIKSA');
  setText('panelTitle', d.panelTitle);
  setText('panelDescription', d.description);

  const panel = document.getElementById('statusPanel');
  const badge = document.getElementById('mainBadge');
  panel.className = 'status-panel';
  badge.className = 'badge';

  if (d.state === 'NORMAL') {
    panel.classList.add('normal');
    badge.classList.add('normal');
  } else if (d.state === 'DANGER') {
    panel.classList.add('danger');
    badge.classList.add('danger');
  }

  setText('mainBadge', d.status);
  document.getElementById('progressBar').style.width =
    (d.state === 'DANGER' ? '100%' : '0%');
  renderHistory(d.history || []);
}

function renderHistory(history) {
  const body = document.getElementById('historyBody');

  if (!history.length) {
    body.innerHTML = '<tr><td colspan="3" class="empty">Belum ada riwayat kejadian.</td></tr>';
    return;
  }

  body.innerHTML = '';
  history.forEach(function(item) {
    const row = document.createElement('tr');
    [item.time, item.value, item.status].forEach(function(v) {
      const cell = document.createElement('td');
      cell.textContent = v;
      row.appendChild(cell);
    });
    body.appendChild(row);
  });
}

async function refreshDashboard() {
  try {
    const response = await fetch('/api/status?t=' + Date.now(), { cache: 'no-store' });
    if (!response.ok) throw new Error('HTTP ' + response.status);
    const data = await response.json();
    updateDashboard(data);
    setText('connectionText', 'Terhubung ke ESP32');
    document.getElementById('connectionDot').classList.add('online');
  } catch (error) {
    setText('connectionText', 'Koneksi terputus');
    document.getElementById('connectionDot').classList.remove('online');
    console.log('Dashboard:', error);
  }
}

refreshDashboard();
setInterval(refreshDashboard, 1000);
</script>
</body>
</html>
)rawliteral";

void handleDashboardStatus() {
  DynamicJsonDocument doc(4096);
  bool bahaya = alarmAktif;

  doc["value"] = nilaiDOGlobal;
  doc["status"] = bahaya ? "BAHAYA" : "NORMAL";
  doc["description"] = bahaya
    ? "Potensi kebocoran gas terdeteksi. Jauhi sumber api."
    : "Tidak terdeteksi kondisi bahaya berdasarkan keluaran DO.";
  doc["wifi"] = (WiFi.status() == WL_CONNECTED);
  doc["ip"] = WiFi.localIP().toString();
  doc["telegramConfigured"] =
    (String(BOT_TOKEN).length() > 20 &&
     !String(BOT_TOKEN).startsWith("GANTI_"));
  doc["warningThreshold"] = "DO=1";
  doc["dangerThreshold"] = "DO=0";
  doc["greenLed"] = false;
  doc["redLed"] = false;
  doc["buzzer"] = bahaya;
  doc["ready"] = true;
  doc["panelTitle"] = bahaya ? "PERINGATAN GAS!" : "KONDISI NORMAL";
  doc["state"] = bahaya ? "DANGER" : "NORMAL";

  JsonArray history = doc.createNestedArray("history");
  int jumlah = prefs.getInt("logCount", 0);
  int next = prefs.getInt("logNext", 0);
  int awal = (jumlah < JUMLAH_LOG) ? 0 : next;

  for (int i = 0; i < jumlah; i++) {
    int idx = (awal + i) % JUMLAH_LOG;
    String key = "log" + String(idx);
    String catatan = prefs.getString(key.c_str(), "");
    int pemisah = catatan.indexOf(" | ");
    String waktu = pemisah >= 0 ? catatan.substring(0, pemisah) : "-";
    String kejadian = pemisah >= 0 ? catatan.substring(pemisah + 3) : catatan;

    JsonObject item = history.createNestedObject();
    item["time"] = waktu;
    item["value"] = "-";
    item["status"] = kejadian;
  }

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void mulaiDashboard() {
  server.on("/", HTTP_GET, []() {
    server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
  });
  server.on("/api/status", HTTP_GET, handleDashboardStatus);
  server.onNotFound([]() {
    server.send(404, "text/plain", "Endpoint tidak ditemukan");
  });
  server.begin();
  Serial.println("Dashboard lokal aktif pada port 80");
}

// ================= 22. SETUP =================
void setup() {
  Serial.begin(115200);

  pinMode(MQ5_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  prefs.begin("gasguard", false);
  muatDaftarChat();
  catatKejadian("PERANGKAT DINYALAKAN / SISTEM MULAI");

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(ssid, pass);

  mulaiDashboard();
  configTzTime("WIB-7", "pool.ntp.org", "time.google.com");

  timer.setInterval(500UL, cekSensor);
  timer.setInterval(1000UL, cekTelegram);
  timer.setInterval(5000UL, cekPendaftaranTelegram);
  timer.setInterval(10000UL, cekKoneksi);
  timer.setInterval(1000UL, prosesAntreanWeb);
  timer.setInterval(2000UL, cekWhatsApp);

  Serial.println();
  Serial.println("==================================");
  Serial.println("GASGUARD IoT MINI");
  Serial.println("SMART GAS HISTORY ANALYTICS + LOCAL DASHBOARD");
  Serial.println("==================================");
  Serial.println("MQ-5         : AKTIF");
  Serial.println("BUZZER       : AKTIF");
  Serial.println("TELEGRAM     : DIKONFIGURASI");
  Serial.println("WEB HISTORY  : DIKONFIGURASI");
  Serial.println("WHATSAPP     : DIKONFIGURASI");
  Serial.println("==================================");
  Serial.println("Dashboard: buka http://IP_ESP32/ di browser");
  Serial.println("T = Simulasi alarm ON/OFF");
  Serial.println("H = Lihat riwayat");
  Serial.println("L = Lihat pengguna Telegram");
}

// ================= 23. LOOP =================
void loop() {
  server.handleClient();

  if (Serial.available()) {
    char perintah = Serial.read();

    if (perintah == 'T' || perintah == 't') {
      simulasi = !simulasi;
      Serial.println(simulasi ? "SIMULASI ON" : "SIMULASI OFF");
    }

    if (perintah == 'H' || perintah == 'h') tampilkanRiwayat();

    if (perintah == 'L' || perintah == 'l') {
      Serial.print("Jumlah penerima: ");
      Serial.println(jumlahPenerima);

      for (int i = 0; i < jumlahPenerima; i++) {
        Serial.println(daftarChat[i]);
      }
    }
  }

  timer.run();
}
