
#include <Wire.h>
#include <SPI.h>
#include <LoRa.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_SSD1306.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <math.h>

// ================= NODE CONFIGURATION =================
#define NODE_ID 1  // Set to 1 on Node 1 and 2 on Node 2

// ================= PIN CONFIGURATION =================
#define LORA_SCK   18
#define LORA_MISO  19
#define LORA_MOSI  23
#define LORA_SS     5
#define LORA_RST   14
#define LORA_DIO0  27

#define I2C_SDA    21
#define I2C_SCL    22

#define DS18B20_PIN  4
#define RED_LED     25
#define GREEN_LED   26
#define BUZZER      15

// ================= SETTINGS =================
#define LORA_FREQ 433E6

// Adjust after observing normal track vibration
const float VIBRATION_LIMIT = 2.5;  // m/s^2
const float TILT_LIMIT = 5.0;       // degrees
const float TEMP_LIMIT = 50.0;      // Celsius

// Sensor update interval
const unsigned long SAMPLE_INTERVAL = 100;
const unsigned long SEND_INTERVAL = 1000;

// ================= OBJECTS =================
Adafruit_MPU6050 mpu;
Adafruit_SSD1306 display(128, 64, &Wire, -1);

OneWire oneWire(DS18B20_PIN);
DallasTemperature temperatureSensor(&oneWire);

// ================= VARIABLES =================
float temperatureC = 0;
float pitch = 0;
float roll = 0;

float vibration = 0;
float displacement = 0;

float offsetX = 0;
float offsetY = 0;
float offsetZ = 0;

float previousVelocityX = 0;
float previousVelocityY = 0;

unsigned long lastSample = 0;
unsigned long lastSend = 0;

bool alarmState = false;

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  pinMode(RED_LED, OUTPUT);
  pinMode(GREEN_LED, OUTPUT);
  pinMode(BUZZER, OUTPUT);

  digitalWrite(RED_LED, LOW);
  digitalWrite(GREEN_LED, HIGH);
  digitalWrite(BUZZER, LOW);

  Wire.begin(I2C_SDA, I2C_SCL);

  if (!mpu.begin()) {
    Serial.println("MPU6050 not detected!");
    
  }

  mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
  mpu.setGyroRange(MPU6050_RANGE_500_DEG);
  mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);

  temperatureSensor.begin();

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED not detected!");
  }

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println("Railway Monitor");
  display.print("Node: ");
  display.println(NODE_ID);
  display.display();

  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_SS);
  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);

  if (!LoRa.begin(LORA_FREQ)) {
    Serial.println("LoRa initialization failed!");
    while (true) {
      digitalWrite(RED_LED, !digitalRead(RED_LED));
      delay(300);
    }
  }

  LoRa.setSyncWord(0x34);
  LoRa.setSpreadingFactor(7);
  LoRa.setSignalBandwidth(125E3);
  LoRa.setCodingRate4(5);
  LoRa.enableCrc();

  // Estimate stationary acceleration bias.
  calibrateAccelerometer();

  Serial.println("Railway node started");
}

// ================= CALIBRATION =================
void calibrateAccelerometer() {
  sensors_event_t a, g, temp;

  float sumX = 0;
  float sumY = 0;
  float sumZ = 0;

  const int samples = 100;

  for (int i = 0; i < samples; i++) {
    mpu.getEvent(&a, &g, &temp);

    sumX += a.acceleration.x;
    sumY += a.acceleration.y;
    sumZ += a.acceleration.z;

    delay(20);
  }

  offsetX = sumX / samples;
  offsetY = sumY / samples;
  offsetZ = sumZ / samples;

  // Remove gravity from the Z-axis bias
  offsetZ -= 9.80665;

  Serial.println("Accelerometer calibrated");
}

// ================= SENSOR UPDATE =================
void readSensors() {
  sensors_event_t a, g, temp;

  mpu.getEvent(&a, &g, &temp);

  float ax = a.acceleration.x;
  float ay = a.acceleration.y;
  float az = a.acceleration.z;

  // Tilt calculation
  pitch = atan2(ax, sqrt(ay * ay + az * az)) * 180.0 / PI;
  roll = atan2(ay, sqrt(ax * ax + az * az)) * 180.0 / PI;

  // Approximate vibration magnitude
  float vx = ax - offsetX;
  float vy = ay - offsetY;
  float vz = az - offsetZ;

  vibration = sqrt(vx * vx + vy * vy + vz * vz)-9.8;

  // Approximate displacement using double integration
  // This estimate is subject to drift and is not a calibrated
  // measurement of railway track displacement.
  static unsigned long previousTime = 0;

  unsigned long now = millis();

  if (previousTime != 0) {
    float dt = (now - previousTime) / 1000.0;

    if (dt > 0 && dt < 0.5) {
      float velocityX = previousVelocityX + vx * dt;
      float velocityY = previousVelocityY + vy * dt;

      displacement +=
        0.5 * (previousVelocityX + velocityX) * dt;

      displacement +=
        0.5 * (previousVelocityY + velocityY) * dt;

      previousVelocityX = velocityX;
      previousVelocityY = velocityY;
    }
  }

  previousTime = now;

  temperatureSensor.requestTemperatures();
  float t = temperatureSensor.getTempCByIndex(0);

  if (t != DEVICE_DISCONNECTED_C) {
    temperatureC = t;
  }
}

// ================= ALARM =================
void checkAlarm() {
  alarmState =
    fabs(pitch) > TILT_LIMIT ||
    fabs(roll) > TILT_LIMIT ||
    vibration > VIBRATION_LIMIT ||
    temperatureC > TEMP_LIMIT;

  digitalWrite(RED_LED, alarmState ? HIGH : LOW);
  digitalWrite(GREEN_LED, alarmState ? LOW : HIGH);
  digitalWrite(BUZZER, alarmState ? HIGH : LOW);
}

// ================= OLED =================
void updateOLED() {
  display.clearDisplay();

  display.setTextSize(1);
  display.setCursor(0, 0);

  display.print("Rail Node ");
  display.println(NODE_ID);

  display.print("Temp: ");
  display.print(temperatureC, 1);
  display.println(" C");

  display.print("Pitch: ");
  display.print(pitch, 1);
  display.println(" deg");

  display.print("Roll : ");
  display.print(roll, 1);
  display.println(" deg");

  display.print("Vib  : ");
  display.print(vibration, 2);
  display.println(" m/s2");

  display.print("Disp : ");
  display.print(displacement, 3);
  display.println(" m");

  display.print("Status: ");
  display.println(alarmState ? "ALERT" : "NORMAL");

  display.display();
}

// ================= LORA TRANSMISSION =================
void sendLoRaData() {
  LoRa.beginPacket();

  LoRa.print(NODE_ID);
  LoRa.print(",");
  LoRa.print(temperatureC, 2);
  LoRa.print(",");
  LoRa.print(pitch, 2);
  LoRa.print(",");
  LoRa.print(roll, 2);
  LoRa.print(",");
  LoRa.print(vibration, 2);
  LoRa.print(",");
  LoRa.print(displacement, 3);
  LoRa.print(",");
  LoRa.print(alarmState ? 1 : 0);

  LoRa.endPacket();

  Serial.println("LoRa data sent");
}

// ================= LOOP =================
void loop() {
  unsigned long now = millis();

  if (now - lastSample >= SAMPLE_INTERVAL) {
    lastSample = now;

    readSensors();
    checkAlarm();
    updateOLED();
  }

  if (now - lastSend >= SEND_INTERVAL) {
    lastSend = now;

    sendLoRaData();
  }
}
