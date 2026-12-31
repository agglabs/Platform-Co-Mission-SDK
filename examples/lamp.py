# pip install websockets
# The first time: python3 lamp.py "ABCD EFGH 2345 6789"
import json, os, random, sys, time, urllib.error, urllib.request
from websockets.exceptions import ConnectionClosed, InvalidStatus
from websockets.sync.client import connect

SERVER = "https://platform-api.agglabs.com"
TOKEN_FILE = "token.txt"
AGENT = "desk-lamp/1"

lamp = False
done = []  # commands that already ran


# 1. Trade the key for a token. Only once.
def add(key):
    body = {"key": key, "model": "Desk lamp", "device": "custom", "serial": "LAMP-0001"}
    request = urllib.request.Request(
        SERVER + "/api/device/pair",
        json.dumps(body).encode(),
        {"Content-Type": "application/json", "User-Agent": AGENT},
    )
    try:
        with urllib.request.urlopen(request, timeout=10) as answer:
            token = json.load(answer)["token"]
    except urllib.error.HTTPError:
        sys.exit("The key is wrong or too old.")
    with open(os.open(TOKEN_FILE, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600), "w") as file:
        file.write(token)


# 2. Say what should be on the page.
ABOUT = {
    "type": "about",
    "device": "custom",
    "model": "Desk lamp",
    "serial": "LAMP-0001",
    "icon": "lightbulb",
    "readings": [{"name": "temperature", "label": "Temperature", "unit": "°C"}],
    "commands": [{"name": "blink", "label": "Blink", "variant": "primary"}],
    "settings": [{"name": "lamp", "type": "switch", "label": "Lamp"}],
}


# 3. Send the values.
def state():
    temperature = round(21 + random.random(), 1)
    return {"type": "state", "settings": {"lamp": lamp}, "readings": {"temperature": temperature}}


# 4. Answer clicks.
def receive(send, message):
    global lamp
    if message["type"] == "command":
        if message["id"] not in done:
            done.append(message["id"])
            print("Running", message["command"])
        send({"type": "done", "id": message["id"]})
    if message["type"] == "settings":
        on = message["values"].get("lamp")
        if isinstance(on, bool):
            lamp = on
        print("The lamp is", "on" if lamp else "off")
        send(state())


def talk(token):
    global wait
    headers = {"Authorization": "Bearer " + token}
    address = SERVER.replace("http", "ws") + "/api/device/socket"
    with connect(address, additional_headers=headers, user_agent_header=AGENT) as socket:
        wait = 1
        send = lambda message: socket.send(json.dumps(message))
        send(ABOUT)
        next_state = 0
        while True:
            if time.monotonic() >= next_state:
                next_state = time.monotonic() + 1
                send(state())
            try:
                receive(send, json.loads(socket.recv(timeout=0.2)))
            except TimeoutError:
                pass


if len(sys.argv) > 1:
    add(sys.argv[1])
if not os.path.exists(TOKEN_FILE):
    sys.exit("Start it with a key from Platform.")

# 5. Come back after a break, but not when the device was removed.
wait = 1
while True:
    removed = False
    try:
        talk(open(TOKEN_FILE).read())
    except InvalidStatus as error:
        removed = error.response.status_code == 401
    except ConnectionClosed as error:
        removed = bool(error.rcvd and error.rcvd.code == 4403)
    except OSError as error:
        print(error)
    if removed:
        os.remove(TOKEN_FILE)
        sys.exit("The device was removed. Take a new key.")
    time.sleep(wait)
    wait = min(wait * 2, 30)
