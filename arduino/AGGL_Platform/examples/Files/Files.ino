// Shows the files from the flash of the board in Platform and adds a line to one of them.
#include <Platform.h>
#include <PlatformFiles.h>

Platform device("Garden logger");

void writeLine() {
  File file = LittleFS.open("/log.csv", "a");
  file.printf("%lu,%.1f\n", millis() / 1000, temperatureRead());
}

void setup() {
  Serial.begin(115200);

  device.wifi("Your Wi-Fi", "Your password");
  device.icon("drive");
  device.files(PlatformFiles::littleFS());
  device.reading("Temperature", "°C", [] { return temperatureRead(); });
  device.button("Write a line", writeLine).primary();

  device.begin("XXXX XXXX XXXX XXXX");  // the key from Add device
}

void loop() {
  device.loop();
}
