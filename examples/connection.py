# Connects your program to Platform. Save it next to your own file.
import json, os, sys, threading, time, urllib.error, urllib.request
from concurrent.futures import ThreadPoolExecutor
from websockets.exceptions import ConnectionClosed, InvalidStatus
from websockets.sync.client import connect

SERVER = os.environ.get("PLATFORM_URL", "https://platform-api.agglabs.com")
TOKEN_FILE = "token.txt"
AGENT = "my-device/1"

done = []  # commands that already ran
helpers = ThreadPoolExecutor(4)  # files are handled on the side, so the state never waits


def add(key, about):
    """Trades the key for a token. Only once."""
    body = {"key": key, **{name: about[name] for name in ("model", "device", "serial")}}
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


def talk(token, about, state, press, change, live, files):
    def send(message):
        socket.send(message if isinstance(message, bytes) else json.dumps(message))

    # A command has its own thread, so a long one does not stop the state.
    def run_command(message):
        try:
            press(message["command"])
            send({"type": "done", "id": message["id"]})
        except ConnectionClosed:
            pass

    headers = {"Authorization": "Bearer " + token}
    address = SERVER.replace("http", "ws", 1) + "/api/device/socket"
    with connect(address, additional_headers=headers, user_agent_header=AGENT) as socket:
        send({"type": "about", **about})
        next_state = 0
        while True:
            if time.monotonic() >= next_state:
                next_state = time.monotonic() + 1
                send({"type": "state", **state()})
            try:
                message = json.loads(socket.recv(timeout=0.2))
            except TimeoutError:
                continue
            if message["type"] == "command" and message["id"] not in done:
                done.append(message["id"])
                threading.Thread(target=run_command, args=[message], daemon=True).start()
            if message["type"] == "settings":
                for name, value in message["values"].items():
                    change(name, value)
                next_state = 0
            if message["type"] == "live":
                live(message["on"], send)
            if message["type"] == "files" and files:
                helpers.submit(files, send, message, token)


def run(about, state, press=print, change=print, live=lambda on, send: None, files=None):
    """Keeps the device in Platform. It comes back by itself after a break."""
    about = {**about, "files": bool(files)}
    if len(sys.argv) > 1:
        add(sys.argv[1], about)
    if not os.path.exists(TOKEN_FILE):
        sys.exit("Start it with a key from Platform.")
    wait = 1
    while True:
        started = time.monotonic()
        removed = False
        try:
            with open(TOKEN_FILE) as file:
                token = file.read()
            talk(token, about, state, press, change, live, files)
        except InvalidStatus as error:
            removed = error.response.status_code == 401
        except ConnectionClosed as error:
            removed = bool(error.rcvd and error.rcvd.code == 4403)
        except OSError as error:
            print(error)
        if removed:
            os.remove(TOKEN_FILE)
            sys.exit("The device was removed. Take a new key.")
        if time.monotonic() - started > 60:
            wait = 1
        time.sleep(wait)
        wait = min(wait * 2, 30)
