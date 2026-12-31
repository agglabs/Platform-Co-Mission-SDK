# A template for a sensor: two values at the top and a chart below.
import random
from connection import run

ABOUT = {
    "device": "sensor",
    "model": "Plant sensor",
    "serial": "SENSOR-0001",
    "icon": "thermometer",
    "label": "Sensor",
    "groups": [{"name": "soil", "label": "Soil"}],
    "readings": [
        {"name": "temperature", "label": "Temperature", "unit": "°C"},
        {"name": "moisture", "label": "Soil moisture", "unit": "%"},
        {"name": "history", "label": "Moisture", "unit": "%", "view": "chart", "group": "soil"},
    ],
}


# Read your sensors here. These values are made up.
def state():
    temperature = round(21 + random.random(), 1)
    moisture = round(45 + 5 * random.random(), 1)
    return {"readings": {"temperature": temperature, "moisture": moisture, "history": moisture}}


run(ABOUT, state)
