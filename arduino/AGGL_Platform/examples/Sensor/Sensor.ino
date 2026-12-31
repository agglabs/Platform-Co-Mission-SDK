// A template for a sensor: two values at the top and a chart below.
#include <Platform.h>

const int SOIL = 34;  // an analog pin

Platform device("Plant sensor");

float moisture() { return analogRead(SOIL) * 100.0 / 4095; }

void setup() {
  Serial.begin(115200);

  device.wifi("Your Wi-Fi", "Your password");
  device.icon("thermometer");
  device.label("Sensor");

  device.reading("Temperature", "°C", [] { return temperatureRead(); });
  device.reading("Soil moisture", "%", moisture);

  auto today = device.group("Soil");
  today.reading("Moisture", "%", moisture).chart();

  device.begin("XXXX XXXX XXXX XXXX");  // the key from Add device
}

void loop() {
  device.loop();
}
