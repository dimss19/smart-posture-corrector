/*
 * ================================================================
 *  Smart Posture Corrector — v6.4
 *
 *  Hardware:
 *    ESP32-C3 Mini
 *    2x MPU6050 (addr 0x68 & 0x69)
 *    OLED SSD1306 128x64 I2C (0x3C)
 *    Touch sensor  GPIO 4  (active LOW)
 *    Vibration     GPIO 3  (active HIGH)
 *
 *  Perubahan v6.4:
 *    - FIX: WiFi tidak lagi menyebabkan restart saat diaktifkan
 *      dari menu (connectWiFi kini non-blocking dengan yield() agar
 *      WDT tidak ter-trigger selama proses koneksi)
 *    - Perintah konfigurasi via Serial Monitor DINONAKTIFKAN
 *      (set ssid, set pass, dll tidak lagi tersedia)
 *    - Konfigurasi WiFi/MQTT hanya dapat diubah langsung di source
 *      pada bagian KONFIGURASI DEFAULT di bawah, lalu flash ulang
 *    - Setelan getaran (durasi trigger & mode) dapat diubah via MQTT
 *      subscribe dari web, topic: smartposture/set/vibro
 *      Format JSON: {"trig":1,"mode":0}
 *        trig: 0=Instan, 1=10det, 2=20det, 3=30det
 *        mode: 0=Beep-beep, 1=Beep panjang, 2=Eskalasi
 *    - Toleransi sudut (Cobb) via MQTT topic: smartposture/set/tolerance
 *      Format JSON: {"tol":0}
 *        tol: 0=Ringan 10°, 1=Sedang 25°, 2=Berat 40°
 *
 *  Perubahan v6.5:
 *    - Kalibrasi otomatis 20 detik saat sensor baru dinyalakan
 *    - Menu Toleransi Sudut (Cobb): Ringan / Sedang / Berat
 *
 *  Struktur menu:
 *    IDLE (RoboEyes)
 *    └── tahan → MENU UTAMA (scrollable)
 *        ├── Kalibrasi
 *        │     ├── 20 detik
 *        │     ├── 30 detik
 *        │     └── < Kembali
 *        ├── Setelan Getar
 *        │     ├── Durasi trigger
 *        │     ├── Mode getaran
 *        │     └── < Kembali
 *        ├── Toleransi Sudut (Cobb)
 *        │     ├── Ringan 10-24
 *        │     ├── Sedang 25-39
 *        │     ├── Berat >40
 *        │     └── < Kembali
 *        ├── Setelan WiFi
 *        │     ├── WiFi ON / OFF (toggle)
 *        │     └── < Kembali
 *        └── < Kembali (ke IDLE)
 *
 *  Navigasi:
 *    Tap singkat = scroll
 *    Tahan 1.5s  = pilih / masuk
 * ================================================================
 */

#include <Wire.h>
#include <MPU6050.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_GFX.h>
#include <Preferences.h>
#include <math.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

// FluxGarage_RoboEyes defines N/S/E/W macros — undef before include
#ifdef N
  #undef N
#endif
#ifdef S
  #undef S
#endif
#ifdef E
  #undef E
#endif
#ifdef W
  #undef W
#endif
#include <FluxGarage_RoboEyes.h>

// ================================================================
//  KONFIGURASI DEFAULT (dapat diubah via Serial Monitor)
// ================================================================

// Panjang buffer konfigurasi
#define CFG_LEN 64

char cfgSsid[CFG_LEN]     = "esp";
char cfgPass[CFG_LEN]     = "qwertyuiop1";
char cfgBroker[CFG_LEN]   = "10.115.192.119";
int  cfgMqttPort          = 1883;
char cfgMqttUser[CFG_LEN] = "arduino_device";
char cfgMqttPass[CFG_LEN] = "1";

#define MQTT_CLIENT_ID  "ESP32-SmartPosture-C3"
#define TOPIC_POSTURE   "smartposture/sensor/posture"
#define TOPIC_HEARTBEAT "smartposture/heartbeat"
#define TOPIC_SET_VIBRO "smartposture/set/vibro"       // subscribe dari web
#define TOPIC_SET_TOL   "smartposture/set/tolerance"   // subscribe dari web
#define DEVICE_THOR_ID  "ESP32-SENSOR-A-001"
#define DEVICE_LUMB_ID  "ESP32-SENSOR-B-001"

// ================================================================
//  PIN & ALAMAT
// ================================================================

#define PIN_SDA    8
#define PIN_SCL    9
#define PIN_VIBRO  3
#define PIN_TOUCH  4

#define MPU1_ADDR  0x68
#define MPU2_ADDR  0x69
#define OLED_ADDR  0x3C
#define SCREEN_W   128
#define SCREEN_H    64

// ================================================================
//  SENSOR & FILTER
// ================================================================

#define ACCEL_SCALE  16384.0f
#define GYRO_SCALE     131.0f
#define CF_ALPHA         0.96f
#define CF_DT_MS           10
#define SENSOR_POLL_MS    500
#define AUTO_CALIB_MS   20000
#define MOVE_LO           0.80f
#define MOVE_HI           1.20f
#define CONF_WIN            5
#define CONF_RATIO        0.80f

// ================================================================
//  TIMING
// ================================================================

#define TAP_LONG_MS      1500
#define TAP_DEBOUNCE_MS    50
#define RECOVER_MS       1500
#define OLED_MS           100
#define SENSOR_MS          10
#define SERIAL_LOG_MS     500
#define MQTT_SEND_MS     2000
#define MQTT_HB_MS      10000
#define MQTT_RETRY_MS    5000

// ================================================================
//  DURASI TRIGGER
// ================================================================

const uint32_t TRIG_MS[]    = { 0, 10000, 20000, 30000 };
const char*    TRIG_LABEL[] = { "Instan","10 detik","20 detik","30 detik" };
#define        TRIG_COUNT   4

const uint32_t CALIB_MS[]    = { 20000, 30000 };
const char*    CALIB_LABEL[] = { "20 detik","30 detik" };
#define        CALIB_COUNT   2

// ================================================================
//  MODE GETARAN
// BEEP_BEEP : dua denyut pendek, repeat selama postur buruk
// BEEP_LONG : satu getaran panjang, repeat selama postur buruk
// ESCALATE  : intensitas naik, tetap repeat selama postur buruk
// ================================================================

enum VibroMode { VM_BEEP_BEEP = 0, VM_LONG, VM_ESCALATE };
const char* VM_LABEL[] = { "Beep-beep","Beep panjang","Eskalasi" };
#define     VM_COUNT   3

// ================================================================
//  ENUMS
// ================================================================

enum AppState {
  APP_IDLE,
  APP_MENU,
  APP_CALIB_DUR,
  APP_CALIB_RUN,
  APP_CALIB_DONE,
  APP_VIBRO_MENU,
  APP_TOL_MENU,
  APP_WIFI_MENU,
};

enum TimerState { TMR_MONITOR, TMR_ACCUM, TMR_TRIGGERED, TMR_RECOVER };
enum TapEvent   { TAP_NONE, TAP_SHORT, TAP_LONG };

// ================================================================
//  OBJEK GLOBAL
// ================================================================

MPU6050          mpu1(MPU1_ADDR);
MPU6050          mpu2(MPU2_ADDR);
Adafruit_SSD1306 display(SCREEN_W, SCREEN_H, &Wire, -1);
RoboEyes<Adafruit_SSD1306> roboEyes(display);

Preferences  prefs;
WiFiClient   wifiClient;
PubSubClient mqtt(wifiClient);

// ================================================================
//  STATE & DATA
// ================================================================

AppState   appState = APP_IDLE;
TimerState tmrState = TMR_MONITOR;

struct Sensor {
  bool  ready     = false;
  float cfPitch   = 0, cfRoll   = 0;
  float basePitch = 0, baseRoll = 0;
  float biasPitch = 0, biasRoll = 0;
  float pitch     = 0, roll     = 0;
};
Sensor thor, lumb;

bool    postureIsBad = false;
bool    isMoving     = false;
float   deviationT   = 0, deviationL = 0;
bool    confWin[CONF_WIN] = {};
uint8_t confHead     = 0;

uint32_t tmrStartMs     = 0;
uint32_t recoverStartMs = 0;
uint32_t badStartMs     = 0;

// Settings
uint8_t  trigIdx     = 1;
uint8_t  calibDurIdx = 0;
uint8_t  vibroMode   = VM_BEEP_BEEP;
bool     hasBaseline = false;
bool     wifiEnabled = false;   // WiFi OFF by default

// MQTT / WiFi
bool     wifiOk      = false;
bool     mqttOk      = false;
uint32_t lastMqttSend  = 0;
uint32_t lastMqttHb    = 0;
uint32_t lastMqttRetry = 0;

// Menu navigation
int menuIdx    = 0;
int subMenuIdx = 0;

// Menu scroll — tampilkan MAX_VISIBLE item sekaligus, geser jika perlu
#define MENU_VISIBLE 3   // baris item yang muat di layar (di bawah header + hint)
int menuScrollOffset    = 0;  // untuk MENU UTAMA
int subMenuScrollOffset = 0;  // untuk sub-menu
int vibroScrollOffset   = 0;
int trigScrollOffset    = 0;
int vmScrollOffset      = 0;

// Kalibrasi (non-blocking)
uint32_t calibStartMs    = 0;
uint32_t calibTargetMs   = 0;
bool     calibActive     = false;
bool     calibWasAuto    = false;
bool     calibReturnIdle = false;
uint32_t calibDoneAutoMs = 0;
uint32_t calibSamples    = 0;
double   calibSp1 = 0, calibSr1 = 0, calibSp2 = 0, calibSr2 = 0;

// Toleransi sudut (Cobb)
#define TOL_COUNT 3
const char* TOL_LABEL[] = { "Ringan 10-24", "Sedang 25-39", "Berat >40" };
const char* TOL_HINT[]  = { "Pantau & fisioterapi", "Biasanya brace", "Risiko gangguan" };
const float TOL_THR_BAD[]  = { 10.0f, 25.0f, 40.0f };
const float TOL_THR_GOOD[] = {  8.0f, 20.0f, 35.0f };

uint8_t tolIdx    = 0;
float   thrBad    = 10.0f;
float   thrGood   =  8.0f;
int     tolMenuCursor = 0;
int     tolScrollOffset = 0;

// Menu utama: 5 item (termasuk Kembali ke IDLE)
const char* MENU_ITEMS[] = {
  "Kalibrasi", "Setelan Getar", "Toleransi Sudut", "Setelan WiFi", "< Kembali"
};
#define     MENU_COUNT   5

// Sub-menu Setelan Getar
const char* VIBRO_ITEMS[] = { "Durasi trigger", "Mode getaran", "< Kembali" };
#define VIBRO_MENU_COUNT 3

int  vibroMenuIdx   = 0;
int  trigMenuCursor = 0;
int  vmMenuCursor   = 0;
bool inTrigSelect   = false;
bool inVmSelect     = false;

// Sub-menu WiFi
int  wifiMenuIdx = 0;
#define WIFI_MENU_COUNT 2  // Toggle ON/OFF + Kembali

// ================================================================
//  BAGIAN 1 — VIBRATION ENGINE
//  Getar repeat terus selama postur buruk (active=true)
//  Dipanggil tiap loop saat TMR_TRIGGERED
// ================================================================

struct VibroEngine {
  bool     active  = false;
  uint8_t  phase   = 0;
  uint32_t phaseMs = 0;
  uint8_t  repeats = 0;
  uint8_t  maxRep  = 1;

  // trigger() hanya set active jika belum jalan
  void trigger(uint8_t mode, uint32_t badDurationMs) {
    if (active) return;
    active  = true;
    phase   = 0;
    repeats = 0;
    phaseMs = millis();
    if (mode == VM_ESCALATE) {
      if      (badDurationMs < 30000) maxRep = 1;
      else if (badDurationMs < 60000) maxRep = 2;
      else                            maxRep = 3;
    } else {
      maxRep = 1;
    }
  }

  void stop() {
    active = false;
    phase  = 0;
    repeats = 0;
    digitalWrite(PIN_VIBRO, LOW);
  }

  // update() dipanggil setiap loop selama TRIGGERED
  // Setelah satu siklus selesai, langsung mulai ulang (repeat)
  void update(uint8_t mode, uint32_t badDurationMs) {
    if (!active) return;
    uint32_t now = millis();

    if (mode == VM_BEEP_BEEP) {
      // ON 80ms → OFF 80ms → ON 80ms → OFF 400ms → ulang
      const uint16_t timings[] = { 80, 80, 80, 400 };
      const bool     states[]  = { true, false, true, false };
      const uint8_t  nPhase    = 4;

      if (now - phaseMs >= timings[phase]) {
        phase++;
        if (phase >= nPhase) {
          phase = 0;
          // Satu siklus selesai — langsung mulai lagi (repeat tanpa batas)
          digitalWrite(PIN_VIBRO, HIGH);
        } else {
          digitalWrite(PIN_VIBRO, states[phase] ? HIGH : LOW);
        }
        phaseMs = now;
      }

    } else if (mode == VM_LONG) {
      // ON 1200ms → OFF 600ms → ulang
      const uint16_t timings[] = { 1200, 600 };
      const bool     states[]  = { true, false };
      const uint8_t  nPhase    = 2;

      if (now - phaseMs >= timings[phase]) {
        phase = (phase + 1) % nPhase;
        digitalWrite(PIN_VIBRO, states[phase] ? HIGH : LOW);
        phaseMs = now;
      }

    } else if (mode == VM_ESCALATE) {
      // Sama dengan BEEP_BEEP, interval makin cepat sesuai maxRep
      uint16_t onTime  = 100;
      uint16_t offTime = max(100, 400 - (int)(maxRep - 1) * 100);
      const uint16_t timings[] = { (uint16_t)onTime, 80, (uint16_t)onTime, (uint16_t)offTime };
      const bool     states[]  = { true, false, true, false };
      const uint8_t  nPhase    = 4;

      if (now - phaseMs >= timings[phase]) {
        phase++;
        if (phase >= nPhase) {
          phase = 0;
          // Update maxRep berdasarkan durasi terkini
          if      (badDurationMs < 30000) maxRep = 1;
          else if (badDurationMs < 60000) maxRep = 2;
          else                            maxRep = 3;
          digitalWrite(PIN_VIBRO, HIGH);
        } else {
          digitalWrite(PIN_VIBRO, states[phase] ? HIGH : LOW);
        }
        phaseMs = now;
      }
    }
  }
} vibro;

// ================================================================
//  BAGIAN 2 — WiFi & MQTT
// ================================================================

// ── MQTT callback: terima perintah setelan getaran dari web ───────
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  char msg[128];
  if (length >= sizeof(msg)) return;
  memcpy(msg, payload, length);
  msg[length] = '\0';

  if (strcmp(topic, TOPIC_SET_VIBRO) == 0) {
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, msg);
    if (err) {
      Serial.printf("[MQTT] JSON error: %s\n", err.c_str());
      return;
    }
    bool changed = false;
    if (doc.containsKey("trig")) {
      uint8_t v = doc["trig"].as<uint8_t>();
      if (v < TRIG_COUNT) {
        trigIdx = v;
        tmrState = TMR_MONITOR; tmrStartMs = 0;
        for(uint8_t i=0;i<CONF_WIN;i++) confWin[i]=false; confHead=0;
        changed = true;
        Serial.printf("[MQTT] Durasi trigger diubah: %s\n", TRIG_LABEL[trigIdx]);
      }
    }
    if (doc.containsKey("mode")) {
      uint8_t v = doc["mode"].as<uint8_t>();
      if (v < VM_COUNT) {
        vibroMode = v;
        changed = true;
        Serial.printf("[MQTT] Mode getaran diubah: %s\n", VM_LABEL[vibroMode]);
      }
    }
    if (changed) {
      prefs.begin("spc", false);
      prefs.putUChar("trig", trigIdx);
      prefs.putUChar("vm",   vibroMode);
      prefs.end();
    }
  }

  if (strcmp(topic, TOPIC_SET_TOL) == 0) {
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, msg);
    if (err) {
      Serial.printf("[MQTT] JSON error: %s\n", err.c_str());
      return;
    }
    if (doc.containsKey("tol")) {
      uint8_t v = doc["tol"].as<uint8_t>();
      if (v < TOL_COUNT) {
        applyTolerance(v);
        prefs.begin("spc", false);
        prefs.putUChar("tol", tolIdx);
        prefs.end();
        Serial.printf("[MQTT] Toleransi diubah: %s (buruk>%.0f baik<%.0f)\n",
                      TOL_LABEL[tolIdx], thrBad, thrGood);
      }
    }
  }
}

void connectWiFi() {
  Serial.printf("[WiFi] Menghubungkan ke %s", cfgSsid);
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfgSsid, cfgPass);
  uint8_t n = 0;
  // Gunakan yield() agar WDT tidak ter-trigger selama menunggu koneksi
  while (WiFi.status() != WL_CONNECTED && n < 20) {
    uint32_t t = millis();
    while (millis() - t < 500) yield();   // non-blocking delay 500ms
    Serial.print("."); n++;
  }
  wifiOk = (WiFi.status() == WL_CONNECTED);
  if (wifiOk) Serial.printf("\n[WiFi] OK — %s\n", WiFi.localIP().toString().c_str());
  else        Serial.println("\n[WiFi] GAGAL — mode offline");
}

void disconnectWiFi() {
  mqtt.disconnect();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  wifiOk = false;
  mqttOk = false;
  Serial.println("[WiFi] Dimatikan.");
}

void tryConnectMQTT() {
  if (!wifiOk || WiFi.status() != WL_CONNECTED) return;
  if (mqtt.connected()) return;
  uint32_t now = millis();
  if (now - lastMqttRetry < MQTT_RETRY_MS) return;
  lastMqttRetry = now;
  mqtt.setServer(cfgBroker, cfgMqttPort);
  mqtt.setCallback(mqttCallback);
  mqtt.setBufferSize(512);
  Serial.printf("[MQTT] Connecting %s:%d ... ", cfgBroker, cfgMqttPort);
  mqttOk = mqtt.connect(MQTT_CLIENT_ID, cfgMqttUser, cfgMqttPass);
  if (mqttOk) {
    mqtt.subscribe(TOPIC_SET_VIBRO);
    mqtt.subscribe(TOPIC_SET_TOL);
    Serial.printf("OK — subscribe %s, %s\n", TOPIC_SET_VIBRO, TOPIC_SET_TOL);
  } else {
    Serial.println("GAGAL");
  }
}

void publishSensor(const char* id, Sensor& s, float dev, const char* status) {
  if (!mqtt.connected()) return;
  JsonDocument doc;
  doc["device_id"] = id;
  doc["pitch"]     = round(s.cfPitch * 100) / 100.0;
  doc["roll"]      = round(s.cfRoll  * 100) / 100.0;
  doc["deviation"] = round(dev * 100) / 100.0;
  doc["status"]    = status;
  doc["timer_state"] = tmrState == TMR_MONITOR  ? "MONITOR"   :
                       tmrState == TMR_ACCUM     ? "ACCUM"     :
                       tmrState == TMR_TRIGGERED ? "TRIGGERED" : "RECOVER";
  char buf[256];
  serializeJson(doc, buf);
  mqtt.publish(TOPIC_POSTURE, buf);
}

void publishHeartbeat() {
  if (!mqtt.connected()) return;
  uint32_t up = millis() / 1000;
  char buf[128];
  for (int i = 0; i < 2; i++) {
    JsonDocument doc;
    doc["device_id"] = (i == 0) ? DEVICE_THOR_ID : DEVICE_LUMB_ID;
    doc["uptime"]    = up;
    doc["wifi_rssi"] = WiFi.RSSI();
    serializeJson(doc, buf);
    mqtt.publish(TOPIC_HEARTBEAT, buf);
  }
}

void updateMQTT() {
  if (!wifiEnabled || !wifiOk) return;
  if (!mqtt.connected()) { tryConnectMQTT(); mqttOk = mqtt.connected(); }
  mqtt.loop();
  uint32_t now = millis();
  if (now - lastMqttSend >= MQTT_SEND_MS) {
    lastMqttSend = now;
    const char* st = postureIsBad ?
                     (tmrState == TMR_TRIGGERED ? "TRIGGERED" : "BURUK") : "BAIK";
    if (thor.ready) publishSensor(DEVICE_THOR_ID, thor, deviationT, st);
    if (lumb.ready) publishSensor(DEVICE_LUMB_ID, lumb, deviationL, st);
  }
  if (now - lastMqttHb >= MQTT_HB_MS) {
    lastMqttHb = now;
    publishHeartbeat();
  }
}

// ================================================================
//  BAGIAN 3 — SENSOR HELPERS
// ================================================================

bool mpuAlive(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}
bool mpuWake(uint8_t addr) {
  Wire.beginTransmission(addr);
  Wire.write(0x6B); Wire.write(0x00);
  bool ok = Wire.endTransmission() == 0;
  delay(100); return ok;
}

bool initSensor(MPU6050& mpu, uint8_t addr, Sensor& s, const char* name) {
  Serial.printf("\n[CHECK] %s @ 0x%02X\n", name, addr);
  if (!mpuAlive(addr)) { Serial.printf("  ✗ Tidak terdeteksi\n"); return false; }
  mpu.initialize();
  if (!mpuWake(addr)) { Serial.printf("  ✗ Wake gagal\n"); return false; }
  mpu.setFullScaleAccelRange(MPU6050_ACCEL_FS_2);
  mpu.setFullScaleGyroRange(MPU6050_GYRO_FS_250);
  mpu.setDLPFMode(MPU6050_DLPF_BW_20);
  int16_t ax,ay,az,gx,gy,gz;
  mpu.getMotion6(&ax,&ay,&az,&gx,&gy,&gz);
  float mag = sqrtf((float)(ax*ax+ay*ay+az*az))/ACCEL_SCALE;
  // Init CF dari accelerometer langsung (tanpa gyro bias)
  float fx=ax/ACCEL_SCALE, fy=ay/ACCEL_SCALE, fz=az/ACCEL_SCALE;
  s.cfPitch = atan2f(-fx, sqrtf(fy*fy+fz*fz))*180.0f/M_PI;
  s.cfRoll  = atan2f(fy, fz)*180.0f/M_PI;
  s.biasPitch = 0; s.biasRoll = 0;  // bias nol, tidak dikalibrasi saat boot
  Serial.printf("  ✓ Magnitude=%.3fg  %s SIAP\n", mag, name);
  s.ready = true;
  return true;
}

// Kalibrasi gyro bias — hanya bias, TIDAK mengeset baseline postur
void calibGyroBias(MPU6050& mpu, Sensor& s, const char* name) {
  if (!s.ready) return;
  Serial.printf("[GYRO BIAS] %s ...", name);
  int16_t ax,ay,az,gx,gy,gz;
  double sp=0, sr=0;
  for (int i=0; i<200; i++) {
    mpu.getMotion6(&ax,&ay,&az,&gx,&gy,&gz);
    sp += gy / GYRO_SCALE;
    sr += gx / GYRO_SCALE;
    delay(5);
  }
  s.biasPitch = sp / 200;
  s.biasRoll  = sr / 200;
  // Init CF dari accelerometer
  mpu.getMotion6(&ax,&ay,&az,&gx,&gy,&gz);
  float fx=ax/ACCEL_SCALE, fy=ay/ACCEL_SCALE, fz=az/ACCEL_SCALE;
  s.cfPitch = atan2f(-fx, sqrtf(fy*fy+fz*fz))*180.0f/M_PI;
  s.cfRoll  = atan2f(fy, fz)*180.0f/M_PI;
  Serial.printf(" OK (bias pitch=%.3f roll=%.3f)\n", s.biasPitch, s.biasRoll);
}

// ================================================================
//  BAGIAN 4 — POSTURE ENGINE
// ================================================================

void accelAngles(int16_t ax,int16_t ay,int16_t az,float& p,float& r) {
  float fx=ax/ACCEL_SCALE, fy=ay/ACCEL_SCALE, fz=az/ACCEL_SCALE;
  p = atan2f(-fx, sqrtf(fy*fy+fz*fz))*180.0f/M_PI;
  r = atan2f(fy, fz)*180.0f/M_PI;
}

void updateCF(MPU6050& mpu, Sensor& s, float dt) {
  if (!s.ready) return;
  int16_t ax,ay,az,gx,gy,gz;
  mpu.getMotion6(&ax,&ay,&az,&gx,&gy,&gz);
  float rP = gy/GYRO_SCALE - s.biasPitch;
  float rR = gx/GYRO_SCALE - s.biasRoll;
  float aP, aR;
  accelAngles(ax,ay,az,aP,aR);
  s.cfPitch = CF_ALPHA*(s.cfPitch+rP*dt) + (1-CF_ALPHA)*aP;
  s.cfRoll  = CF_ALPHA*(s.cfRoll +rR*dt) + (1-CF_ALPHA)*aR;
  s.pitch   = s.cfPitch - s.basePitch;
  s.roll    = s.cfRoll  - s.baseRoll;
}

bool checkMoving() {
  if (!thor.ready) return false;
  int16_t ax,ay,az,gx,gy,gz;
  mpu1.getMotion6(&ax,&ay,&az,&gx,&gy,&gz);
  float m = sqrtf(powf(ax/ACCEL_SCALE,2)+powf(ay/ACCEL_SCALE,2)+powf(az/ACCEL_SCALE,2));
  return (m < MOVE_LO || m > MOVE_HI);
}

float pushConf(bool bad) {
  confWin[confHead] = bad;
  confHead = (confHead+1) % CONF_WIN;
  uint8_t n=0;
  for(uint8_t i=0;i<CONF_WIN;i++) if(confWin[i]) n++;
  return (float)n / CONF_WIN;
}

void updateTimerFSM(float conf, bool moving, bool bad) {
  uint32_t now = millis();
  switch(tmrState) {

    case TMR_MONITOR:
      if (!moving && conf >= CONF_RATIO) {
        tmrState   = TMR_ACCUM;
        tmrStartMs = now;
        badStartMs = now;
      }
      break;

    case TMR_ACCUM:
      if (moving || conf < CONF_RATIO) { tmrState = TMR_MONITOR; break; }
      {
        uint32_t dur = TRIG_MS[trigIdx];
        if (dur == 0 || (now - tmrStartMs) >= dur) {
          tmrState = TMR_TRIGGERED;
          vibro.trigger(vibroMode, now - badStartMs);
        }
      }
      break;

    case TMR_TRIGGERED:
      // Selama postur buruk: update vibro (repeat terus)
      vibro.update(vibroMode, now - badStartMs);
      if (!bad) {
        // Postur sudah kembali baik → hentikan vibro, masuk recover
        vibro.stop();
        tmrState       = TMR_RECOVER;
        recoverStartMs = now;
      }
      break;

    case TMR_RECOVER:
      if (now - recoverStartMs >= RECOVER_MS) {
        tmrState = TMR_MONITOR;
        for(uint8_t i=0;i<CONF_WIN;i++) confWin[i]=false;
        confHead = 0;
        badStartMs = 0;
      }
      break;
  }
}

void updateEngine() {
  static uint32_t lastMs = 0;
  uint32_t now = millis();
  float dt = (now - lastMs) / 1000.0f;
  if (dt <= 0 || dt > 0.5f) dt = CF_DT_MS / 1000.0f;
  lastMs = now;

  updateCF(mpu1, thor, dt);
  updateCF(mpu2, lumb, dt);
  isMoving   = checkMoving();
  deviationT = thor.pitch;
  deviationL = lumb.pitch;

  static bool wasBad = false;
  float thr = wasBad ? thrGood : thrBad;
  bool nowBad = (fabsf(deviationT) > thr || fabsf(deviationL) > thr);
  wasBad      = nowBad;
  postureIsBad= nowBad;

  float conf = pushConf(nowBad && !isMoving);
  if (hasBaseline) updateTimerFSM(conf, isMoving, nowBad);
}

void applyTolerance(uint8_t idx) {
  if (idx >= TOL_COUNT) idx = 0;
  tolIdx  = idx;
  thrBad  = TOL_THR_BAD[idx];
  thrGood = TOL_THR_GOOD[idx];
}

void finishCalibration() {
  uint32_t n = max(calibSamples, (uint32_t)1);
  if (thor.ready) {
    thor.basePitch = (float)(calibSp1 / n);
    thor.baseRoll  = (float)(calibSr1 / n);
    thor.cfPitch   = thor.basePitch;
    thor.cfRoll    = thor.baseRoll;
  }
  if (lumb.ready) {
    lumb.basePitch = (float)(calibSp2 / n);
    lumb.baseRoll  = (float)(calibSr2 / n);
    lumb.cfPitch   = lumb.basePitch;
    lumb.cfRoll    = lumb.baseRoll;
  }
  hasBaseline = thor.ready || lumb.ready;

  tmrState = TMR_MONITOR; tmrStartMs = 0; badStartMs = 0;
  for (uint8_t i = 0; i < CONF_WIN; i++) confWin[i] = false;
  confHead = 0;

  prefs.begin("spc", false);
  if (thor.ready) {
    prefs.putFloat("tp", thor.basePitch);
    prefs.putFloat("tr", thor.baseRoll);
  }
  if (lumb.ready) {
    prefs.putFloat("lp", lumb.basePitch);
    prefs.putFloat("lr", lumb.baseRoll);
  }
  prefs.putBool("calib", hasBaseline);
  prefs.end();

  Serial.printf("[CALIB] Selesai. Thor:%.2f Lumb:%.2f\n", thor.basePitch, lumb.basePitch);
}

void beginCalibration(uint32_t durationMs, bool autoMode) {
  calibTargetMs   = durationMs;
  calibStartMs    = millis();
  calibSamples    = 0;
  calibSp1 = calibSr1 = calibSp2 = calibSr2 = 0;
  calibActive     = true;
  calibWasAuto    = autoMode;
  calibReturnIdle = autoMode;
  appState        = APP_CALIB_RUN;
  Serial.printf("[CALIB] Mulai %u detik%s\n", durationMs / 1000, autoMode ? " (otomatis)" : "");
}

void tickCalibration() {
  if (!calibActive) return;

  int16_t ax, ay, az, gx, gy, gz;
  float p, r;
  if (thor.ready) {
    mpu1.getMotion6(&ax, &ay, &az, &gx, &gy, &gz);
    accelAngles(ax, ay, az, p, r);
    calibSp1 += p; calibSr1 += r;
  }
  if (lumb.ready) {
    mpu2.getMotion6(&ax, &ay, &az, &gx, &gy, &gz);
    accelAngles(ax, ay, az, p, r);
    calibSp2 += p; calibSr2 += r;
  }
  calibSamples++;

  if (millis() - calibStartMs >= calibTargetMs) {
    calibActive = false;
    finishCalibration();
    appState = APP_CALIB_DONE;
    if (calibReturnIdle) calibDoneAutoMs = millis();
  }
}

void startAutoCalibration(const char* sensorName) {
  Serial.printf("[SENSOR] %s — kalibrasi otomatis 20 detik\n", sensorName);
  if (appState == APP_IDLE) {
    roboEyes.setAutoblinker(OFF, 0, 0);
    roboEyes.setIdleMode(OFF, 0, 0);
  }
  beginCalibration(AUTO_CALIB_MS, true);
}

bool tryAttachSensor(MPU6050& mpu, uint8_t addr, Sensor& s, const char* name) {
  if (s.ready || !mpuAlive(addr)) return false;
  Wire.setClock(100000);
  bool ok = initSensor(mpu, addr, s, name);
  if (ok) calibGyroBias(mpu, s, name);
  Wire.setClock(400000);
  if (ok) startAutoCalibration(name);
  return ok;
}

void pollSensors() {
  static uint32_t lastPoll = 0;
  uint32_t now = millis();
  if (now - lastPoll < SENSOR_POLL_MS) return;
  lastPoll = now;
  tryAttachSensor(mpu1, MPU1_ADDR, thor, "MPU1 Thoracic");
  tryAttachSensor(mpu2, MPU2_ADDR, lumb, "MPU2 Lumbar");
}

// ================================================================
//  BAGIAN 5 — TAP SENSOR
// ================================================================

bool     tapDown    = false;
uint32_t tapDownMs  = 0;
bool     tapLongSent= false;

TapEvent readTap() {
  bool raw = (digitalRead(PIN_TOUCH) == LOW);
  if (raw && !tapDown) {
    if (millis() - tapDownMs < TAP_DEBOUNCE_MS) return TAP_NONE;
    tapDown = true; tapDownMs = millis(); tapLongSent = false;
  }
  if (tapDown && !tapLongSent && millis()-tapDownMs >= TAP_LONG_MS) {
    tapLongSent = true; return TAP_LONG;
  }
  if (!raw && tapDown) {
    tapDown = false;
    if (!tapLongSent && millis()-tapDownMs >= TAP_DEBOUNCE_MS) return TAP_SHORT;
  }
  return TAP_NONE;
}

float holdProgress() {
  if (!tapDown) return 0.0f;
  return min(1.0f, (float)(millis()-tapDownMs) / TAP_LONG_MS);
}

// ================================================================
//  BAGIAN 6 — OLED HELPERS
// ================================================================

void oledHeader(const char* title) {
  display.fillRect(0, 0, SCREEN_W, 11, SSD1306_WHITE);
  display.setTextColor(SSD1306_BLACK); display.setTextSize(1);
  int16_t tx = max(0, (int)((SCREEN_W - (int)strlen(title)*6) / 2));
  display.setCursor(tx, 2); display.print(title);
  display.setTextColor(SSD1306_WHITE);
}

void oledProgressBar(int x, int y, int w, int h, float p) {
  display.drawRect(x, y, w, h, SSD1306_WHITE);
  int f = (int)((w-2) * constrain(p, 0, 1));
  if (f > 0) display.fillRect(x+1, y+1, f, h-2, SSD1306_WHITE);
}

void oledHoldBar() {
  float hp = holdProgress();
  if (hp < 0.02f) return;
  oledProgressBar(SCREEN_W-32, SCREEN_H-7, 30, 6, hp);
}

void oledMenuItem(int idx, int cursor, const char* label, int y, int rowH=12) {
  if (idx == cursor) {
    display.fillRect(0, y-1, SCREEN_W, rowH, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK);
    display.setCursor(4,  y+1); display.print(">");
    display.setCursor(14, y+1); display.print(label);
    display.setTextColor(SSD1306_WHITE);
  } else {
    display.setCursor(14, y+1); display.print(label);
  }
}

// ================================================================
//  BAGIAN 7 — DRAW FUNCTIONS
// ================================================================

// ── IDLE — RoboEyes ──────────────────────────────────────────────
void drawIdle() {
  bool triggered = (tmrState == TMR_TRIGGERED);

  if (triggered) {
    roboEyes.setMood(ANGRY);
    roboEyes.setHFlicker(ON, 3);
  } else if (postureIsBad && hasBaseline) {
    roboEyes.setMood(TIRED);
    roboEyes.setHFlicker(OFF, 0);
  } else {
    roboEyes.setMood(HAPPY);
    roboEyes.setHFlicker(OFF, 0);
  }

  // RoboEyes menangani clearDisplay + display.display() sendiri
  // Tidak ada elemen tambahan (loading bar, progress, teks) di homescreen
  roboEyes.update();
}

// ── MENU UTAMA (scrollable) ───────────────────────────────────────
void drawMenu() {
  display.clearDisplay(); oledHeader("MENU");

  // Scroll agar item aktif selalu terlihat
  if (menuIdx < menuScrollOffset) menuScrollOffset = menuIdx;
  if (menuIdx >= menuScrollOffset + MENU_VISIBLE) menuScrollOffset = menuIdx - MENU_VISIBLE + 1;

  int rowH = 12;
  for (int i = 0; i < MENU_VISIBLE; i++) {
    int item = menuScrollOffset + i;
    if (item >= MENU_COUNT) break;
    int y = 13 + i * rowH;
    oledMenuItem(item, menuIdx, MENU_ITEMS[item], y, rowH);
  }

  // Indikator scroll: panah atas/bawah
  display.setTextSize(1);
  if (menuScrollOffset > 0)
    display.setCursor(120, 13), display.print("^");
  if (menuScrollOffset + MENU_VISIBLE < MENU_COUNT)
    display.setCursor(120, 13 + (MENU_VISIBLE-1)*rowH), display.print("v");

  // Progress bar hold (hanya di menu)
  float hp = holdProgress();
  if (hp > 0.02f) {
    oledProgressBar(0, 57, SCREEN_W, 6, hp);
  } else {
    display.setCursor(0, 57); display.print("tap:geser  tahan:pilih");
  }
  display.display();
}

// ── KALIBRASI: pilih durasi (scrollable) ─────────────────────────
void drawCalibDur() {
  display.clearDisplay(); oledHeader("DURASI KALIBRASI");
  int total = CALIB_COUNT + 1; // +1 untuk Kembali
  int rowH  = 14;

  if (subMenuIdx < subMenuScrollOffset) subMenuScrollOffset = subMenuIdx;
  if (subMenuIdx >= subMenuScrollOffset + MENU_VISIBLE) subMenuScrollOffset = subMenuIdx - MENU_VISIBLE + 1;

  for (int i = 0; i < MENU_VISIBLE; i++) {
    int item = subMenuScrollOffset + i;
    if (item >= total) break;
    int y = 13 + i * rowH;
    if (item < CALIB_COUNT)
      oledMenuItem(item, subMenuIdx, CALIB_LABEL[item], y, rowH);
    else
      oledMenuItem(item, subMenuIdx, "< Kembali", y, rowH);
  }
  if (subMenuScrollOffset > 0) display.setCursor(120, 13), display.print("^");
  if (subMenuScrollOffset + MENU_VISIBLE < total) display.setCursor(120, 13+(MENU_VISIBLE-1)*rowH), display.print("v");

  float hp = holdProgress();
  if (hp > 0.02f) {
    oledProgressBar(0, 57, SCREEN_W, 6, hp);
  } else {
    display.setCursor(0, 57); display.print("tap:ganti  tahan:pilih");
  }
  display.display();
}

// ── KALIBRASI: sedang berjalan ────────────────────────────────────
void drawCalibRun() {
  display.clearDisplay();
  oledHeader(calibWasAuto ? "KALIBRASI AUTO" : "KALIBRASI");
  uint32_t elap = millis() - calibStartMs;
  float    prog = min(1.0f, (float)elap / calibTargetMs);
  uint32_t sisa = (calibTargetMs > elap) ? (calibTargetMs - elap) / 1000 : 0;
  display.setTextSize(1);
  display.setCursor(8, 14); display.print("Duduk/berdiri tegak");
  display.setCursor(8, 25); display.print("jangan bergerak...");
  oledProgressBar(4, 38, SCREEN_W-8, 12, prog);
  display.setCursor(50, 54); display.printf("%u detik", sisa);
  display.display();
}

// ── KALIBRASI: selesai ────────────────────────────────────────────
void drawCalibDone() {
  display.clearDisplay(); oledHeader("KALIBRASI");
  display.setTextSize(1);
  display.setCursor(30, 16); display.print("Selesai!");
  if (calibWasAuto) {
    display.setCursor(20, 26); display.print("(otomatis)");
  }
  display.setCursor(4,  36); display.printf("Thor: %+.1f", thor.basePitch);
  display.setCursor(4,  46); display.printf("Lumb: %+.1f", lumb.basePitch);
  if (calibReturnIdle) {
    display.setCursor(8, 56);
    display.print("Kembali ke layar...");
  } else {
    display.setCursor(12, 56);
    display.print("Tahan = Kembali Menu");
  }
  display.display();
}

// ── TOLERANSI SUDUT (Cobb) ────────────────────────────────────────
void drawTolMenu() {
  display.clearDisplay(); oledHeader("TOLERANSI SUDUT");
  int total = TOL_COUNT + 1;
  int rowH  = 12;

  if (tolMenuCursor < tolScrollOffset) tolScrollOffset = tolMenuCursor;
  if (tolMenuCursor >= tolScrollOffset + MENU_VISIBLE)
    tolScrollOffset = tolMenuCursor - MENU_VISIBLE + 1;

  for (int i = 0; i < MENU_VISIBLE; i++) {
    int item = tolScrollOffset + i;
    if (item >= total) break;
    int y = 13 + i * rowH;
    if (item < TOL_COUNT) {
      char label[24];
      if (item == (int)tolIdx)
        snprintf(label, 24, "%-12s *", TOL_LABEL[item]);
      else
        snprintf(label, 24, "%s", TOL_LABEL[item]);
      oledMenuItem(item, tolMenuCursor, label, y, rowH);
    } else {
      oledMenuItem(item, tolMenuCursor, "< Kembali", y, rowH);
    }
  }

  display.setTextSize(1);
  display.setCursor(2, 52);
  display.printf("Aktif: %s", TOL_HINT[tolIdx]);

  float hp = holdProgress();
  if (hp > 0.02f) oledProgressBar(0, 57, SCREEN_W, 6, hp);
  else { display.setCursor(0, 57); display.print("tap:ganti  tahan:pilih"); }
  display.display();
}

// ── SETELAN GETAR (scrollable) ────────────────────────────────────
void drawVibroMenu() {
  display.clearDisplay();

  if (inTrigSelect) {
    oledHeader("DURASI TRIGGER");
    int total = TRIG_COUNT + 1;
    int rowH  = 12;
    if (trigMenuCursor < trigScrollOffset) trigScrollOffset = trigMenuCursor;
    if (trigMenuCursor >= trigScrollOffset + MENU_VISIBLE) trigScrollOffset = trigMenuCursor - MENU_VISIBLE + 1;
    for (int i = 0; i < MENU_VISIBLE; i++) {
      int item = trigScrollOffset + i;
      if (item >= total) break;
      char label[24];
      if (item < TRIG_COUNT) {
        if (item == (int)trigIdx) snprintf(label, 24, "%-10s *", TRIG_LABEL[item]);
        else                      snprintf(label, 24, "%s",       TRIG_LABEL[item]);
        oledMenuItem(item, trigMenuCursor, label, 13+i*rowH, rowH);
      } else {
        oledMenuItem(item, trigMenuCursor, "< Kembali", 13+i*rowH, rowH);
      }
    }
    if (trigScrollOffset > 0) display.setCursor(120, 13), display.print("^");
    if (trigScrollOffset + MENU_VISIBLE < total) display.setCursor(120, 13+(MENU_VISIBLE-1)*rowH), display.print("v");

    float hp = holdProgress();
    if (hp > 0.02f) oledProgressBar(0, 57, SCREEN_W, 6, hp);
    else { display.setCursor(0, 57); display.print("tap:ganti  tahan:pilih"); }
    display.display(); return;
  }

  if (inVmSelect) {
    oledHeader("MODE GETARAN");
    int total = VM_COUNT + 1;
    int rowH  = 12;
    if (vmMenuCursor < vmScrollOffset) vmScrollOffset = vmMenuCursor;
    if (vmMenuCursor >= vmScrollOffset + MENU_VISIBLE) vmScrollOffset = vmMenuCursor - MENU_VISIBLE + 1;
    for (int i = 0; i < MENU_VISIBLE; i++) {
      int item = vmScrollOffset + i;
      if (item >= total) break;
      char label[24];
      if (item < VM_COUNT) {
        if (item == (int)vibroMode) snprintf(label, 24, "%-12s *", VM_LABEL[item]);
        else                        snprintf(label, 24, "%s",       VM_LABEL[item]);
        oledMenuItem(item, vmMenuCursor, label, 13+i*rowH, rowH);
      } else {
        oledMenuItem(item, vmMenuCursor, "< Kembali", 13+i*rowH, rowH);
      }
    }
    if (vmScrollOffset > 0) display.setCursor(120, 13), display.print("^");
    if (vmScrollOffset + MENU_VISIBLE < total) display.setCursor(120, 13+(MENU_VISIBLE-1)*rowH), display.print("v");

    float hp = holdProgress();
    if (hp > 0.02f) oledProgressBar(0, 57, SCREEN_W, 6, hp);
    else { display.setCursor(0, 57); display.print("tap:ganti  tahan:pilih"); }
    display.display(); return;
  }

  oledHeader("SETELAN GETAR");
  int total = VIBRO_MENU_COUNT;
  int rowH  = 13;
  if (vibroMenuIdx < vibroScrollOffset) vibroScrollOffset = vibroMenuIdx;
  if (vibroMenuIdx >= vibroScrollOffset + MENU_VISIBLE) vibroScrollOffset = vibroMenuIdx - MENU_VISIBLE + 1;
  char trigLine[32]; snprintf(trigLine, 32, "Durasi: %s", TRIG_LABEL[trigIdx]);
  char vmLine[32];   snprintf(vmLine,   32, "Mode: %s",   VM_LABEL[vibroMode]);
  const char* vibroItems[] = { trigLine, vmLine, "< Kembali" };
  for (int i = 0; i < MENU_VISIBLE; i++) {
    int item = vibroScrollOffset + i;
    if (item >= total) break;
    oledMenuItem(item, vibroMenuIdx, vibroItems[item], 13+i*rowH, rowH);
  }

  float hp = holdProgress();
  if (hp > 0.02f) oledProgressBar(0, 57, SCREEN_W, 6, hp);
  else { display.setCursor(0, 57); display.print("tap:geser  tahan:pilih"); }
  display.display();
}

// ── SETELAN WIFI ──────────────────────────────────────────────────
void drawWifiMenu() {
  display.clearDisplay(); oledHeader("SETELAN WIFI");

  char toggleLabel[20];
  snprintf(toggleLabel, 20, "WiFi: %s", wifiEnabled ? "ON " : "OFF");
  oledMenuItem(0, wifiMenuIdx, toggleLabel, 13, 12);
  oledMenuItem(1, wifiMenuIdx, "< Kembali",  26, 12);

  display.setTextSize(1);
  if (wifiEnabled && wifiOk) {
    display.setCursor(2, 40);
    char ip[20]; WiFi.localIP().toString().toCharArray(ip, 20);
    display.printf("IP: %s", ip);
  } else if (wifiEnabled && !wifiOk) {
    display.setCursor(2, 40); display.print("Menghubungkan...");
  } else {
    display.setCursor(2, 40); display.print("WiFi dimatikan");
    display.setCursor(2, 50); display.printf("SSID: %.16s", cfgSsid);
  }

  float hp = holdProgress();
  if (hp > 0.02f) oledProgressBar(0, 57, SCREEN_W, 6, hp);
  else { display.setCursor(0, 57); display.print("tap:geser  tahan:pilih"); }
  display.display();
}

// ================================================================
//  BAGIAN 8 — APP STATE MACHINE
// ================================================================

void handleTap(TapEvent evt) {
  if (evt == TAP_NONE) return;
  uint32_t now = millis();

  switch(appState) {

    // ── IDLE ────────────────────────────────────────────────────
    case APP_IDLE:
      if (evt == TAP_LONG) {
        roboEyes.setAutoblinker(OFF, 0, 0);
        roboEyes.setIdleMode(OFF, 0, 0);
        appState = APP_MENU;
        menuIdx  = 0;
      }
      break;

    // ── MENU UTAMA ───────────────────────────────────────────────
    case APP_MENU:
      if (evt == TAP_SHORT) menuIdx = (menuIdx + 1) % MENU_COUNT;
      if (evt == TAP_LONG) {
        if      (menuIdx == 0) { appState = APP_CALIB_DUR;   subMenuIdx = 0; }
        else if (menuIdx == 1) { appState = APP_VIBRO_MENU;  vibroMenuIdx = 0; inTrigSelect = false; inVmSelect = false; }
        else if (menuIdx == 2) { appState = APP_TOL_MENU;    tolMenuCursor = tolIdx; }
        else if (menuIdx == 3) { appState = APP_WIFI_MENU;   wifiMenuIdx = 0; }
        else {
          // < Kembali → IDLE
          roboEyes.setAutoblinker(ON, 3, 2);
          roboEyes.setIdleMode(ON, 2, 2);
          appState = APP_IDLE;
        }
      }
      break;

    // ── KALIBRASI: pilih durasi ──────────────────────────────────
    case APP_CALIB_DUR:
      if (evt == TAP_SHORT) subMenuIdx = (subMenuIdx + 1) % (CALIB_COUNT + 1);
      if (evt == TAP_LONG) {
        if (subMenuIdx == CALIB_COUNT) {
          // < Kembali
          appState = APP_MENU; menuIdx = 0; break;
        }
        calibDurIdx = subMenuIdx;
        calibReturnIdle = false;
        calibWasAuto    = false;
        beginCalibration(CALIB_MS[calibDurIdx], false);
      }
      break;

    // ── KALIBRASI: selesai ───────────────────────────────────────
    case APP_CALIB_DONE:
      if (evt == TAP_LONG && !calibReturnIdle) {
        appState = APP_MENU; menuIdx = 0;
        calibReturnIdle = false;
      }
      break;

    // ── TOLERANSI SUDUT ──────────────────────────────────────────
    case APP_TOL_MENU:
      if (evt == TAP_SHORT) tolMenuCursor = (tolMenuCursor + 1) % (TOL_COUNT + 1);
      if (evt == TAP_LONG) {
        if (tolMenuCursor == TOL_COUNT) {
          appState = APP_MENU; menuIdx = 2;
        } else {
          applyTolerance((uint8_t)tolMenuCursor);
          prefs.begin("spc", false);
          prefs.putUChar("tol", tolIdx);
          prefs.end();
        }
      }
      break;

    // ── SETELAN GETAR ────────────────────────────────────────────
    case APP_VIBRO_MENU:
      if (inTrigSelect) {
        if (evt == TAP_SHORT) trigMenuCursor = (trigMenuCursor + 1) % (TRIG_COUNT + 1);
        if (evt == TAP_LONG) {
          if (trigMenuCursor == TRIG_COUNT) {
            inTrigSelect = false;
          } else {
            trigIdx = (uint8_t)trigMenuCursor;
            tmrState = TMR_MONITOR; tmrStartMs = 0;
            for(uint8_t i=0;i<CONF_WIN;i++) confWin[i]=false; confHead=0;
            prefs.begin("spc", false); prefs.putUChar("trig", trigIdx); prefs.end();
            inTrigSelect = false;
          }
        }
        break;
      }
      if (inVmSelect) {
        if (evt == TAP_SHORT) vmMenuCursor = (vmMenuCursor + 1) % (VM_COUNT + 1);
        if (evt == TAP_LONG) {
          if (vmMenuCursor == VM_COUNT) {
            inVmSelect = false;
          } else {
            vibroMode = (uint8_t)vmMenuCursor;
            prefs.begin("spc", false); prefs.putUChar("vm", vibroMode); prefs.end();
            inVmSelect = false;
          }
        }
        break;
      }
      if (evt == TAP_SHORT) vibroMenuIdx = (vibroMenuIdx + 1) % VIBRO_MENU_COUNT;
      if (evt == TAP_LONG) {
        if      (vibroMenuIdx == 0) { inTrigSelect = true; trigMenuCursor = trigIdx; }
        else if (vibroMenuIdx == 1) { inVmSelect   = true; vmMenuCursor   = vibroMode; }
        else                        { appState = APP_MENU; menuIdx = 1; }
      }
      break;

    // ── SETELAN WIFI (menuIdx 3 di menu utama) ───────────────────
    case APP_WIFI_MENU:
      if (evt == TAP_SHORT) wifiMenuIdx = (wifiMenuIdx + 1) % WIFI_MENU_COUNT;
      if (evt == TAP_LONG) {
        if (wifiMenuIdx == 0) {
          // Toggle WiFi
          wifiEnabled = !wifiEnabled;
          if (wifiEnabled) {
            display.clearDisplay(); oledHeader("SETELAN WIFI");
            display.setCursor(8, 28); display.print("Menghubungkan WiFi...");
            display.display();
            connectWiFi();
            if (wifiOk) {
              tryConnectMQTT();
            }
          } else {
            disconnectWiFi();
          }
          prefs.begin("spc", false); prefs.putBool("wifi", wifiEnabled); prefs.end();
        } else {
          appState = APP_MENU; menuIdx = 3;
        }
      }
      break;

    default: break;
  }
}

// ================================================================
//  BAGIAN 9 — SETUP
// ================================================================

// Forward declaration
void printConfig();

void setup() {
  Serial.begin(115200); delay(800);
  Serial.println("\n╔══════════════════════════════════════════╗");
  Serial.println("║   Smart Posture Corrector v6.5           ║");
  Serial.println("╚══════════════════════════════════════════╝\n");

  pinMode(PIN_VIBRO,  OUTPUT); digitalWrite(PIN_VIBRO, LOW);
  pinMode(PIN_TOUCH,  INPUT_PULLUP);

  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(400000);

  // ── OLED & RoboEyes ──────────────────────────────────────────
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    Serial.println("[ERROR] OLED gagal!"); while(1) delay(1000);
  }
  display.clearDisplay(); display.setTextColor(SSD1306_WHITE); display.setTextSize(1);
  display.setCursor(14, 20); display.print("Smart Posture v6.5");
  display.setCursor(22, 32); display.print("Inisialisasi...");
  display.display();

  roboEyes.begin(SCREEN_W, SCREEN_H, 60);
  roboEyes.setAutoblinker(ON, 3, 2);
  roboEyes.setIdleMode(ON, 2, 2);
  roboEyes.setCuriosity(ON);
  roboEyes.setMood(HAPPY);

  // ── Sensor init (tanpa gyro bias) ────────────────────────────
  Wire.setClock(100000);
  bool ok1 = initSensor(mpu1, MPU1_ADDR, thor, "MPU1 Thoracic");
  bool ok2 = initSensor(mpu2, MPU2_ADDR, lumb, "MPU2 Lumbar");
  Serial.printf("\n  MPU1: %s  MPU2: %s\n",
                ok1?"SIAP":"GAGAL", ok2?"SIAP":"GAGAL");

  if (!ok1 && !ok2) {
    display.clearDisplay();
    display.setCursor(10, 10); display.print("SENSOR ERROR");
    display.setCursor(4,  24); display.print("Cek wiring SDA/SCL");
    display.display(); while(1) delay(1000);
  }
  Wire.setClock(400000);

  // ── Load NVS ──────────────────────────────────────────────────
  prefs.begin("spc", true);
  trigIdx     = prefs.getUChar("trig", 1);
  vibroMode   = prefs.getUChar("vm",   VM_BEEP_BEEP);
  applyTolerance(prefs.getUChar("tol", 0));
  wifiEnabled = prefs.getBool("wifi",  false);
  // Konfigurasi WiFi/MQTT tidak lagi disimpan/dibaca dari NVS
  // Ubah langsung di bagian KONFIGURASI DEFAULT, lalu flash ulang

  if (prefs.getBool("calib", false)) {
    thor.basePitch = prefs.getFloat("tp", 0);
    thor.baseRoll  = prefs.getFloat("tr", 0);
    lumb.basePitch = prefs.getFloat("lp", 0);
    lumb.baseRoll  = prefs.getFloat("lr", 0);
    thor.cfPitch   = thor.basePitch; thor.cfRoll = thor.baseRoll;
    lumb.cfPitch   = lumb.basePitch; lumb.cfRoll = lumb.baseRoll;
    hasBaseline    = true;
    Serial.printf("[NVS] Baseline: Thor=%.2f Lumb=%.2f Trig=%s VM=%s Tol=%s\n",
                  thor.basePitch, lumb.basePitch, TRIG_LABEL[trigIdx], VM_LABEL[vibroMode],
                  TOL_LABEL[tolIdx]);
  } else {
    Serial.println("[NVS] Belum ada baseline — perlu kalibrasi dari menu");
  }
  prefs.end();

  Serial.printf("[CFG] SSID=%s  Broker=%s:%d  User=%s\n",
                cfgSsid, cfgBroker, cfgMqttPort, cfgMqttUser);

  // ── WiFi TIDAK diinit saat boot — hanya jika diperlukan ──────
  // WiFi hanya connect saat user mengaktifkan via menu
  // (Mencegah hang/error saat boot jika SSID belum dikonfigurasi)
  wifiOk = false;
  mqttOk = false;
  wifiEnabled = false;  // selalu mulai dalam keadaan OFF

  // ── Status boot ───────────────────────────────────────────────
  display.clearDisplay(); display.setTextSize(1);
  display.setCursor(10, 10); display.printf("MPU1 : %s  MPU2: %s", thor.ready?"OK":"ERR", lumb.ready?"OK":"ERR");
  display.setCursor(10, 20); display.print(hasBaseline ? "Baseline: ada" : "Perlu kalibrasi!");
  display.setCursor(10, 30); display.print("WiFi : OFF (dari menu)");
  display.setCursor(10, 40); display.printf("SSID : %.18s", cfgSsid);
  display.display(); delay(2000);

  // Belum ada baseline + sensor terdeteksi → kalibrasi otomatis 20 detik
  if (!hasBaseline && (thor.ready || lumb.ready)) {
    display.clearDisplay(); oledHeader("KALIBRASI AUTO");
    display.setCursor(4, 22); display.print("Sensor siap");
    display.setCursor(4, 34); display.print("Kalibrasi 20 detik...");
    display.display();
    delay(800);
    startAutoCalibration("Baseline baru");
  }

  Serial.println("[READY] Sistem siap.\n");
  printConfig();   // tampilkan config lengkap saat Serial Monitor dibuka
  if (!calibActive) appState = APP_IDLE;
}

// ================================================================
//  BAGIAN 10 — PRINT CONFIG & LOOP
// ================================================================

// Cetak konfigurasi lengkap ke Serial
void printConfig() {
  Serial.println(F("\n┌─────────────────────────────────────────┐"));
  Serial.println(F("│         KONFIGURASI SAAT INI            │"));
  Serial.println(F("├─────────────────────────────────────────┤"));
  Serial.printf( "│  WiFi SSID     : %-22s │\n", cfgSsid);
  Serial.printf( "│  WiFi Password : %-22s │\n", cfgPass);
  Serial.printf( "│  MQTT Broker   : %-22s │\n", cfgBroker);
  Serial.printf( "│  MQTT Port     : %-22d │\n", cfgMqttPort);
  Serial.printf( "│  MQTT User     : %-22s │\n", cfgMqttUser);
  Serial.printf( "│  MQTT Password : %-22s │\n", cfgMqttPass);
  Serial.printf( "│  Durasi Trigger: %-22s │\n", TRIG_LABEL[trigIdx]);
  Serial.printf( "│  Mode Getaran  : %-22s │\n", VM_LABEL[vibroMode]);
  Serial.printf( "│  Toleransi     : %-22s │\n", TOL_LABEL[tolIdx]);
  Serial.printf( "│  Ambang buruk  : %.0f / baik %.0f derajat      │\n", thrBad, thrGood);
  Serial.printf( "│  WiFi Status   : %-22s │\n", wifiEnabled ? (wifiOk?"ON / Terhubung":"ON / Gagal") : "OFF");
  Serial.println(F("├─────────────────────────────────────────┤"));
  Serial.println(F("│  PERINTAH YANG TERSEDIA:                │"));
  Serial.println(F("│  show config  — tampilkan config ini    │"));
  Serial.println(F("│                                         │"));
  Serial.println(F("│  Untuk mengubah SSID/pass/broker/port   │"));
  Serial.println(F("│  edit bagian KONFIGURASI DEFAULT di     │"));
  Serial.println(F("│  source code, lalu flash ulang.         │"));
  Serial.println(F("└─────────────────────────────────────────┘\n"));
}

void loop() {
  uint32_t now = millis();

  // Baca perintah dari Serial Monitor (hanya show config)
  if (Serial.available()) {
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line == "show config") {
      printConfig();
    } else if (line.length() > 0) {
      Serial.printf("[CFG] Perintah tidak dikenal: \"%s\"\n", line.c_str());
      Serial.println("[CFG] Ketik: show config  — tampilkan konfigurasi");
    }
  }

  // 0. Deteksi sensor baru
  pollSensors();

  // Kembali ke IDLE setelah kalibrasi otomatis
  if (appState == APP_CALIB_DONE && calibReturnIdle && calibDoneAutoMs > 0
      && now - calibDoneAutoMs >= 2500) {
    roboEyes.setAutoblinker(ON, 3, 2);
    roboEyes.setIdleMode(ON, 2, 2);
    appState = APP_IDLE;
    calibReturnIdle = false;
    calibDoneAutoMs = 0;
  }

  // 1. Sensor loop (~10 ms): kalibrasi + posture engine
  static uint32_t lastSensor = 0;
  if (now - lastSensor >= SENSOR_MS) {
    lastSensor = now;
    if (calibActive) tickCalibration();
    else           updateEngine();
  }

  // 2. Touch input
  handleTap(readTap());

  // 3. MQTT
  updateMQTT();

  // 4. OLED
  static uint32_t lastOled = 0;
  if (now - lastOled >= OLED_MS) {
    lastOled = now;
    switch(appState) {
      case APP_IDLE:       drawIdle();      break;
      case APP_MENU:       drawMenu();      break;
      case APP_CALIB_DUR:  drawCalibDur();  break;
      case APP_CALIB_RUN:  drawCalibRun();  break;
      case APP_CALIB_DONE: drawCalibDone(); break;
      case APP_VIBRO_MENU: drawVibroMenu(); break;
      case APP_TOL_MENU:   drawTolMenu();   break;
      case APP_WIFI_MENU:  drawWifiMenu();  break;
    }
  }

  // 5. Serial log
  static uint32_t lastLog = 0;
  if (appState == APP_IDLE && hasBaseline && now - lastLog >= SERIAL_LOG_MS) {
    lastLog = now;
    const char* ts[] = {"MONITOR","ACCUM","TRIGGERED","RECOVER"};
    Serial.printf("[LOG] T:%+.1f° L:%+.1f° | %s | %s | WiFi:%s MQTT:%s | Trig:%s VM:%s Tol:%s\n",
                  deviationT, deviationL,
                  postureIsBad ? "BURUK" : "BAIK", ts[tmrState],
                  wifiEnabled ? (wifiOk?"OK":"GAGAL") : "OFF",
                  (mqttOk && mqtt.connected()) ? "OK" : "OFF",
                  TRIG_LABEL[trigIdx], VM_LABEL[vibroMode], TOL_LABEL[tolIdx]);
  }
}
