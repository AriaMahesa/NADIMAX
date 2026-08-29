#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

#include <Wire.h>
#include "MAX30105.h"
#include "heartRate.h"

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

//=====================================================
// OLED
//=====================================================

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

//=====================================================
// WIFI
//=====================================================

const char* ssid = "mikro2";
const char* password = "mikro123";

//=====================================================
// MQTT
//=====================================================

const char* mqtt_server =
"75b6c09ef8b0468980b8976de52b04ec.s1.eu.hivemq.cloud";

const int mqtt_port = 8883;

const char* mqtt_user = "Nadimax";
const char* mqtt_password = "Nadimax@2026";

const char* topic =
"nadimax/device/ESP32-001/heartrate";

//=====================================================
// SENSOR
//=====================================================

MAX30105 particleSensor;

const byte RATE_SIZE = 4;

byte rates[RATE_SIZE];
byte rateSpot = 0;

long lastBeat = 0;

float beatsPerMinute;
int beatAvg = 0;

// Threshold untuk deteksi jari (nilai IR di bawah ini = jari tidak ada)
const long FINGER_THRESHOLD = 50000;

bool fingerDetected = false;

//=====================================================

WiFiClientSecure espClient;
PubSubClient client(espClient);

unsigned long lastPublish = 0;
const unsigned long publishInterval = 1000; // publish tiap 1 detik

//=====================================================

void showStartup()
{
  display.clearDisplay();

  display.setTextSize(2);
  display.setCursor(10,10);
  display.println("NADIMAX");

  display.setTextSize(1);
  display.setCursor(20,40);
  display.println("Heart Monitor");

  display.display();

  delay(2000);
}

//=====================================================

void connectWiFi()
{
  display.clearDisplay();

  display.setTextSize(1);
  display.setCursor(0,0);
  display.println("Connecting WiFi...");

  display.display();

  Serial.println("Connecting WiFi...");

  WiFi.begin(ssid,password);

  while(WiFi.status()!=WL_CONNECTED)
  {
    Serial.print(".");
    delay(500);
  }

  Serial.println();

  Serial.println("WiFi Connected");

  Serial.print("IP : ");

  Serial.println(WiFi.localIP());

  display.clearDisplay();

  display.setTextSize(1);

  display.setCursor(0,0);

  display.println("WiFi Connected");

  display.println(WiFi.localIP());

  display.display();

  delay(1500);
}

//=====================================================

void reconnectMQTT()
{
  while(!client.connected())
  {
    display.clearDisplay();

    display.setCursor(0,0);

    display.setTextSize(1);

    display.println("Connecting MQTT");

    display.display();

    Serial.println("Connecting MQTT...");

    String clientId="ESP32-NADIMAX-";

    clientId += String(random(0xffff),HEX);

    if(client.connect(
      clientId.c_str(),
      mqtt_user,
      mqtt_password))
    {
      Serial.println("MQTT Connected");

      display.clearDisplay();

      display.setTextSize(2);

      display.setCursor(5,20);

      display.println("MQTT OK");

      display.display();

      delay(1000);
    }
    else
    {
      Serial.print("Failed rc=");

      Serial.println(client.state());

      delay(5000);
    }
  }
}

//=====================================================

void setupSensor()
{
  if(!particleSensor.begin(Wire,I2C_SPEED_STANDARD))
  {
    Serial.println("MAX30102 NOT FOUND");

    display.clearDisplay();

    display.setCursor(0,20);

    display.println("Sensor Error");

    display.display();

    while(1);
  }

  particleSensor.setup(); // konfigurasi default (LED brightness, sample rate, dll)

  // PENTING: checkForBeat() butuh sinyal IR, bukan Red.
  // Amplitude dinaikkan dari 0x0A -> 0x1F supaya sinyal cukup kuat terbaca.
  particleSensor.setPulseAmplitudeIR(0x1F);
  particleSensor.setPulseAmplitudeRed(0x1F);
  particleSensor.setPulseAmplitudeGreen(0);

  Serial.println("MAX30102 READY");
}

//=====================================================

void updateDisplay(long irValue)
{
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0,0);

  if(!fingerDetected)
  {
    display.println("Tempelkan jari...");
    display.print("IR: ");
    display.println(irValue);
  }
  else
  {
    display.setTextSize(2);
    display.setCursor(10,10);
    display.print("BPM: ");
    display.println(beatAvg);

    display.setTextSize(1);
    display.setCursor(0,45);
    display.print("Instan: ");
    display.println((int)beatsPerMinute);
  }

  display.display();
}

//=====================================================

void publishData()
{
  StaticJsonDocument<128> doc;

  doc["device"] = "ESP32-001";
  doc["bpm"] = beatAvg;
  doc["finger"] = fingerDetected;

  char buffer[128];
  size_t n = serializeJson(doc, buffer);

  client.publish(topic, buffer, n);

  Serial.print("Published: ");
  Serial.println(buffer);
}

//=====================================================

void setup()
{
  Serial.begin(115200);

  delay(1000);

  Wire.begin(21,22);

  if(!display.begin(
    SSD1306_SWITCHCAPVCC,
    0x3C))
  {
    Serial.println("OLED ERROR");

    while(1);
  }

  showStartup();

  setupSensor();

  connectWiFi();

  espClient.setInsecure();

  client.setServer(
    mqtt_server,
    mqtt_port
  );
}

//=====================================================

void loop()
{
  // Jaga koneksi MQTT
  if(!client.connected())
  {
    reconnectMQTT();
  }
  client.loop();

  long irValue = particleSensor.getIR();

  // Cek apakah jari benar-benar menempel di sensor
  if(irValue < FINGER_THRESHOLD)
  {
    fingerDetected = false;
    beatAvg = 0;
    beatsPerMinute = 0;
  }
  else
  {
    fingerDetected = true;

    if(checkForBeat(irValue) == true)
    {
      long delta = millis() - lastBeat;
      lastBeat = millis();

      beatsPerMinute = 60 / (delta / 1000.0);

      // Filter nilai BPM yang wajar (hindari noise/spike)
      if(beatsPerMinute > 20 && beatsPerMinute < 255)
      {
        rates[rateSpot++] = (byte)beatsPerMinute;
        rateSpot %= RATE_SIZE;

        beatAvg = 0;
        for(byte x = 0; x < RATE_SIZE; x++)
        {
          beatAvg += rates[x];
        }
        beatAvg /= RATE_SIZE;
      }
    }
  }

  // Update tampilan OLED
  updateDisplay(irValue);

  // Publish ke MQTT tiap interval tertentu
  if(millis() - lastPublish > publishInterval)
  {
    lastPublish = millis();
    publishData();
  }
}
