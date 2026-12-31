// A small garden with a pump, a light and a water tank.
// The sensors are made up, so it works on a bare board.
#include <Platform.h>

const int PUMP = 5;
const int LIGHT = 4;

Platform device("Garden");
Platform::Toggle pump;
unsigned long stopAt = 0;

float temperature() { return 22 + sin(millis() / 9000.0); }
float humidity() { return 45 + 6 * sin(millis() / 6000.0); }
int waterLevel() { return 68; }

// The pump works for 10 seconds. loop() turns it off, so nothing has to wait.
void waterNow() {
  pump.set(true);
  stopAt = millis() + 10000;
}

void setMode(const String &mode) { Serial.println("Mode: " + mode); }

void showText(const String &text) { Serial.println("On the display: " + text); }

void emptyTank() { Serial.println("Emptying the tank"); }

void setup() {
  Serial.begin(115200);
  pinMode(PUMP, OUTPUT);

  device.wifi("Your Wi-Fi", "Your password");
  device.icon("thermometer");
  device.label("Garden controller");

  device.reading("Temperature", "°C", temperature);
  device.reading("Humidity", "%", humidity);
  device.button("Water now", waterNow).icon("play").primary();

  auto watering = device.group("Watering");
  pump = watering.toggle("Pump", [](bool on) { digitalWrite(PUMP, on); });
  watering.slider("Light", 0, 255, [](int value) { analogWrite(LIGHT, value); }).start(120);
  watering.choice("Mode", {"Auto", "Eco", "Off"}, setMode).remember();
  watering.text("Text on the display", showText).max(40);

  auto tank = device.group("Water tank");
  tank.reading("Water level", "%", waterLevel).progress();
  tank.button("Empty the tank", emptyTank).danger().confirm("All water will be pumped out.");

  auto soil = device.group("Soil");
  soil.reading("Humidity", "%", humidity).chart();

  device.begin("XXXX XXXX XXXX XXXX");  // the key from Add device
}

void loop() {
  device.loop();

  if (stopAt && millis() > stopAt) {
    pump.set(false);
    stopAt = 0;
  }
}
