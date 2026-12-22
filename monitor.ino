
#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <SPI.h>
#include <LoRa.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ================= WIFI HOTSPOT =================
const char* AP_SSID = "RAILWAY_MONITOR";
const char* AP_PASSWORD = "railway123";

// ================= LORA PINS =================
#define LORA_SCK   18
#define LORA_MISO  19
#define LORA_MOSI  23
#define LORA_SS     5
#define LORA_RST   14
#define LORA_DIO0  27

#define I2C_SDA 21
#define I2C_SCL 22

#define LORA_FREQ 433E6

// ================= OBJECTS =================
WebServer server(80);
Adafruit_SSD1306 display(128, 64, &Wire, -1);

// ================= NODE DATA =================
struct NodeData {
  int id = 0;
  float temperature = 0;
  float pitch = 0;
  float roll = 0;
  float vibration = 0;
  float displacement = 0;
  int alarm = 0;
  unsigned long lastReceived = 0;
  bool received = false;
};

NodeData nodes[2];

// ================= WEB DASHBOARD =================
const char webpage[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Railway Track Monitoring</title>

<style>
body {
  margin:0;
  font-family:Arial;
  background:#101827;
  color:white;
}
header {
  background:#172554;
  padding:20px;
  text-align:center;
}
.container {
  padding:15px;
  display:grid;
  grid-template-columns:repeat(auto-fit,minmax(280px,1fr));
  gap:15px;
}
.card {
  background:#1e293b;
  border-radius:12px;
  padding:18px;
  box-shadow:0 4px 10px #0005;
}
h2 {color:#38bdf8}
.value {
  font-size:22px;
  font-weight:bold;
  color:#facc15;
}
.status {
  padding:8px;
  border-radius:6px;
  text-align:center;
  font-weight:bold;
}
.normal {background:#166534}
.alert {background:#991b1b}
.offline {background:#475569}
footer {
  text-align:center;
  padding:20px;
  color:#94a3b8;
}
</style>
</head>

<body>
<header>
<h1>Railway Track Monitoring</h1>
<p>ESP32 + LoRa Wireless Monitoring</p>
</header>

<div class="container">

<div class="card">
<h2>Track Node 1</h2>
<div id="s1" class="status offline">WAITING</div>
<p>Temperature: <span id="t1" class="value">--</span> C</p>
<p>Pitch: <span id="p1" class="value">--</span> deg</p>
<p>Roll: <span id="r1" class="value">--</span> deg</p>
<p>Vibration: <span id="v1" class="value">--</span> m/s2</p>
<p>Displacement: <span id="d1" class="value">--</span> m</p>
</div>

<div class="card">
<h2>Track Node 2</h2>
<div id="s2" class="status offline">WAITING</div>
<p>Temperature: <span id="t2" class="value">--</span> C</p>
<p>Pitch: <span id="p2" class="value">--</span> deg</p>
<p>Roll: <span id="r2" class="value">--</span> deg</p>
<p>Vibration: <span id="v2" class="value">--</span> m/s2</p>
<p>Displacement: <span id="d2" class="value">--</span> m</p>
</div>

</div>

<footer>
ESP32 Railway Monitoring Coordinator
</footer>

<script>
async function updateData() {
  try {
    const response = await fetch('/data');
    const data = await response.json();

    for (let i = 1; i <= 2; i++) {
      const n = data["node" + i];

      document.getElementById("t" + i).innerText =
        n.temperature.toFixed(1);

      document.getElementById("p" + i).innerText =
        n.pitch.toFixed(1);

      document.getElementById("r" + i).innerText =
        n.roll.toFixed(1);

      document.getElementById("v" + i).innerText =
        n.vibration.toFixed(2);

      document.getElementById("d" + i).innerText =
        n.displacement.toFixed(3);

      const s = document.getElementById("s" + i);

      if (!n.online) {
        s.className = "status offline";
        s.innerText = "NODE OFFLINE";
      } else if (n.alarm) {
        s.className = "status alert";
        s.innerText = "ALERT";
      } else {
        s.className = "status normal";
        s.innerText = "NORMAL";
      }
    }
  } catch (e) {
    console.log(e);
  }
}

setInterval(updateData, 1000);
updateData();
</script>

</body>
</html>
)rawliteral";

// ================= JSON DATA =================
void handleData() {
  String json = "{";

  for (int i = 0; i < 2; i++) {
    NodeData n = nodes[i];

    bool online =
      n.received && (millis() - n.lastReceived < 5000);

    json += "\"node";
    json += String(i + 1);
    json += "\":{";

    json += "\"temperature\":";
    json += String(n.temperature, 2);

    json += ",\"pitch\":";
    json += String(n.pitch, 2);

    json += ",\"roll\":";
    json += String(n.roll, 2);

    json += ",\"vibration\":";
    json += String(n.vibration, 2);

    json += ",\"displacement\":";
    json += String(n.displacement, 3);

    json += ",\"alarm\":";
    json += String(n.alarm);

    json += ",\"online\":";
    json += online ? "true" : "false";

    json += "}";

    if (i == 0) json += ",";
  }

  json += "}";

  server.send(200, "application/json", json);
}

// ================= LORA RECEIVE =================
void receiveLoRaData() {
  int packetSize = LoRa.parsePacket();

  if (!packetSize) return;

  String data = "";

  while (LoRa.available()) {
    data += (char)LoRa.read();
  }

  Serial.print("Received: ");
  Serial.println(data);

  int id;
  float temperature;
  float pitch;
  float roll;
  float vibration;
  float displacement;
  int alarm;

  int count = sscanf(
    data.c_str(),
    "%d,%f,%f,%f,%f,%f,%d",
    &id,
    &temperature,
    &pitch,
    &roll,
    &vibration,
    &displacement,
    &alarm
  );

  if (count != 7) return;

  if (id < 1 || id > 2) return;

  NodeData &n = nodes[id - 1];

  n.id = id;
  n.temperature = temperature;
  n.pitch = pitch;
  n.roll = roll;
  n.vibration = vibration;
  n.displacement = displacement;
  n.alarm = alarm;

  n.lastReceived = millis();
  n.received = true;
}

// ================= COORDINATOR OLED =================
void updateOLED() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);

  display.println("RAILWAY COORDINATOR");

  for (int i = 0; i < 2; i++) {
    NodeData n = nodes[i];

    bool online =
      n.received && (millis() - n.lastReceived < 5000);

    display.print("N");
    display.print(i + 1);
    display.print(": ");

    if (!online) {
      display.println("OFFLINE");
      continue;
    }

    display.print(n.temperature, 1);
    display.print("C ");

    display.print(n.vibration, 1);
    display.print("m/s ");

    display.println(n.alarm ? "ALERT" : "OK");
  }

  display.println();
  display.print("WiFi: ");
  display.println(WiFi.softAPIP());

  display.display();
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  Wire.begin(I2C_SDA, I2C_SCL);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED initialization failed");
  }

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println("Railway Coordinator");
  display.display();

  // WiFi Access Point
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD);

  Serial.print("Hotspot IP: ");
  Serial.println(WiFi.softAPIP());

  // LoRa
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_SS);
  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);

  if (!LoRa.begin(LORA_FREQ)) {
    Serial.println("LoRa initialization failed!");
    while (true) delay(1000);
  }

  LoRa.setSyncWord(0x34);
  LoRa.setSpreadingFactor(7);
  LoRa.setSignalBandwidth(125E3);
  LoRa.setCodingRate4(5);
  LoRa.enableCrc();

  // Web server
  server.on("/", []() {
    server.send_P(200, "text/html", webpage);
  });

  server.on("/data", handleData);

  server.begin();

  Serial.println("Coordinator started");
}

// ================= LOOP =================
void loop() {
  receiveLoRaData();

  server.handleClient();

  static unsigned long lastOLED = 0;

  if (millis() - lastOLED >= 1000) {
    lastOLED = millis();
    updateOLED();
  }
}
