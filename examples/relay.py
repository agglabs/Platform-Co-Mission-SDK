# A template for a relay: a switch and a button that turns it on for 10 seconds.
import time
from connection import run

ABOUT = {
    "device": "relay",
    "model": "Pump",
    "serial": "RELAY-0001",
    "icon": "plug",
    "label": "Relay",
    "groups": [{"name": "power", "label": "Power"}],
    "commands": [
        {"name": "run", "label": "Run for 10 seconds", "icon": "play", "variant": "primary"}
    ],
    "settings": [{"name": "pump", "type": "switch", "label": "Pump", "group": "power"}],
}

pump = False


# Turn your relay on and off here.
def turn(on):
    global pump
    pump = on
    print("The pump is", "on" if on else "off")


def state():
    return {"settings": {"pump": pump}}


def press(name):
    if name == "run":
        turn(True)
        time.sleep(10)
        turn(False)


def change(name, value):
    if name == "pump" and isinstance(value, bool):
        turn(value)


run(ABOUT, state, press, change)
