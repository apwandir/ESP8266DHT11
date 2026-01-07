/****************************************************
 * FINAL: ESP8266 Monitor Suhu (Hemat Kuota Blynk)
 * Fitur: 
 * - Realtime LCD & Alarm (Cepat)
 * - Blynk Sync (Hemat/Lambat)
 * - Balas chat ke PENGIRIM (bukan cuma ke Admin)
 * - Notifikasi Bahaya tetap ke ADMIN
 * - Auto Reconnect WiFi Stabil
 ****************************************************/


/* ============ ISI TOKEN & WIFI DI SINI ============ */
#define BLYNK_TEMPLATE_ID "TMPL6fDTDlxxxxx"
#define BLYNK_TEMPLATE_NAME "Monitoring Suhu dan Kelembaban"
#define BLYNK_AUTH_TOKEN "ma8XT7x26f31V72TYXAVdb2nRF5xxxxx"

char ssid[] = "FREE-WIFI";
char pass[] = "xxxxx";

String botToken = "8202843848:AAHyxxyI2KHsq_TWNtxvk89tVBCYkxxxxxxx";

// Ganti chatID lama menjadi adminID (Tujuan khusus alarm bahaya)
String adminID  = "2XXXXXXXXX"; 


/* ============ LIBRARY ============ */
#include <ESP8266WiFi.h>
#include <BlynkSimpleEsp8266.h>
#include <DHT.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecure.h>


/* ============ KONFIGURASI HARDWARE ============ */
#define DHTPIN D7
#define DHTTYPE DHT11
DHT dht(DHTPIN, DHTTYPE);

LiquidCrystal_I2C lcd(0x27, 16, 2);

#define LED_GREEN D8
#define LED_RED   D6

#define TEMP_LIMIT 26.0
#define HUM_LIMIT  75.0

/* ============ VARIABEL GLOBAL ============ */
BlynkTimer timer;
unsigned long lastCheckTelegram = 0;
unsigned long lastWifiCheck = 0;
String lastMessageID = "";

float lastTemp = 0;
float lastHum = 0;
bool alertSent = false;

/* ==================================================
 * FUNGSI: KIRIM PESAN KE TELEGRAM (DINAMIS)
 * Sekarang menerima parameter 'targetID'
 * ================================================== */
void telegramSend(String msg, String targetID) {
  if (WiFi.status() != WL_CONNECTED) return;

  // 1. Encoding URL sederhana
  msg.replace(" ", "%20");
  msg.replace("\n", "%0A");

  WiFiClientSecure client;
  client.setInsecure();
  
  // === PERBAIKAN PENTING DI SINI ===
  // Memperbesar buffer agar handshake HTTPS tidak putus
  client.setBufferSizes(1024, 1024); 
  client.setTimeout(10000); // Perpanjang timeout jadi 10 detik
  // =================================
  
  HTTPClient https;
  String url = "https://api.telegram.org/bot" + botToken +
               "/sendMessage?chat_id=" + targetID +
               "&text=" + msg;

  Serial.print("Mencoba kirim ke: ");
  Serial.println(targetID);

  if (https.begin(client, url)) {
    int httpCode = https.GET();
    
    // Tampilkan respon kode untuk debugging
    if (httpCode > 0) {
      // HTTP 200 artinya sukses
      if (httpCode == 200) {
        Serial.println("Telegram: Sukses Terkirim!");
      } else {
        Serial.print("Telegram: Terkirim tapi Error API. Code: ");
        Serial.println(httpCode);
        Serial.println(https.getString()); // Lihat pesan error dari Telegram
      }
    } else {
      Serial.print("Telegram: Gagal Koneksi. Error Code: ");
      Serial.println(httpCode);
      Serial.println(https.errorToString(httpCode));
    }
    https.end();
  } else {
    Serial.println("Telegram: Gagal melakukan koneksi HTTPS");
  }
}

/* ==================================================
 * FUNGSI: CEK PERINTAH (COMMAND)
 * ================================================== */
void checkTelegramCommand() {
  if (millis() - lastCheckTelegram < 3000) return;
  lastCheckTelegram = millis();

  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(3000); 
  HTTPClient https;

  String url = "https://api.telegram.org/bot" + botToken + "/getUpdates?offset=-1";

  if (!https.begin(client, url)) return;
  
  int httpCode = https.GET();
  if (httpCode != 200) {
    https.end();
    return;
  }

  String payload = https.getString();
  https.end();
  
  if (payload.indexOf("message") == -1) return;

  // 1. Ambil Message ID (Untuk cek duplikat)
  int idStart = payload.indexOf("\"message_id\":") + 14;
  int idEnd = payload.indexOf(",", idStart);
  String msgID = payload.substring(idStart, idEnd);

  if (msgID == lastMessageID) return;
  lastMessageID = msgID;

  // 2. Ambil ID PENGIRIM (Sender ID)
  int chatObjStart = payload.indexOf("\"chat\":{\"id\":");
  if (chatObjStart == -1) return; // Validasi takut JSON beda format
  
  int senderIdStart = chatObjStart + 13; // panjang string "chat":{"id":
  int senderIdEnd = payload.indexOf(",", senderIdStart);
  String senderID = payload.substring(senderIdStart, senderIdEnd);

  // 3. Ambil Isi Pesan
  int textStart = payload.indexOf("\"text\":\"") + 8;
  int textEnd = payload.indexOf("\"", textStart);
  String text = payload.substring(textStart, textEnd);
  text.toLowerCase();

  Serial.print("Command dari ");
  Serial.print(senderID);
  Serial.print(": ");
  Serial.println(text);

  // 4. Balas ke PENGIRIM (Gunakan senderID)
  if (text == "/menu" || text == "/start") {
    telegramSend("MENU MONITORING%0A/suhu - Cek Suhu%0A/kelembaban - Cek Hum%0A/status - Cek Semua", senderID);
  }
  else if (text == "/suhu") {
    telegramSend("Suhu saat ini: " + String(lastTemp, 1) + "C", senderID);
  }
  else if (text == "/kelembaban") {
    telegramSend("Kelembaban: " + String(lastHum, 1) + "%", senderID);
  }
  else if (text == "/status") {
    String status = alertSent ? "BAHAYA (PANAS)" : "NORMAL (AMAN)";
    String msg = "STATUS: " + status + "%0A" +
                 "Suhu: " + String(lastTemp, 1) + "C%0A" +
                 "Hum: " + String(lastHum, 1) + "%";
    telegramSend(msg, senderID);
  }
}

/* ==================================================
 * FUNGSI: KIRIM DATA KE BLYNK (HEMAT KUOTA)
 * ================================================== */
void sendToBlynk() {
  if (WiFi.status() == WL_CONNECTED && !isnan(lastTemp)) {
    Serial.println("--- Sync Blynk ---");
    Blynk.virtualWrite(V0, lastTemp);
    Blynk.virtualWrite(V1, lastHum);
  }
}

/* ==================================================
 * FUNGSI: SENSOR & ALARM (Notif Bahaya ke Admin)
 * ================================================== */
void processSensor() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();

  if (isnan(t) || isnan(h)) {
    lcd.clear(); lcd.print("Sensor Error");
    return;
  }

  lastTemp = t;
  lastHum = h;

  // LCD Update
  lcd.clear();
  lcd.setCursor(0,0); lcd.print("T:"); lcd.print(t,1); lcd.print("C");
  lcd.setCursor(9,0); lcd.print("H:"); lcd.print(h,1); lcd.print("%");

  bool isDanger = (t > TEMP_LIMIT || h > HUM_LIMIT);

  if (isDanger) {
    digitalWrite(LED_RED, HIGH);
    digitalWrite(LED_GREEN, LOW);
    lcd.setCursor(0,1); lcd.print("STATUS: ALERT!");

    if (!alertSent) {
      // PERHATIKAN: Notifikasi bahaya dikirim ke adminID (Anda), bukan senderID
      String msg = "⚠️ PERINGATAN BAHAYA!%0A"
                   "Suhu: " + String(t, 1) + "C%0A"
                   "Lokasi: Data Center";
      telegramSend(msg, adminID); 
      alertSent = true;
    }
  } 
  else {
    digitalWrite(LED_RED, LOW);
    digitalWrite(LED_GREEN, HIGH);
    lcd.setCursor(0,1); lcd.print("Status: Aman   ");

    if (alertSent) {
      String msg = "✅ INFO PEMULIHAN%0ASuhu normal kembali.";
      telegramSend(msg, adminID); // Info normal juga ke Admin
      alertSent = false;
    }
  }
}

/* ==================================================
 * SETUP & LOOP
 * ================================================== */
void setup() {
  Serial.begin(115200);
  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_RED, OUTPUT);
  dht.begin();
  
  lcd.init(); lcd.backlight();
  lcd.setCursor(0,0); lcd.print("System Boot...");
  
  WiFi.begin(ssid, pass);
  int timeout = 0;
  while (WiFi.status() != WL_CONNECTED && timeout < 20) {
    delay(500); timeout++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Blynk.config(BLYNK_AUTH_TOKEN);
    Blynk.connect();
  }

  // Timer
  timer.setInterval(5000L, processSensor);
  timer.setInterval(60000L, sendToBlynk);
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    if (millis() - lastWifiCheck > 10000) {
      lastWifiCheck = millis();
      WiFi.reconnect();
    }
  } else {
    Blynk.run();
    checkTelegramCommand();
  }
  timer.run();
}