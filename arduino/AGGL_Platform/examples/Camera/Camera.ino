// Shows the picture from an ESP32-CAM, live, with a switch for its light.
// In Tools, Board choose AI Thinker ESP32-CAM.
#include <Platform.h>
#include <PlatformCamera.h>

const int LIGHT = 4;

Platform device("Door camera");

void setup() {
  Serial.begin(115200);
  pinMode(LIGHT, OUTPUT);

  device.wifi("Your Wi-Fi", "Your password");
  device.icon("camera");
  device.camera(PlatformCamera::esp32Cam());
  device.toggle("Light", [](bool on) { digitalWrite(LIGHT, on); });

  device.begin("XXXX XXXX XXXX XXXX");  // the key from Add device
}

void loop() {
  device.loop();
}
