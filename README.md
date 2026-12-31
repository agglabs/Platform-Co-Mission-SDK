# Platform Co-Mission SDK

Build your own device and connect it to [Platform](https://platform.agglabs.com). You write the code that runs on the device. Platform gives it a page with the buttons, readings, live video and files that you describe.

| Folder | What is there |
| --- | --- |
| [`arduino/AGGL_Platform`](arduino/AGGL_Platform) | A library for ESP32, with examples. |
| [`examples`](examples) | Programs in Python and Node.js for any other device. |

Platform is in beta, and adding devices is not open to every account yet.

## ESP32

You need the Arduino IDE with the esp32 boards, version 3 or newer.

1. [Download the library](https://www.agglabs.com/arduino/AGGL_Platform.zip) and add it in Sketch, Include Library, Add .ZIP Library.
2. In Platform, press Add device and copy the key.
3. Enter your Wi-Fi and the key, then upload:

```cpp
#include <Platform.h>

const int LIGHT = 2;

Platform device("My first device");

void blink() {
  digitalWrite(LIGHT, HIGH);
  delay(500);
  digitalWrite(LIGHT, LOW);
}

void setup() {
  pinMode(LIGHT, OUTPUT);

  device.wifi("Your Wi-Fi", "Your password");
  device.button("Blink", blink).primary();
  device.reading("Running for", "s", [] { return millis() / 1000; });

  device.begin("XXXX XXXX XXXX XXXX");  // the key from Add device
}

void loop() {
  device.loop();
}
```

The device shows up in Platform with a Blink button and a counter.

## Python

You need Python 3.10 or newer.

```bash
pip install websockets
cd examples
python3 sensor.py "ABCD EFGH 2345 6789"
```

The key is needed only the first time. After that, the token of the device is in `token.txt`. Keep it private, and keep each device in its own folder.

| File | What it does |
| --- | --- |
| `sensor.py` | Two values and a chart. |
| `relay.py` | A switch, and a button that turns it on for a moment. |
| `camera.py` | A live picture. It also needs `opencv-python`. |
| `nas.py` | Shares a folder, also as a network drive. |
| `lamp.py` | A whole device in one file, with every step visible. |
| `connection.py` | The connection that `sensor.py`, `relay.py` and `camera.py` use. |
| `secure.py` | An encrypted connection for devices without TLS. It also needs `cryptography`. |

## Node.js

```bash
cd examples
npm install ws
node lamp.mjs "ABCD EFGH 2345 6789"
```

`secure.mjs` is the encrypted connection for devices without TLS.

## Any other language

A device needs one HTTPS request and one WebSocket. After connecting, it describes its own page:

```json
{
  "type": "about",
  "device": "custom",
  "model": "Desk lamp",
  "icon": "lightbulb",
  "readings": [{ "name": "temperature", "label": "Temperature", "unit": "°C" }],
  "commands": [{ "name": "blink", "label": "Blink", "variant": "primary" }],
  "settings": [{ "name": "lamp", "type": "switch", "label": "Lamp" }]
}
```

Then it sends its values every second and answers clicks. [The documentation](https://www.agglabs.com/sdks/documentation/devices/own-code) describes every message.

## Documentation

- [Connect an ESP32](https://www.agglabs.com/sdks/documentation/devices/esp32)
- [Your own code](https://www.agglabs.com/sdks/documentation/devices/own-code)
- [Network drive](https://www.agglabs.com/sdks/documentation/devices/network-drive)
- [Security](https://www.agglabs.com/sdks/documentation/devices/security)

## License

[MIT](LICENSE). This covers the code in this repository. Platform itself is a separate service.
