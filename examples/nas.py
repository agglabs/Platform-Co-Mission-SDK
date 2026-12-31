# pip install websockets
# The first time: python3 nas.py /srv/files "ABCD EFGH 2345 6789"
# Later: python3 nas.py /srv/files
import errno, hashlib, http.client, json, os, shutil, sys, threading, time, urllib.error, urllib.request, uuid
from concurrent.futures import ThreadPoolExecutor
from websockets.exceptions import ConnectionClosed, InvalidStatus
from websockets.sync.client import connect

SERVER = os.environ.get("PLATFORM_URL", "https://platform-api.agglabs.com")
AGENT = "aggl-nas/1"
OWN = ".platform"  # our folder inside yours: the token and unfinished uploads
SPARE = 100_000_000  # bytes that always stay free
TRIES = 4  # how many times to send a part when the connection breaks

ROOT = TOKEN_FILE = ""  # share() sets them
writing = threading.Lock()

# What the page looks like. The options are your readings, buttons and switches above the files.
# "drive" lets you turn on a network drive in the settings. It stays off until you do.
LOOK = {"model": "NAS", "icon": "drive", "label": "NAS", "files": True, "drive": True}
OPTIONS = {"readings": [], "commands": [], "settings": []}


def readings():
    """The values of your readings, for example {"temperature": 41.5}."""
    return {}


def settings():
    """What your switches and sliders are set to, for example {"backup": True}."""
    return {}


def press(name):
    """Someone pressed a button."""


def change(name, value):
    """Someone moved a switch or a slider."""


class Refused(Exception):
    """The reason goes to Platform: missing, taken, full or denied."""


def request(method, path, token=None, body=None, kind="application/octet-stream"):
    headers = {"User-Agent": AGENT, "Content-Type": kind}
    if token:
        headers["Authorization"] = "Bearer " + token
    question = urllib.request.Request(SERVER + path, body, headers, method=method)
    for left in range(TRIES - 1, -1, -1):
        try:
            with urllib.request.urlopen(question, timeout=30) as answer:
                return answer.read()
        except urllib.error.HTTPError:
            raise  # Platform answered, so asking again changes nothing
        except (OSError, http.client.HTTPException):
            if not left:
                raise
            time.sleep(0.5)  # the connection broke on the way


# 1. Trade the key for a token. Only once.
def add(key):
    number_file = os.path.join(ROOT, OWN, "serial")
    if not os.path.exists(number_file):
        with open(number_file, "w") as file:
            file.write(uuid.uuid4().hex)
    with open(number_file) as file:
        body = {"key": key, "device": "nas", "model": "NAS", "serial": file.read()}
    try:
        answer = request("POST", "/api/device/pair", None, json.dumps(body).encode(), "application/json")
    except urllib.error.HTTPError:
        sys.exit("The key is wrong or too old.")
    with open(os.open(TOKEN_FILE, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600), "w") as file:
        file.write(json.loads(answer)["token"])


# 2. Never leave the folder, not even through "..", or a link to another place.
def inside(path):
    return path == ROOT or path.startswith(os.path.join(ROOT, ""))


def place(path, follow=True):
    parts = path.split("/") if path else []
    if any(part in ("", ".", "..") or "\0" in part or os.sep in part for part in parts):
        raise Refused("denied")
    full = os.path.join(ROOT, *parts)
    # Moving or deleting a link touches the link and not the file behind it.
    real = os.path.realpath(full)
    checked = real if follow else os.path.join(os.path.realpath(os.path.dirname(full)), parts[-1])
    own = os.path.join(ROOT, OWN)
    if not inside(checked) or os.path.normcase(checked + os.sep).startswith(os.path.normcase(own + os.sep)):
        raise Refused("denied")
    if parts and parts[0].lower() == OWN:
        raise Refused("denied")
    return checked


# 3. What Platform can ask for.
def show(message, token):
    items = []
    with os.scandir(place(message["path"])) as found:
        for item in found:
            if item.name == OWN:
                continue
            try:
                facts = item.stat()
                items.append(
                    {"name": item.name, "folder": True}
                    if item.is_dir()
                    else {"name": item.name, "size": facts.st_size, "time": facts.st_mtime}
                )
            except OSError:
                pass  # a broken link, or a file that is already gone
    space = shutil.disk_usage(ROOT)
    return {"items": items, "free": space.free, "total": space.total}


def info(message, token):
    path = place(message["path"])
    if not os.path.isfile(path):
        raise Refused("missing")
    facts = os.stat(path)
    return {"size": facts.st_size, "time": facts.st_mtime}


def read(message, token):
    path = place(message["path"])
    if not os.path.isfile(path):
        raise Refused("missing")
    with open(path, "rb") as file:
        file.seek(message["from"])
        part = file.read(message["size"])
    if len(part) != message["size"]:
        raise Refused("missing")
    request("PUT", "/api/device/files/" + message["id"], token, part)
    return None  # the part itself was the answer


def write(message, token):
    target = place(message["path"])
    start, size, total = message["from"], message["size"], message["total"]
    part = request("GET", "/api/device/files/" + message["id"], token)
    if len(part) != size:
        raise OSError("The part is not complete.")
    if os.path.isdir(target):
        raise Refused("taken")
    if shutil.disk_usage(ROOT).free < total - start + SPARE:
        raise Refused("full")
    unfinished = os.path.join(ROOT, OWN, hashlib.sha256(message["path"].encode()).hexdigest())
    with writing:
        if start and not os.path.exists(unfinished):
            # The same last part can come twice when the first answer was lost.
            if start + size == total and os.path.isfile(target) and os.path.getsize(target) == total:
                return {}
            raise Refused("missing")
        with open(unfinished, "r+b" if start else "wb") as file:
            if file.seek(0, os.SEEK_END) < start:
                raise Refused("missing")
            file.seek(start)
            file.write(part)
            file.truncate()
            file.flush()
            os.fsync(file.fileno())
        if start + size == total:
            os.makedirs(os.path.dirname(target), exist_ok=True)
            os.replace(unfinished, target)
    return {}


def folder(message, token):
    os.makedirs(place(message["path"]), exist_ok=True)
    return {}


def move(message, token):
    if not message["path"] or not message["to"]:
        raise Refused("denied")
    old, new = place(message["path"], False), place(message["to"], False)
    if not os.path.lexists(old):
        raise Refused("missing")
    # On some disks "a" and "A" are the same file, and changing only that is fine.
    if os.path.lexists(new) and not (old.lower() == new.lower() and os.path.samefile(old, new)):
        raise Refused("taken")
    os.rename(old, new)
    return {}


def remove(message, token):
    if not message["path"]:
        raise Refused("denied")
    path = place(message["path"], False)
    if os.path.isdir(path) and not os.path.islink(path):
        shutil.rmtree(path)
    elif os.path.lexists(path):
        os.unlink(path)
    return {}


ACTIONS = {
    "list": show, "info": info, "read": read, "write": write,
    "folder": folder, "move": move, "remove": remove,
}


def reason(error):
    if isinstance(error, Refused):
        return str(error)
    if isinstance(error, FileNotFoundError):
        return "missing"
    if isinstance(error, (FileExistsError, NotADirectoryError)):
        return "taken"
    if isinstance(error, PermissionError):
        return "denied"
    return "full" if getattr(error, "errno", None) in (errno.ENOSPC, errno.EDQUOT) else "failed"


def work(send, message, token):
    answer = {"type": "files", "id": message["id"]}
    try:
        result = ACTIONS[message["action"]](message, token)
        if result is None:
            return
        answer.update(result)
    except Exception as error:
        print(message.get("action"), message.get("path"), repr(error))
        answer["error"] = reason(error)
    try:
        send(answer)
    except ConnectionClosed:
        pass  # Platform asks again


def share(path):
    """Chooses the folder and returns what answers Platform."""
    global ROOT, TOKEN_FILE
    ROOT = os.path.realpath(path)
    own = os.path.join(ROOT, OWN)
    TOKEN_FILE = os.path.join(own, "token")
    os.makedirs(own, mode=0o700, exist_ok=True)
    # Uploads that nobody finished for a day.
    for name in os.listdir(own):
        old = os.path.join(own, name)
        if len(name) == 64 and time.time() - os.path.getmtime(old) > 86_400:
            os.unlink(old)
    return work


def run_command(send, message):
    try:
        press(message["command"])
    except Exception as error:
        print(message["command"], repr(error))
    try:
        send({"type": "done", "id": message["id"]})
    except ConnectionClosed:
        pass


# 4. Stay connected. Files are handled on the side, so the state never waits for them.
def talk(token, helpers):
    global wait
    headers = {"Authorization": "Bearer " + token}
    address = SERVER.replace("http", "ws", 1) + "/api/device/socket"
    with connect(address, additional_headers=headers, user_agent_header=AGENT) as socket:
        wait = 1
        send = lambda message: socket.send(json.dumps(message))
        send({"type": "about", "device": "nas", **LOOK, **OPTIONS})
        next_state = 0
        while True:
            if time.monotonic() >= next_state:
                next_state = time.monotonic() + 1
                send({"type": "state", "readings": readings(), "settings": settings()})
            try:
                message = json.loads(socket.recv(timeout=0.2))
            except TimeoutError:
                continue
            if message["type"] == "files":
                helpers.submit(work, send, message, token)
            # After a break the same command can come again.
            if message["type"] == "command" and message["id"] not in done:
                done.append(message["id"])
                helpers.submit(run_command, send, message)
            if message["type"] == "settings":
                for name, value in message["values"].items():
                    change(name, value)
                next_state = 0


wait = 1
done = []  # commands that already ran


# 5. Come back after a break, but not when the device was removed.
def main():
    global wait
    if len(sys.argv) < 2:
        sys.exit('Use: python3 nas.py FOLDER "KEY"')
    share(sys.argv[1])
    if len(sys.argv) > 2:
        add(sys.argv[2])
    if not os.path.exists(TOKEN_FILE):
        sys.exit("Start it with a key from Platform.")
    with ThreadPoolExecutor(4) as helpers:
        while True:
            removed = False
            try:
                with open(TOKEN_FILE) as file:
                    token = file.read()
                talk(token, helpers)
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


if __name__ == "__main__":
    main()
