name: Build ESP32-38P Full 1MB

on:
  push:
    branches: [ "main", "master" ]
  workflow_dispatch:

jobs:
  build:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v5
      - uses: arduino/setup-arduino-cli@v2

      - name: Install ESP32 Core 3.1.1
        env:
          GH_TOKEN: ${{ github.token }}
        run: |
          rm -rf ~/.arduino15
          gh release download 3.1.1 -R espressif/arduino-esp32 -p package_esp32_index.json
          arduino-cli core update-index --additional-urls "file://$(pwd)/package_esp32_index.json"
          arduino-cli core install esp32:esp32@3.1.1 --additional-urls "file://$(pwd)/package_esp32_index.json"

      - name: Create Code & Compile Clean 1MB
        run: |
          mkdir -p /tmp/sketch ./build
          cat << 'EOF' > /tmp/sketch/sketch.ino
          #include <WiFi.h>
          #include <WebServer.h>
          #include <Update.h>
          #include <Preferences.h>
          #include <math.h>

          #define PIN_CB_XADA      32
          #define PIN_CB_NGANMAT   33
          #define PIN_CB_NGANDA    34
          #define PIN_CB_MOITRUONG 35

          #define PIN_RL_XADA      16
          #define PIN_RL_BLOCK_PWR 17
          #define PIN_RL_QUAT      21
          #define PIN_RL_DEN       22

          #define PIN_PWM_BLOCK    25
          #define PIN_HALL_QUAT    26
          #define PIN_CONGTAC_CUA  27

          #define PIN_NUT_SW1      18
          #define PIN_LED4         19
          #define PIN_LED3         23
          #define PIN_LED2         5
          #define PIN_LED1         4

          const float NGAT_MAT = {0, 6.0, 5.0, 4.0, 3.0};
          const float CHAY_MAT = {0, 8.5, 7.5, 6.5, 5.5};
          const float NGAT_DA  = {0, -16.0, -18.0, -20.0, -22.0};

          float t1 = 0, t2 = 0, t3 = 0, t4 = 0;
          int muc = 2, locPct = 0, rpm = 0;
          bool autoMode = true, xaDa = false, locOn = false, quatOn = false, cuaMo = false;
          unsigned long gioLoc = 0, lastSec = 0, startXaDa = 0, offLocTime = 0, lastHall = 0;
          volatile unsigned long xung = 0;

          WebServer server(80);
          Preferences prefs;

          void IRAM_ATTR isrHall() { xung++; }

          float docNTC(int pin, float r25) {
            long sum = 0;
            for (int i = 0; i < 20; i++) { sum += analogRead(pin); delayMicroseconds(200); }
            float adc = sum / 20.0;
            if (adc < 50 || adc > 4040) return -99.9;
            float r = 3600.0 * (adc / (4095.0 - adc));
            return (1.0 / (log(r / r25) / 3950.0 + 1.0 / 298.15)) - 273.15;
          }

          void setLedMuc() {
            digitalWrite(PIN_LED1, muc == 1 ? LOW : HIGH);
            digitalWrite(PIN_LED2, muc == 2 ? LOW : HIGH);
            digitalWrite(PIN_LED3, muc == 3 ? LOW : HIGH);
            digitalWrite(PIN_LED4, muc == 4 ? LOW : HIGH);
          }

          void setLoc(int pct) {
            locPct = pct;
            if (pct > 0) {
              if (!locOn && (millis() - offLocTime < 180000) && offLocTime != 0) return;
              locOn = true;
              digitalWrite(PIN_RL_BLOCK_PWR, LOW);
              ledcWrite(PIN_PWM_BLOCK, map(pct, 0, 100, 0, 255));
            } else {
              if (locOn) offLocTime = millis();
              locOn = false;
              ledcWrite(PIN_PWM_BLOCK, 0);
              digitalWrite(PIN_RL_BLOCK_PWR, HIGH);
            }
          }

          void setQuat(bool on) {
            quatOn = on;
            digitalWrite(PIN_RL_QUAT, on ? LOW : HIGH);
          }

          const char HTML[] PROGMEM = R"rawliteral(
          <!DOCTYPE html><html><head><meta charset="UTF-8"><meta name="viewport" content="width=device-width,initial-scale=1">
          <style>body{font-family:sans-serif;background:#0f172a;color:#fff;padding:12px}.c{background:#1e293b;padding:12px;border-radius:10px;margin-bottom:10px}.g{display:grid;grid-template-columns:1fr 1fr;gap:8px}.b{background:#334155;padding:8px;border-radius:8px;text-align:center}.v{font-size:20px;font-weight:bold;color:#38bdf8}button{width:100%;padding:12px;border:0;border-radius:8px;font-size:15px;font-weight:bold;color:#fff;background:#0284c7;margin-top:8px}</style></head><body>
          <h3 style="text-align:center">TỦ LẠNH TOSHIBA ESP32</h3>
          <div class="c g"><div class="b">Ngăn Mát<div class="v" id="t2">--</div></div><div class="b">Ngăn Đá<div class="v" id="t3">--</div></div><div class="b">Xả Đá<div class="v" id="t1">--</div></div><div class="b">Môi Trường<div class="v" id="t4">--</div></div></div>
          <div class="c">Chế độ: <b id="st">--</b> | Mức: <b id="m">--</b><br>Cửa: <b id="cua">--</b> | Quạt: <b id="q">--</b> | Lốc: <b id="l">--</b></div>
          <div class="c"><button onclick="f('muc=1')">Đổi Mức Lạnh (1-4)</button><div class="g"><button style="background:#d97706" onclick="f('xd=1')">Xả Đá Ngay</button><button style="background:#16a34a" onclick="f('au=1')">Tự Động</button></div><div class="g"><button onclick="f('fan=1')">Test Bật Quạt</button><button style="background:#dc2626" onclick="f('fan=0')">Test Tắt Quạt</button></div><button style="background:#475569" onclick="location.href='/update'">Nạp OTA Wi-Fi</button></div>
          <script>function f(q){fetch('/cmd?'+q).then(ld)}function ld(){fetch('/data').then(r=>r.json()).then(d=>{t1.innerText=d.t1+'°C';t2.innerText=d.t2+'°C';t3.innerText=d.t3+'°C';t4.innerText=d.t4+'°C';st.innerText=d.xd?'XẢ ĐÁ':(d.au?'TỰ ĐỘNG':'TEST');m.innerText='Mức '+d.m;cua.innerText=d.c?'MỞ':'ĐÓNG';q.innerText=d.f?('CHẠY '+d.rpm+'RPM'):'DỪNG';l.innerText=d.l+'%'})}setInterval(ld,1000);ld()</script></body></html>
          )rawliteral";

          void setup() {
            prefs.begin("tsh", false);
            muc = prefs.getInt("m", 2);
            if (muc < 1 || muc > 4) muc = 2;

            pinMode(PIN_RL_XADA, OUTPUT); digitalWrite(PIN_RL_XADA, HIGH);
            pinMode(PIN_RL_BLOCK_PWR, OUTPUT); digitalWrite(PIN_RL_BLOCK_PWR, HIGH);
            pinMode(PIN_RL_QUAT, OUTPUT); digitalWrite(PIN_RL_QUAT, HIGH);
            pinMode(PIN_RL_DEN, OUTPUT); digitalWrite(PIN_RL_DEN, HIGH);

            pinMode(PIN_NUT_SW1, INPUT_PULLUP);
            pinMode(PIN_CONGTAC_CUA, INPUT_PULLUP);
            pinMode(PIN_LED1, OUTPUT); pinMode(PIN_LED2, OUTPUT);
            pinMode(PIN_LED3, OUTPUT); pinMode(PIN_LED4, OUTPUT);
            setLedMuc();

            ledcAttach(PIN_PWM_BLOCK, 1000, 8);
            ledcWrite(PIN_PWM_BLOCK, 0);
            pinMode(PIN_HALL_QUAT, INPUT_PULLUP);
            attachInterrupt(digitalPinToInterrupt(PIN_HALL_QUAT), isrHall, FALLING);

            WiFi.mode(WIFI_AP);
            WiFi.softAP("TuLanh_Toshiba_Inverter", "88888888");

            server.on("/", []() { server.send_P(200, "text/html", HTML); });
            server.on("/data", []() {
              String j = "{\"t1\":" + String(t1,1) + ",\"t2\":" + String(t2,1) + ",\"t3\":" + String(t3,1) + ",\"t4\":" + String(t4,1) +
                         ",\"xd\":" + String(xaDa) + ",\"au\":" + String(autoMode) + ",\"m\":" + String(muc) +
                         ",\"c\":" + String(cuaMo) + ",\"f\":" + String(quatOn) + ",\"rpm\":" + String(rpm) + ",\"l\":" + String(locPct) + "}";
              server.send(200, "application/json", j);
            });
            server.on("/cmd", []() {
              if (server.hasArg("muc")) { muc = (muc % 4) + 1; prefs.putInt("m", muc); setLedMuc(); }
              if (server.hasArg("xd")) { autoMode = true; xaDa = true; startXaDa = millis(); setLoc(0); setQuat(false); digitalWrite(PIN_RL_XADA, LOW); }
              if (server.hasArg("au")) { autoMode = true; xaDa = false; digitalWrite(PIN_RL_XADA, HIGH); }
              if (server.hasArg("fan")) { autoMode = false; setQuat(server.arg("fan").toInt() == 1); }
              server.send(200, "text/plain", "OK");
            });
            server.on("/update", HTTP_GET, []() {
              server.send(200, "text/html", "<form method='POST' action='/update' enctype='multipart/form-data'><input type='file' name='u'><button>Nạp OTA</button></form>");
            });
            server.on("/update", HTTP_POST, []() {
              server.send(200, "text/plain", Update.hasError() ? "LOI" : "OK"); delay(500); ESP.restart();
            }, []() {
              HTTPUpload& u = server.upload();
              if (u.status == UPLOAD_FILE_START) Update.begin(UPDATE_SIZE_UNKNOWN);
              else if (u.status == UPLOAD_FILE_WRITE) Update.write(u.buf, u.currentSize);
              else if (u.status == UPLOAD_FILE_END) Update.end(true);
            });
            server.begin();
          }

          void loop() {
            server.handleClient();
            t1 = docNTC(PIN_CB_XADA, 5000.0);
            t2 = docNTC(PIN_CB_NGANMAT, 10000.0);
            t3 = docNTC(PIN_CB_NGANDA, 2000.0);
            t4 = docNTC(PIN_CB_MOITRUONG, 2000.0);

            static unsigned long btnT = 0;
            if (digitalRead(PIN_NUT_SW1) == LOW && millis() - btnT > 300) {
              btnT = millis(); muc = (muc % 4) + 1; prefs.putInt("m", muc); setLedMuc();
            }

            cuaMo = (digitalRead(PIN_CONGTAC_CUA) == LOW);
            digitalWrite(PIN_RL_DEN, cuaMo ? LOW : HIGH);

            if (millis() - lastHall >= 1000) { rpm = (xung * 60) / 2; xung = 0; lastHall = millis(); }

            if (autoMode) {
              if (xaDa) {
                setLoc(0); setQuat(false); digitalWrite(PIN_RL_XADA, LOW);
                if ((t1 > -50 && t1 >= 12.0) || millis() - startXaDa > 1500000) { digitalWrite(PIN_RL_XADA, HIGH); xaDa = false; gioLoc = 0; }
              } else {
                digitalWrite(PIN_RL_XADA, HIGH);
                if (locOn && millis() - lastSec >= 1000) {
                  gioLoc++; lastSec = millis();
                  if (gioLoc >= 28800 && t1 < 2.0) { xaDa = true; startXaDa = millis(); }
                }
                if (t2 > CHAY_MAT[muc] || t3 > NGAT_DA[muc] + 2.5) {
