#!/usr/bin/env python3
"""
Badge Studio - Web-GUI fürs 11x44 LED-Badge mit Open-Source-Firmware: Videos/GIFs, Bilder, Text
und selbst gemalte Animationen in den Animationsspeicher (per Bluetooth).
Die Version für die Hersteller-Firmware liegt in legacy/gui.py.

Start: Doppelklick auf "Badge Studio.command" oder ./studio im Terminal
Öffnet automatisch den Browser. Läuft schon eine Instanz, wird nur ein neuer Tab geöffnet.
Der Server beendet sich selbst, wenn ~30 s lang kein Tab mehr offen ist.

Die Bildberechnung passiert im Browser (gui/app.js). Der Server dekodiert Videos und Bilder per ffmpeg in eine
kleine Graustufen-Arbeitsauflösung und schickt die fertigen 1-Bit-Frames an das Badge.
Animationen sammelt er in einer Liste (.cache/badge_list.json, Daten in .cache/list/), die als Ganzes in den
Animationsspeicher geht. Am Badge sind sie unter ANIMATION mit Namen einzeln wählbar.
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
import uuid
import webbrowser
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from badge import text as badge_text

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools"))
import anim_codec  # noqa: E402
import anim_upload  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
STATIC = os.path.join(HERE, "gui")
CACHE = os.path.join(os.path.dirname(HERE), ".cache")
DEFAULT_PORT = 8765
APP_ID = "badge-studio"
W, H = 44, 11
WORK_W = 128            # Arbeitsbreite der dekodierten Frames
IMAGE_WORK_W = 352      # Bilder: breiter, damit der Ausschnitt auch beim Zoomen scharf bleibt
MAX_WORK_FPS = 30.0
IDLE_EXIT_S = 30        # ohne Heartbeat so lange warten, bis der Server sich beendet
OS_MAX_FRAMES = 60000   # Open-Source-Firmware: Grenze ist der Speicher (240 KB), nicht die Bildzahl
VIDEO_EXT = (".mp4", ".mov", ".m4v", ".mkv", ".webm", ".avi", ".gif", ".mpg", ".mpeg", ".wmv")
IMAGE_EXT = (".png", ".jpg", ".jpeg", ".webp", ".bmp", ".tif", ".tiff")
MEDIA_EXT = VIDEO_EXT + IMAGE_EXT
LIST_FILE = os.path.join(CACHE, "badge_list.json")
LIST_DIR = os.path.join(CACHE, "list")
MAX_REPEAT = 999
STATIC_TYPES = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8",
                ".css": "text/css; charset=utf-8", ".svg": "image/svg+xml", ".png": "image/png"}

state = {
    "last_ping": time.time(),
    "send": {"state": "idle", "sent": 0, "total": 0, "message": ""},
}
lock = threading.Lock()
list_lock = threading.Lock()


# ---------------------------------------------------------------- Video/Bild dekodieren

def probe(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                          "stream=width,height,avg_frame_rate,r_frame_rate:format=duration",
                          "-of", "json", path], capture_output=True, text=True)
    if out.returncode != 0:
        raise ValueError("Kein Video/Bild oder unbekanntes Format: %s" % out.stderr.strip()[:200])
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
    image = path.lower().endswith(IMAGE_EXT)
    work_w = IMAGE_WORK_W if image else WORK_W
    key = hashlib.sha1(("%s|%d|%d|%d|%s" % (path, st.st_size, st.st_mtime_ns, work_w, MAX_WORK_FPS)).encode()).hexdigest()[:16]
    meta_file = os.path.join(CACHE, key + ".json")
    if os.path.exists(meta_file) and os.path.exists(os.path.join(CACHE, key + ".bin")):
        with open(meta_file) as f:
            return json.load(f)

    info = probe(path)
    # Bild: genau ein Frame, steht 1 s je Durchlauf (auf dem Badge bleibt es einfach stehen)
    fps = 1.0 if image else min(info["fps"], MAX_WORK_FPS)
    wh = max(2, round(work_w * info["h"] / info["w"] / 2) * 2)
    vf = "scale=%d:%d:flags=area,format=gray" % (work_w, wh)
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-vf", vf if image else "fps=%f,%s" % (fps, vf)]
                         + (["-frames:v", "1"] if image else []) + ["-f", "rawvideo", "-"], capture_output=True)
    if raw.returncode != 0 or not raw.stdout:
        raise ValueError("ffmpeg konnte die Datei nicht lesen: %s" % raw.stderr.decode(errors="replace")[:200])
    count = len(raw.stdout) // (work_w * wh)
    os.makedirs(CACHE, exist_ok=True)
    with open(os.path.join(CACHE, key + ".bin"), "wb") as f:
        f.write(raw.stdout[:count * work_w * wh])
    meta = {"id": key, "path": path, "name": os.path.basename(path), "w": work_w, "h": wh,
            "src_w": info["w"], "src_h": info["h"], "fps": fps, "count": count, "duration": count / fps,
            "image": image}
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


def list_media():
    folder = downloads_dir()
    out = []
    if not os.path.isdir(folder):
        return out
    for name in os.listdir(folder):
        p = os.path.join(folder, name)
        if name.lower().endswith(MEDIA_EXT) and os.path.isfile(p):
            st = os.stat(p)
            out.append({"name": name, "path": p, "size": st.st_size, "mtime": st.st_mtime})
    out.sort(key=lambda v: -v["mtime"])
    return out


# ---------------------------------------------------------------- Text (Badge-Schrift)

def render_text(s):
    """Text mit :icons: in der Schrift des Badges -> Liste von Spalten (Bit y = Zeile y).
    Volle 8-px-Spalten wie bei der Badge-Magic-App, die Effekte rechnen mit dieser Breite."""
    if not s:
        return []
    buf, cols8 = badge_text(s)
    out = []
    for c in range(cols8):
        chunk = buf[c * H:(c + 1) * H]
        for bit in range(8):
            out.append(sum(1 << y for y in range(H) if chunk[y] & (0x80 >> bit)))
    return out


def icon_names():
    from lednamebadge import SimpleTextAndIcons
    return sorted(SimpleTextAndIcons.bitmap_named)


# ---------------------------------------------------------------- Senden

def set_send(**kw):
    with lock:
        state["send"].update(kw)


DONE_MSG = {1: "Fertig – Startbild mit %d Bildern (%.1f KB) gespeichert. Erscheint beim nächsten Einschalten.",
            2: "Fertig – Ladebild mit %d Bildern (%.1f KB) gespeichert. Erscheint, wenn der Badge am USB "
               "eingeschaltet wird."}


def frames_to_cols(raw, n):
    """1-Byte-Pixel (Zeile für Zeile) -> je Frame 44 Spalten, Bit y = Zeile y"""
    cols = []
    for i in range(n):
        f = raw[i * W * H:(i + 1) * W * H]
        cols.append(tuple(sum(1 << y for y in range(H) if f[y * W + x]) for x in range(W)))
    return cols


def progress(done, total, kbs):
    set_send(sent=done, total=total, message="Übertrage %.1f / %.1f KB" % (done / 1024, total / 1024))


def send_worker_os(raw, n, frame_us, pin=None, target=1):
    """Start-/Ladebild (target 1/2) als ANIM v1, neues Protokoll."""
    try:
        bundle = anim_upload.build_bundle([(anim_codec.encode(frames_to_cols(raw, n), frame_us), 1)])
        cap = anim_upload.capacity(target)
        if len(bundle) > cap:
            raise ValueError("Zu groß: %.1f KB, Platz %.1f KB" % (len(bundle) / 1024, cap / 1024))
        set_send(message="Suche Badge per Bluetooth – am Badge BT-PAIRING wählen …")
        anim_upload.upload(bundle, pin=pin, timeout=60, log=lambda m: set_send(message=m), progress=progress,
                           target=target)
        set_send(state="done", message=DONE_MSG[target] % (n, len(bundle) / 1024))
    except Exception as e:  # noqa: BLE001 - Fehler sollen in der GUI landen
        set_send(state="error", message=str(e))


# ---------------------------------------------------------------- Liste für den Animationsspeicher

def anim_path(item_id):
    return os.path.join(LIST_DIR, item_id + ".anim")


def list_load():
    try:
        with open(LIST_FILE) as f:
            d = json.load(f)
    except (OSError, ValueError):
        d = {}
    items = [it for it in d.get("items", []) if os.path.exists(anim_path(it["id"]))]
    return {"items": items, "sent_crc": d.get("sent_crc")}


def list_save(d):
    os.makedirs(CACHE, exist_ok=True)
    tmp = LIST_FILE + ".tmp"
    with open(tmp, "w") as f:
        json.dump(d, f)
    os.replace(tmp, LIST_FILE)
    keep = {it["id"] + ".anim" for it in d["items"]}
    for name in os.listdir(LIST_DIR) if os.path.isdir(LIST_DIR) else []:
        if name not in keep:
            os.remove(os.path.join(LIST_DIR, name))


def bundle_size(lens):
    """Größe des Pakets (anim_upload.build_bundle) aus den Längen der Einträge"""
    off = 0
    for n in lens:
        off += (-off) % 4 + n
    return anim_upload.BUNDLE_HEAD.size + (anim_upload.ITEM.size + anim_upload.NAME_LEN) * len(lens) + off


def list_bundle(d):
    items = []
    for it in d["items"]:
        with open(anim_path(it["id"]), "rb") as f:
            items.append((f.read(), it["repeat"], it["name"]))
    return anim_upload.build_bundle(items) if items else b""


def list_info(d):
    b = list_bundle(d)
    crc = zlib.crc32(b) if b else None
    return {"items": d["items"], "bytes": len(b), "crc": crc, "synced": crc is not None and crc == d["sent_crc"]}


def parse_frames(body):
    raw = base64.b64decode(body["frames"])
    n = len(raw) // (W * H)
    if n < 1 or n > OS_MAX_FRAMES or len(raw) != n * W * H:
        raise ValueError("Ungültige Frame-Daten (%d Bytes)" % len(raw))
    frame_us = int(body["frame_us"])
    if not 1000 <= frame_us <= 60_000_000:
        raise ValueError("Ungültige Bilddauer")
    return raw, n, frame_us


def list_add(body):
    """Aktuelle Animation hinten anhängen oder einen Eintrag (replace = id) durch sie ersetzen."""
    raw, n, frame_us = parse_frames(body)
    cols = frames_to_cols(raw, n)
    data = anim_codec.encode(cols, frame_us)
    # Vorschaubild: das hellste von ein paar Bildern (das erste ist z. B. bei Lauftext leer)
    thumb = max((cols[i * n // 16] for i in range(min(16, n))), key=lambda c: sum(bin(v).count("1") for v in c))
    item = {"id": uuid.uuid4().hex, "name": anim_upload.badge_name(body.get("name") or ""), "repeat": 1,
            "frames": n, "frame_us": frame_us, "bytes": len(data), "thumb": list(thumb)}
    with list_lock:
        d = list_load()
        items = d["items"]
        replace = body.get("replace")
        if replace:
            k = next((i for i, it in enumerate(items) if it["id"] == replace), None)
            if k is None:
                raise ValueError("Eintrag nicht mehr in der Liste")
            item["repeat"] = items[k]["repeat"]
            item["name"] = item["name"] or items[k]["name"]
            items = items[:k] + [item] + items[k + 1:]
        else:
            if len(items) >= anim_upload.MAX_ITEMS:
                raise ValueError("Die Liste ist voll (%d Animationen)" % anim_upload.MAX_ITEMS)
            items = items + [item]
        size = bundle_size([it["bytes"] for it in items])
        if size > anim_upload.CAPACITY:
            raise ValueError("Passt nicht mehr: die Liste wäre %.1f KB groß, das Badge hat %.1f KB"
                             % (size / 1024, anim_upload.CAPACITY / 1024))
        os.makedirs(LIST_DIR, exist_ok=True)
        with open(anim_path(item["id"]), "wb") as f:
            f.write(data)
        d["items"] = items
        list_save(d)
        return list_info(d)


def list_edit(body):
    """Neue Reihenfolge, Namen und Wiederholungen; fehlende Einträge werden gelöscht."""
    with list_lock:
        d = list_load()
        old = {it["id"]: it for it in d["items"]}
        items = []
        for e in body.get("items", []):
            it = old.get(e.get("id"))
            if it is None or it in items:
                continue
            it["name"] = anim_upload.badge_name(e.get("name", it["name"]))
            it["repeat"] = max(1, min(MAX_REPEAT, int(e.get("repeat") or 1)))
            items.append(it)
        d["items"] = items
        list_save(d)
        return list_info(d)


class Conflict(anim_upload.UploadError):  # UploadError: kein Neuverbinden wie bei Verbindungsabbruch
    pass


def send_list_worker(pin, force):
    try:
        with list_lock:
            d = list_load()
            bundle = list_bundle(d)
        if not bundle:
            raise ValueError("Die Liste ist leer")
        crc = zlib.crc32(bundle)

        def check(st):
            # Auf dem Badge ist etwas, das nicht von hier kommt (Handy-App, anderer Rechner, ...)
            if not force and st["stored"] and st["stored"] not in (crc, d["sent_crc"]):
                raise Conflict()

        set_send(message="Suche Badge per Bluetooth – am Badge BT-PAIRING wählen …")
        anim_upload.upload(bundle, pin=pin, timeout=60, log=lambda m: set_send(message=m), progress=progress,
                           check=check)
        with list_lock:
            d2 = list_load()
            d2["sent_crc"] = crc
            list_save(d2)
        n = len(d["items"])
        set_send(state="done", message="Fertig – %d Animation%s (%.1f KB) auf dem Badge. Am Badge ANIMATION wählen."
                 % (n, "" if n == 1 else "en", len(bundle) / 1024))
    except Conflict:
        set_send(state="conflict", message="Auf dem Badge sind Animationen, die nicht aus dieser Liste stammen "
                 "(z. B. von der Handy-App oder einem anderen Rechner). Beim Senden werden sie ersetzt.")
    except Exception as e:  # noqa: BLE001
        set_send(state="error", message=str(e))


def check_pin(body):
    pin = str(body.get("pin") or "").strip() or None
    if pin and (len(pin) != 4 or not pin.isdigit()):
        raise ValueError("PIN muss 4 Ziffern haben (steht am Badge nach BT-PAIRING)")
    return pin


def check_target(body):
    target = int(body.get("target") or 0)
    if target not in anim_upload.TARGET_NAMES:
        raise ValueError("Unbekanntes Ziel")
    return target


def start_send(body):
    """target 0: die Liste in den Animationsspeicher, 1/2: frames als Start-/Ladebild"""
    with lock:
        if state["send"]["state"] == "sending":
            raise ValueError("Es läuft schon eine Übertragung")
    pin = check_pin(body)
    target = check_target(body)
    if not target:
        set_send(state="sending", sent=0, total=0, message="")
        threading.Thread(target=send_list_worker, args=(pin, bool(body.get("force"))), daemon=True).start()
        return
    raw, n, frame_us = parse_frames(body)
    set_send(state="sending", sent=0, total=0, message="Kodiere …")
    threading.Thread(target=send_worker_os, args=(raw, n, frame_us, pin, target), daemon=True).start()


def clear_worker(target, pin):
    try:
        set_send(message="Suche Badge per Bluetooth – am Badge BT-PAIRING wählen …")
        anim_upload.clear(target, pin=pin, timeout=60)
        set_send(state="done", message="%s zurückgesetzt, der Badge zeigt wieder das Standardbild."
                 % anim_upload.TARGET_NAMES[target])
    except Exception as e:  # noqa: BLE001
        set_send(state="error", message=str(e))


def start_clear(body):
    with lock:
        if state["send"]["state"] == "sending":
            raise ValueError("Es läuft schon eine Übertragung")
    target = check_target(body)
    if not target:
        raise ValueError("Nur Start- und Ladebild lassen sich zurücksetzen")
    pin = check_pin(body)
    set_send(state="sending", sent=0, total=0, message="")
    threading.Thread(target=clear_worker, args=(target, pin), daemon=True).start()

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
                    "app": APP_ID, "W": W, "H": H,
                    "os": {"max_frames": OS_MAX_FRAMES, "capacity": anim_upload.CAPACITY,
                           "sprite_capacity": anim_upload.SPRITE_CAPACITY}})
            if url == "/api/videos":
                return self._json(list_media())
            if url == "/api/icons":
                return self._json(icon_names())
            if url == "/api/list":
                with list_lock:
                    return self._json(list_info(list_load()))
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
            if url == "/api/text":
                return self._json({"cols": render_text(str(self._body().get("text", ""))[:2000])})
            if url == "/api/list/add":
                return self._json(list_add(self._body()))
            if url == "/api/list/edit":
                return self._json(list_edit(self._body()))
            if url == "/api/send":
                start_send(self._body())
                return self._json({"ok": True})
            if url == "/api/clear":
                start_clear(self._body())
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
