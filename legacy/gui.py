#!/usr/bin/env python3
"""
Badge Studio (Legacy, Hersteller-Firmware) - Web-GUI zum Umwandeln von Videos/GIFs fürs 11x44 LED-Badge.

Start: .venv/bin/python legacy/gui.py (Port 8766)
Öffnet automatisch den Browser. Läuft schon eine Instanz, wird nur ein neuer Tab geöffnet.
Der Server beendet sich selbst, wenn ~30 s lang kein Tab mehr offen ist.

Die Bildberechnung passiert im Browser (gui/app.js). Der Server dekodiert Videos per ffmpeg in eine
kleine Graustufen-Arbeitsauflösung und schickt die fertigen 1-Bit-Frames an das Badge.
"""
import base64
import hashlib
import json
import os
import subprocess
import sys
import threading
import time
import urllib.request
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "app"))  # badge.py
from badge import MAX_MESSAGES, SPEED_TICKS, TICK_S, Badge, BleBadge
from pong import FRAME_W, FRAMES_PER_MSG, MAX_FRAMES, messages

HERE = os.path.dirname(os.path.abspath(__file__))
STATIC = os.path.join(HERE, "gui")
CACHE = os.path.join(HERE, ".cache")
DEFAULT_PORT = 8766
APP_ID = "badge-studio-legacy"
W, H = 44, 11
WORK_W = 128            # Arbeitsbreite der dekodierten Frames
MAX_WORK_FPS = 30.0
IDLE_EXIT_S = 30        # ohne Heartbeat so lange warten, bis der Server sich beendet
VIDEO_EXT = (".mp4", ".mov", ".m4v", ".mkv", ".webm", ".avi", ".gif", ".mpg", ".mpeg", ".wmv")
STATIC_TYPES = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8",
                ".css": "text/css; charset=utf-8", ".svg": "image/svg+xml", ".png": "image/png"}

state = {
    "last_ping": time.time(),
    "send": {"state": "idle", "sent": 0, "total": 0, "message": ""},
}
lock = threading.Lock()


# ---------------------------------------------------------------- Video dekodieren

def probe(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                          "stream=width,height,avg_frame_rate,r_frame_rate:format=duration",
                          "-of", "json", path], capture_output=True, text=True)
    if out.returncode != 0:
        raise ValueError("Keine Videodatei oder unbekanntes Format: %s" % out.stderr.strip()[:200])
    info = json.loads(out.stdout)
    st = info["streams"][0]

    def rate(r):
        try:
            num, den = r.split("/")
            return float(num) / float(den) if float(den) else 0.0
        except (ValueError, AttributeError):
            return 0.0

    fps = rate(st.get("avg_frame_rate")) or rate(st.get("r_frame_rate")) or 25.0
    return {"w": int(st["width"]), "h": int(st["height"]), "fps": fps,
            "duration": float(info.get("format", {}).get("duration") or 0)}


def load_video(path):
    path = os.path.abspath(os.path.expanduser(path))
    if not os.path.isfile(path):
        raise ValueError("Datei nicht gefunden: %s" % path)
    st = os.stat(path)
    key = hashlib.sha1(("%s|%d|%d|%d|%s" % (path, st.st_size, st.st_mtime_ns, WORK_W, MAX_WORK_FPS)).encode()).hexdigest()[:16]
    meta_file = os.path.join(CACHE, key + ".json")
    if os.path.exists(meta_file) and os.path.exists(os.path.join(CACHE, key + ".bin")):
        with open(meta_file) as f:
            return json.load(f)

    info = probe(path)
    fps = min(info["fps"], MAX_WORK_FPS)
    wh = max(2, round(WORK_W * info["h"] / info["w"] / 2) * 2)
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-vf",
                          "fps=%f,scale=%d:%d:flags=area,format=gray" % (fps, WORK_W, wh),
                          "-f", "rawvideo", "-"], capture_output=True)
    if raw.returncode != 0 or not raw.stdout:
        raise ValueError("ffmpeg konnte das Video nicht lesen: %s" % raw.stderr.decode(errors="replace")[:200])
    count = len(raw.stdout) // (WORK_W * wh)
    os.makedirs(CACHE, exist_ok=True)
    with open(os.path.join(CACHE, key + ".bin"), "wb") as f:
        f.write(raw.stdout[:count * WORK_W * wh])
    meta = {"id": key, "path": path, "name": os.path.basename(path), "w": WORK_W, "h": wh,
            "src_w": info["w"], "src_h": info["h"], "fps": fps, "count": count, "duration": count / fps}
    with open(meta_file, "w") as f:
        json.dump(meta, f)
    return meta


def downloads_dir():
    """Downloads-Ordner. Unter Linux per xdg-user-dir (heißt dort je nach Sprache anders)."""
    try:
        d = subprocess.run(["xdg-user-dir", "DOWNLOAD"], capture_output=True, text=True).stdout.strip()
        if d and os.path.isdir(d):
            return d
    except OSError:  # macOS: gibt es nicht
        pass
    return os.path.expanduser("~/Downloads")


def list_videos():
    folder = downloads_dir()
    out = []
    if not os.path.isdir(folder):
        return out
    for name in os.listdir(folder):
        p = os.path.join(folder, name)
        if name.lower().endswith(VIDEO_EXT) and os.path.isfile(p):
            st = os.stat(p)
            out.append({"name": name, "path": p, "size": st.st_size, "mtime": st.st_mtime})
    out.sort(key=lambda v: -v["mtime"])
    return out


# ---------------------------------------------------------------- Senden

def set_send(**kw):
    with lock:
        state["send"].update(kw)


def send_worker(frames, speed, brightness, transport):
    def progress(sent, total):
        set_send(sent=sent, total=total)

    try:
        msgs = messages(frames)
        opts = dict(speed=speed, mode="animation", brightness=brightness)
        if transport == "ble":
            set_send(message="Suche Badge per Bluetooth - jetzt den Bluetooth-Knopf am Badge drücken ...")
            BleBadge(timeout=60).send(msgs, progress=progress, **opts)
        else:
            set_send(message="Übertrage per USB ...")
            with Badge() as b:
                b.send(msgs, progress=progress, **opts)
        set_send(state="done", message="Fertig - %d Frames in %d Nachrichten gesendet. Badge abstecken."
                 % (len(frames), len(msgs)))
    except Exception as e:  # noqa: BLE001 - Fehler sollen in der GUI landen
        set_send(state="error", message=str(e))


def start_send(body):
    with lock:
        if state["send"]["state"] == "sending":
            raise ValueError("Es läuft schon eine Übertragung")
    raw = base64.b64decode(body["frames"])
    n = len(raw) // (W * H)
    if n < 1 or n > MAX_FRAMES or len(raw) != n * W * H:
        raise ValueError("Ungültige Frame-Daten (%d Bytes)" % len(raw))
    frames = []
    for i in range(n):
        img = Image.new("L", (FRAME_W, H), 0)
        img.paste(Image.frombytes("L", (W, H), bytes(255 if b else 0 for b in raw[i * W * H:(i + 1) * W * H])), (0, 0))
        frames.append(img)
    speed = int(body.get("speed", 8))
    brightness = int(body.get("brightness", 100))
    transport = body.get("transport", "usb")
    set_send(state="sending", sent=0, total=0, message="Starte ...")
    threading.Thread(target=send_worker, args=(frames, speed, brightness, transport), daemon=True).start()


# ---------------------------------------------------------------- HTTP

class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass  # ruhig bleiben, Fehler landen in der GUI

    def _json(self, obj, code=200):
        data = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def _body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return json.loads(self.rfile.read(n) or b"{}")

    def do_GET(self):
        url = self.path.split("?")[0]
        try:
            if url == "/api/config":
                return self._json({
                    "app": APP_ID, "W": W, "H": H, "tick_s": TICK_S,
                    "speed_ticks": SPEED_TICKS, "max_frames": MAX_FRAMES,
                    "frames_per_msg": FRAMES_PER_MSG, "max_messages": MAX_MESSAGES})
            if url == "/api/videos":
                return self._json(list_videos())
            if url == "/api/status":
                with lock:
                    return self._json(dict(state["send"]))
            if url.startswith("/api/frames/"):
                key = url.rsplit("/", 1)[1]
                if not key.isalnum():
                    return self._json({"error": "ungültig"}, 400)
                p = os.path.join(CACHE, key + ".bin")
                size = os.path.getsize(p)
                self.send_response(200)
                self.send_header("Content-Type", "application/octet-stream")
                self.send_header("Content-Length", str(size))
                self.end_headers()
                with open(p, "rb") as f:
                    while chunk := f.read(1 << 20):
                        self.wfile.write(chunk)
                return
            # statische Dateien
            name = "index.html" if url == "/" else url.lstrip("/")
            p = os.path.realpath(os.path.join(STATIC, name))
            if not p.startswith(os.path.realpath(STATIC) + os.sep) or not os.path.isfile(p):
                return self._json({"error": "nicht gefunden"}, 404)
            with open(p, "rb") as f:
                data = f.read()
            self.send_response(200)
            self.send_header("Content-Type", STATIC_TYPES.get(os.path.splitext(p)[1], "application/octet-stream"))
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionResetError):
            pass
        except Exception as e:  # noqa: BLE001
            self._json({"error": str(e)}, 500)

    def do_POST(self):
        url = self.path.split("?")[0]
        try:
            if url == "/api/ping":
                state["last_ping"] = time.time()
                return self._json({"ok": True})
            if url == "/api/load":
                return self._json(load_video(self._body()["path"]))
            if url == "/api/send":
                start_send(self._body())
                return self._json({"ok": True})
            return self._json({"error": "unbekannt"}, 404)
        except (BrokenPipeError, ConnectionResetError):
            pass
        except Exception as e:  # noqa: BLE001
            self._json({"error": str(e)}, 400)


def already_running(port):
    try:
        with urllib.request.urlopen("http://127.0.0.1:%d/api/config" % port, timeout=1) as r:
            return json.load(r).get("app") == APP_ID
    except Exception:  # noqa: BLE001
        return False


def watchdog(server):
    while True:
        time.sleep(5)
        with lock:
            sending = state["send"]["state"] == "sending"
        if not sending and time.time() - state["last_ping"] > IDLE_EXIT_S:
            print("Kein Tab mehr offen - Badge Studio wird beendet.")
            server.shutdown()
            return


def main():
    port = DEFAULT_PORT
    if already_running(port):
        print("Badge Studio läuft schon - öffne neuen Tab.")
        webbrowser.open("http://127.0.0.1:%d/" % port)
        return
    try:
        server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    except OSError:
        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)   # Port belegt -> freien nehmen
    port = server.server_address[1]
    url = "http://127.0.0.1:%d/" % port
    print("Badge Studio läuft auf %s  (Fenster kann offen bleiben; beendet sich nach Schließen des Tabs)" % url)
    state["last_ping"] = time.time() + 30    # Zeit zum Öffnen des Browsers
    threading.Thread(target=watchdog, args=(server,), daemon=True).start()
    threading.Timer(0.3, webbrowser.open, args=(url,)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    server.server_close()


if __name__ == "__main__":
    if "--no-browser" in sys.argv:
        webbrowser.open = lambda *a, **k: None
    main()
