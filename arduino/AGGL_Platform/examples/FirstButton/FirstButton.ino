// Press Blink in Platform and the light on the board blinks.
#include <Platform.h>

const int LIGHT = 2;

Platform device("My first device");

void blink() {
  digitalWrite(LIGHT, HIGH);
  delay(500);
  digitalWrite(LIGHT, LOW);
}

void setup() {
  Serial.begin(115200);
  pinMode(LIGHT, OUTPUT);

  device.wifi("Your Wi-Fi", "Your password");
  device.button("Blink", blink).primary();
  device.reading("Running for", "s", [] { return millis() / 1000; });

  device.begin("XXXX XXXX XXXX XXXX");  // the key from Add device
}

void loop() {
  device.loop();
}
