// A template for a relay: a switch and a button that turns it on for 10 seconds.
#include <Platform.h>

const int RELAY = 5;

Platform device("Pump");
Platform::Toggle power;
unsigned long stopAt = 0;

void turn(bool on) {
  digitalWrite(RELAY, on);
  stopAt = 0;
}

// loop() turns it off, so nothing has to wait.
void runShortly() {
  power.set(true);
  stopAt = millis() + 10000;
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY, OUTPUT);

  device.wifi("Your Wi-Fi", "Your password");
  device.icon("plug");
  device.label("Relay");

  device.button("Run for 10 seconds", runShortly).icon("play").primary();
  power = device.group("Power").toggle("Pump", turn);

  device.begin("XXXX XXXX XXXX XXXX");  // the key from Add device
}

void loop() {
  device.loop();

  if (stopAt && millis() > stopAt) power.set(false);
}
