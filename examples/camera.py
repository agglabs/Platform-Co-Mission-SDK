# A template for a camera: a live picture and a switch for the light.
# pip install opencv-python
import threading, time
import cv2
from connection import run
from websockets.exceptions import ConnectionClosed

ABOUT = {
    "device": "camera",
    "model": "Door camera",
    "serial": "CAMERA-0001",
    "icon": "camera",
    "label": "Camera",
    "video": True,
    "settings": [{"name": "light", "type": "switch", "label": "Light"}],
}

light = False
viewer = None  # sends to Platform, only when someone needs the picture


def state():
    return {"settings": {"light": light}}


def change(name, value):
    global light
    if name == "light" and isinstance(value, bool):
        light = value


def live(on, send):
    global viewer
    if on:
        send({"type": "video", "codec": "jpeg"})
    viewer = send if on else None


def film():
    camera = cv2.VideoCapture(0)
    while True:
        time.sleep(0.1)
        ok, photo = camera.read()
        send = viewer
        if not ok or not send:
            continue
        photo = cv2.resize(photo, (640, 480))
        ok, jpeg = cv2.imencode(".jpg", photo, [cv2.IMWRITE_JPEG_QUALITY, 70])
        try:
            if ok:
                send(jpeg.tobytes())
        except ConnectionClosed:
            pass  # the next connection asks for the picture again


threading.Thread(target=film, daemon=True).start()
run(ABOUT, state, change=change, live=live)
