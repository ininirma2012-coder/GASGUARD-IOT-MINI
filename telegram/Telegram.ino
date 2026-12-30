// ==================================================
// TELEGRAM - GASGUARD IoT MINI
// File: Telegram.ino
//
// Catatan:
// - Tab ini digunakan bersama file utama GasGuard.ino.
// - Jangan upload BOT_TOKEN asli ke GitHub.
// - Ganti placeholder dengan token baru secara lokal.
// ==================================================

const char* BOT_TOKEN = "GANTI_DENGAN_TOKEN_BOT_TELEGRAM_BARU";

// Fungsi-fungsi di bawah menggunakan variabel/fungsi dari file utama:
// WiFi, prefs, MAX_PENERIMA, daftarChat, jumlahPenerima,
// lastUpdateId, RETRY_TELEGRAM, waktuTelegram, alarmAktif,
// telegramTerkirim, catatKejadian(), dan urlEncode().

// ================= 1. CEK PENGGUNA TERDAFTAR =================
bool chatTerdaftar(const String& chatId) {
  for (int i = 0; i < jumlahPenerima; i++) {
    if (daftarChat[i] == chatId) return true;
  }
  return false;
}

// ================= 2. DAFTARKAN PENGGUNA =================
bool daftarkanChat(const String& chatId) {
  if (chatId.length() == 0) return false;
  if (chatTerdaftar(chatId)) return true;

  if (jumlahPenerima >= MAX_PENERIMA) {
    Serial.println("Daftar penerima penuh!");
    return false;
  }

  daftarChat[jumlahPenerima++] = chatId;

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

// ================= 3. MUAT DAFTAR PENGGUNA =================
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

// ================= 4. ENCODE PESAN TELEGRAM =================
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

// ================= 5. KIRIM PESAN KE SATU PENGGUNA =================
bool kirimTelegramKe(const String& chatId, const String& pesan) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Telegram gagal: WiFi offline");
    return false;
  }

  WiFiClientSecure client;
  client.setInsecure(); // Untuk prototipe; gunakan validasi sertifikat untuk produksi.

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

// ================= 6. KIRIM PESAN KE SEMUA PENGGUNA =================
bool kirimTelegramSemua(const String& pesan) {
  if (jumlahPenerima == 0) {
    Serial.println("Belum ada pengguna /start");
    return false;
  }

  bool semuaBerhasil = true;

  for (int i = 0; i < jumlahPenerima; i++) {
    if (!kirimTelegramKe(daftarChat[i], pesan)) {
      semuaBerhasil = false;
    }
    delay(150);
  }

  return semuaBerhasil;
}

// ================= 7. CEK PENDAFTARAN /start =================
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

// ================= 8. NOTIFIKASI TELEGRAM OTOMATIS =================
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
