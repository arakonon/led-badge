'use strict';
// Badge Studio - die komplette Bildberechnung passiert hier im Browser.
// Gesendet werden genau die Bits, die die Vorschau zeigt.

const $ = (id) => document.getElementById(id);
const LED_COLORS = { red: '#ff3b30', green: '#30d158', blue: '#3a8bff', white: '#f2f2f2' };
const DEFAULTS = { fit: 'crop', cropY: 0.5, cropX: 0.5, zoom: 1, threshold: 128, invert: false, dither: false,
  mode: 'realtime', everyN: 10, speed: 'auto', color: 'red', brightness: 100, start: 0, end: null };

let CFG = null;          // Grenzen + Tempo-Modell vom Server
let V = null;            // geladenes Video {id, w, h, fps, count, duration, data}
let R = null;            // Ergebnis {indices, speed, n, frames, hist, warn, ...}
const S = { ...DEFAULTS };
let pos = 0, playing = true, acc = 0, lastT = 0;
let hoverIdx = null, dirty = true;

// ------------------------------------------------------------------ Hilfen
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
const de = (x, d = 1) => x.toFixed(d).replace('.', ',');
const badgeFps = (sp) => 1 / (CFG.tick_s * CFG.speed_ticks[sp]);
const frameDur = (sp) => CFG.tick_s * CFG.speed_ticks[sp];
function fmtTime(s) {
  const m = Math.floor(s / 60);
  return m + ':' + de(s - m * 60, 1).padStart(4, '0');
}
function parseTime(str) {
  let sec = 0;
  for (const part of String(str).trim().replace(',', '.').split(':')) {
    const v = parseFloat(part);
    if (Number.isNaN(v)) return null;
    sec = sec * 60 + v;
  }
  return sec;
}
const store = {
  get(k) { try { return JSON.parse(localStorage.getItem('badgeStudio:' + k)); } catch { return null; } },
  set(k, v) { try { localStorage.setItem('badgeStudio:' + k, JSON.stringify(v)); } catch { /* egal */ } },
};
async function api(path, body) {
  const r = await fetch(path, body === undefined ? {} : {
    method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  const j = await r.json();
  if (!r.ok || j.error) throw new Error(j.error || r.statusText);
  return j;
}

// ------------------------------------------------------------------ Geometrie: welcher Teil des Bildes wird genutzt
function srcRect() {
  const vw = V.w, vh = V.h, W = CFG.W, H = CFG.H;
  if (S.fit === 'stretch') return { x: 0, y: 0, w: vw, h: vh, dw: W, dx: 0 };
  if (S.fit === 'letterbox') {
    const dw = clamp(Math.round(H * (V.src_w / V.src_h)), 1, W);
    return { x: 0, y: 0, w: vw, h: vh, dw, dx: Math.floor((W - dw) / 2) };
  }
  // crop: größtes 4:1-Rechteck, durch Zoom verkleinert, per cropX/cropY verschoben
  let w = vw, h = vw * H / W;
  if (h > vh) { h = vh; w = vh * W / H; }
  w /= S.zoom; h /= S.zoom;
  return { x: (vw - w) * S.cropX, y: (vh - h) * S.cropY, w, h, dw: W, dx: 0 };
}

// Flächenmittel-Gewichte für eine Achse: pro Zielpixel Liste [quellIndex, gewicht]
function axisWeights(start, len, n, max) {
  const out = [];
  const step = len / n;
  for (let i = 0; i < n; i++) {
    const a = start + i * step, b = a + step, ws = [];
    for (let k = Math.floor(a); k < Math.ceil(b); k++) {
      const w = Math.min(b, k + 1) - Math.max(a, k);
      if (w > 1e-6) ws.push([clamp(k, 0, max - 1), w]);
    }
    out.push(ws);
  }
  return out;
}

function resample(idx, rect, wx, wy, out) {
  const off = idx * V.w * V.h, d = V.data, vw = V.w;
  for (let y = 0; y < CFG.H; y++) {
    const wyy = wy[y];
    for (let x = 0; x < rect.dw; x++) {
      const wxx = wx[x];
      let acc = 0, ws = 0;
      for (let j = 0; j < wyy.length; j++) {
        const row = off + wyy[j][0] * vw, fy = wyy[j][1];
        for (let i = 0; i < wxx.length; i++) {
          const f = fy * wxx[i][1];
          acc += d[row + wxx[i][0]] * f; ws += f;
        }
      }
      out[y * rect.dw + x] = acc / ws;
    }
  }
}

function binarize(gray, rect, bits, base, thr = S.threshold) {
  const W = CFG.W, H = CFG.H, dw = rect.dw;
  if (!S.dither) {
    for (let y = 0; y < H; y++)
      for (let x = 0; x < dw; x++)
        bits[base + y * W + rect.dx + x] = ((gray[y * dw + x] >= thr) !== S.invert) ? 1 : 0;
    return;
  }
  // Floyd-Steinberg auf der (ggf. invertierten) Graustufe
  const g = Float32Array.from(gray, (v) => (S.invert ? 255 - v : v));
  for (let y = 0; y < H; y++)
    for (let x = 0; x < dw; x++) {
      const i = y * dw + x, v = g[i], on = v >= thr, err = v - (on ? 255 : 0);
      bits[base + y * W + rect.dx + x] = on ? 1 : 0;
      if (x + 1 < dw) g[i + 1] += err * 7 / 16;
      if (y + 1 < H) {
        if (x > 0) g[i + dw - 1] += err * 3 / 16;
        g[i + dw] += err * 5 / 16;
        if (x + 1 < dw) g[i + dw + 1] += err * 1 / 16;
      }
    }
}

// ------------------------------------------------------------------ Bildauswahl (wie video.py)
function selection() {
  const fps = V.fps, MAX = CFG.max_frames;
  const s0 = clamp(Math.round(S.start * fps), 0, V.count - 1);
  const s1 = clamp(Math.round((S.end ?? V.duration) * fps), s0 + 1, V.count);
  const srcFrames = s1 - s0;
  const speeds = S.speed === 'auto' ? [8, 7, 6, 5, 4, 3, 2, 1] : [+S.speed];
  let sp = speeds[0], n = 1, step = null, warn = '';

  if (S.mode === 'realtime') {
    let found = false;
    for (const s of speeds) {
      const k = Math.max(1, Math.round(fps / badgeFps(s)));
      if (srcFrames / k <= MAX) { sp = s; n = k; found = true; break; }
    }
    if (!found) {
      sp = speeds[speeds.length - 1]; n = Math.max(1, Math.round(fps / badgeFps(sp)));
      warn = 'Bereich zu lang für Echtzeit' + (S.speed === 'auto' ? '' : ' bei Tempo ' + sp) +
        ' – es passen nur ' + de(MAX * n / fps) + ' s, der Rest wird abgeschnitten.';
    }
  } else if (S.mode === 'all') {
    n = Math.max(1, Math.ceil(srcFrames / MAX));
  } else if (S.mode === 'every') {
    n = S.everyN;
    if (S.speed === 'auto') {
      // Tempo, das der Originalgeschwindigkeit (fps / N) am nächsten kommt
      const target = fps / n;
      sp = speeds.reduce((best, s) =>
        Math.abs(Math.log(badgeFps(s) / target)) < Math.abs(Math.log(badgeFps(best) / target)) ? s : best);
    }
  } else {
    step = fps / badgeFps(sp);   // flüssig: Abtastung im Badge-Takt
  }

  const indices = [];
  if (step) {
    for (let k = 0; k < MAX; k++) {
      const i = s0 + Math.floor(k * step + 1e-9);
      if (i >= s1) break;
      indices.push(i);
    }
  } else {
    for (let i = s0; i < s1 && indices.length < MAX; i += n) indices.push(i);
  }
  const usedEnd = indices.length ? indices[indices.length - 1] + (step || n) : s1;
  if (!warn && usedEnd < s1 - 0.5)
    warn = 'Es passen nur ' + de((usedEnd - s0) / fps) + ' s von ' + de(srcFrames / fps) +
      ' s – der Bereich wird ab ' + fmtTime(usedEnd / fps) + ' abgeschnitten.' +
      (S.mode === 'smooth' || S.mode === 'every' ? ' Für alles: Modus „Alles“ oder „Echtzeit“.' : '');
  return { indices, speed: sp, n, step, warn, s0, s1, usedEnd: Math.min(usedEnd, s1) };
}

// ------------------------------------------------------------------ Berechnen
function compute() {
  if (!V || !CFG) return;
  const sel = selection(), rect = srcRect();
  const wx = axisWeights(rect.x, rect.w, rect.dw, V.w), wy = axisWeights(rect.y, rect.h, CFG.H, V.h);
  const n = sel.indices.length, px = CFG.W * CFG.H;
  const frames = new Uint8Array(n * px), gray = new Float32Array(rect.dw * CFG.H), hist = new Uint32Array(64);
  for (let k = 0; k < n; k++) {
    resample(sel.indices[k], rect, wx, wy, gray);
    for (const v of gray) hist[Math.min(63, v >> 2)]++;
    binarize(gray, rect, frames, k * px);
  }
  R = { ...sel, count: n, frames, hist, rect, wx, wy };
  if (pos >= n) pos = 0;
  persist();
  dirty = true;
  renderStatic();
}
let computeQueued = false;
function scheduleCompute() {
  if (computeQueued) return;
  computeQueued = true;
  requestAnimationFrame(() => { computeQueued = false; compute(); });
}

// ------------------------------------------------------------------ Zeichnen: Quelle
const srcCanvas = $('srcCanvas'), srcCtx = srcCanvas.getContext('2d');
const frameCanvas = document.createElement('canvas'), frameCtx = frameCanvas.getContext('2d');
let frameImg = null;
const SRC_SCALE = 5;

function drawSource() {
  if (!V || !R) return;
  const idx = hoverIdx ?? R.indices[pos] ?? R.s0;
  const vw = V.w, vh = V.h, d = V.data, off = idx * vw * vh;
  if (!frameImg || frameImg.width !== vw) { frameCanvas.width = vw; frameCanvas.height = vh; frameImg = frameCtx.createImageData(vw, vh); }
  const p = frameImg.data;
  for (let i = 0; i < vw * vh; i++) { const v = d[off + i]; p[i * 4] = p[i * 4 + 1] = p[i * 4 + 2] = v; p[i * 4 + 3] = 255; }
  frameCtx.putImageData(frameImg, 0, 0);

  if (S.fit !== 'crop') return drawBadgeShaped(idx);
  const cw = srcCanvas.width, ch = srcCanvas.height, sx = cw / vw, sy = ch / vh;
  srcCtx.imageSmoothingEnabled = true;
  srcCtx.drawImage(frameCanvas, 0, 0, cw, ch);
  const accent = LED_COLORS[S.color], r = R.rect;
  const rx = r.x * sx, ry = r.y * sy, rw = r.w * sx, rh = r.h * sy;

  // außerhalb abdunkeln
  srcCtx.fillStyle = 'rgba(0,0,0,.62)';
  srcCtx.beginPath(); srcCtx.rect(0, 0, cw, ch); srcCtx.rect(rx, ry, rw, rh); srcCtx.fill('evenodd');
  // LED-Raster im genutzten Bereich
  srcCtx.strokeStyle = 'rgba(255,255,255,.13)'; srcCtx.lineWidth = 1;
  srcCtx.beginPath();
  for (let i = 1; i < r.dw; i++) { const x = rx + rw * i / r.dw; srcCtx.moveTo(x, ry); srcCtx.lineTo(x, ry + rh); }
  for (let j = 1; j < CFG.H; j++) { const y = ry + rh * j / CFG.H; srcCtx.moveTo(rx, y); srcCtx.lineTo(rx + rw, y); }
  srcCtx.stroke();
  // Rahmen
  srcCtx.strokeStyle = accent; srcCtx.lineWidth = 3; srcCtx.shadowColor = accent; srcCtx.shadowBlur = 12;
  srcCtx.strokeRect(rx + 1.5, ry + 1.5, rw - 3, rh - 3); srcCtx.shadowBlur = 0;
  // Beschriftung
  const label = 'Ausschnitt → 44×11';
  srcCtx.font = '600 ' + (13 * SRC_SCALE / 4) + 'px -apple-system, sans-serif';
  const tw = srcCtx.measureText(label).width + 16, ty = ry > 30 ? ry - 30 : Math.min(ch - 28, ry + rh + 6);
  srcCtx.fillStyle = 'rgba(0,0,0,.75)'; srcCtx.fillRect(rx, ty, tw, 24);
  srcCtx.fillStyle = '#fff'; srcCtx.fillText(label, rx + 8, ty + 17);
  // Zeitstempel
  const ts = fmtTime(idx / V.fps) + (hoverIdx != null ? '  (Zeitleiste)' : '');
  srcCtx.fillStyle = 'rgba(0,0,0,.7)'; srcCtx.fillRect(cw - 150, ch - 30, 144, 24);
  srcCtx.fillStyle = '#ddd'; srcCtx.fillText(ts, cw - 142, ch - 13);
}

// Strecken/Ganz: Bild so zeigen, wie es auf dem Badge (44x11, also 4:1) landet
function drawBadgeShaped(idx) {
  const cw = srcCanvas.width, ch = srcCanvas.height, r = R.rect, accent = LED_COLORS[S.color];
  const col = cw / CFG.W, x0 = r.dx * col, w = r.dw * col;
  srcCtx.fillStyle = '#000'; srcCtx.fillRect(0, 0, cw, ch);
  srcCtx.imageSmoothingEnabled = true;
  srcCtx.drawImage(frameCanvas, 0, 0, V.w, V.h, x0, 0, w, ch);
  // ungenutzte Ränder (Ganz) dezent schraffieren
  if (r.dw < CFG.W) {
    srcCtx.fillStyle = 'rgba(255,255,255,.04)';
    for (const [a, b] of [[0, x0], [x0 + w, cw]])
      for (let x = a - ch; x < b; x += 14) {
        srcCtx.save(); srcCtx.beginPath(); srcCtx.rect(a, 0, b - a, ch); srcCtx.clip();
        srcCtx.beginPath(); srcCtx.moveTo(x, ch); srcCtx.lineTo(x + ch, 0); srcCtx.lineTo(x + ch + 5, 0); srcCtx.lineTo(x + 5, ch);
        srcCtx.fill(); srcCtx.restore();
      }
  }
  // LED-Raster über die ganze Badge-Fläche
  srcCtx.strokeStyle = 'rgba(255,255,255,.13)'; srcCtx.lineWidth = 1;
  srcCtx.beginPath();
  for (let i = 1; i < CFG.W; i++) { const x = cw * i / CFG.W; srcCtx.moveTo(x, 0); srcCtx.lineTo(x, ch); }
  for (let j = 1; j < CFG.H; j++) { const y = ch * j / CFG.H; srcCtx.moveTo(0, y); srcCtx.lineTo(cw, y); }
  srcCtx.stroke();
  // genutzter Bereich
  srcCtx.strokeStyle = accent; srcCtx.lineWidth = 3; srcCtx.shadowColor = accent; srcCtx.shadowBlur = 12;
  srcCtx.strokeRect(x0 + 1.5, 1.5, w - 3, ch - 3); srcCtx.shadowBlur = 0;
  // Beschriftung
  const squeeze = (V.src_w / V.src_h) / (CFG.W / CFG.H);
  const label = S.fit === 'stretch'
    ? 'gestreckt auf 44×11 – ' + de(1 / squeeze, 1) + '× in die Breite gezogen'
    : 'ganzes Bild – ' + r.dw + '×11 LEDs mittig, Rest bleibt dunkel';
  srcCtx.font = '600 15px -apple-system, sans-serif';
  srcCtx.fillStyle = 'rgba(0,0,0,.75)'; srcCtx.fillRect(6, 6, srcCtx.measureText(label).width + 16, 24);
  srcCtx.fillStyle = '#fff'; srcCtx.fillText(label, 14, 23);
  const ts = fmtTime(idx / V.fps) + (hoverIdx != null ? '  (Zeitleiste)' : '');
  srcCtx.fillStyle = 'rgba(0,0,0,.75)'; srcCtx.fillRect(cw - 150, ch - 30, 144, 24);
  srcCtx.fillStyle = '#ddd'; srcCtx.fillText(ts, cw - 142, ch - 13);
}

// Bühne: Ausschnitt = Originalformat, Strecken/Ganz = Badge-Format 4:1
function layoutStage() {
  if (!V) return;
  const badge = S.fit !== 'crop';
  const cw = V.w * SRC_SCALE, ch = badge ? Math.round(cw * CFG.H / CFG.W) : V.h * SRC_SCALE;
  if (srcCanvas.width !== cw || srcCanvas.height !== ch) { srcCanvas.width = cw; srcCanvas.height = ch; }
  $('stage').style.aspectRatio = badge ? CFG.W + ' / ' + CFG.H : V.src_w + ' / ' + V.src_h;
  srcCanvas.style.cursor = badge ? 'default' : '';
  dirty = true;
}

// Ziehen/Zoomen im Quellbild
let drag = null;
function canvasToFrame(e) {
  const b = srcCanvas.getBoundingClientRect();
  return { x: (e.clientX - b.left) / b.width * V.w, y: (e.clientY - b.top) / b.height * V.h };
}
function centerCropAt(cx, cy) {
  const r = srcRect();
  S.cropX = V.w - r.w > 0.01 ? clamp((cx - r.w / 2) / (V.w - r.w), 0, 1) : 0.5;
  S.cropY = V.h - r.h > 0.01 ? clamp((cy - r.h / 2) / (V.h - r.h), 0, 1) : 0.5;
}
srcCanvas.addEventListener('pointerdown', (e) => {
  if (!V || S.fit !== 'crop') return;
  const p = canvasToFrame(e), r = srcRect();
  drag = { dx: p.x - (r.x + r.w / 2), dy: p.y - (r.y + r.h / 2) };
  if (p.x < r.x || p.x > r.x + r.w || p.y < r.y || p.y > r.y + r.h) drag = { dx: 0, dy: 0 };
  srcCanvas.setPointerCapture(e.pointerId); srcCanvas.classList.add('dragging');
  centerCropAt(p.x - drag.dx, p.y - drag.dy); syncControls(); scheduleCompute();
});
srcCanvas.addEventListener('pointermove', (e) => {
  if (!drag) return;
  const p = canvasToFrame(e);
  centerCropAt(p.x - drag.dx, p.y - drag.dy); syncControls(); scheduleCompute();
});
srcCanvas.addEventListener('pointerup', () => { drag = null; srcCanvas.classList.remove('dragging'); });
srcCanvas.addEventListener('wheel', (e) => {
  if (!V || S.fit !== 'crop') return;
  e.preventDefault();
  const r = srcRect(), cx = r.x + r.w / 2, cy = r.y + r.h / 2;
  S.zoom = clamp(S.zoom * Math.exp(-e.deltaY * 0.0015), 1, 4);
  centerCropAt(cx, cy); syncControls(); scheduleCompute();
}, { passive: false });

// ------------------------------------------------------------------ Zeichnen: LEDs
const ledCanvas = $('ledCanvas'), ledCtx = ledCanvas.getContext('2d');
let sprites = null;
function makeSprites() {
  const dpr = window.devicePixelRatio || 1;
  const pitch = Math.max(8, Math.floor(ledCanvas.clientWidth * dpr / CFG.W));
  ledCanvas.width = pitch * CFG.W; ledCanvas.height = pitch * CFG.H;
  const mk = (on) => {
    const c = document.createElement('canvas'); c.width = c.height = pitch;
    const g = c.getContext('2d'), r = pitch * 0.36, m = pitch / 2;
    if (on) {
      const a = { 25: 0.5, 50: 0.7, 75: 0.85, 100: 1 }[S.brightness] || 1;
      const col = LED_COLORS[S.color];
      g.globalAlpha = a;
      const glow = g.createRadialGradient(m, m, 0, m, m, pitch * 0.62);
      glow.addColorStop(0, col + 'aa'); glow.addColorStop(1, col + '00');
      g.fillStyle = glow; g.fillRect(0, 0, pitch, pitch);
      const core = g.createRadialGradient(m - r * 0.3, m - r * 0.3, 0, m, m, r);
      core.addColorStop(0, '#ffffff'); core.addColorStop(0.35, col); core.addColorStop(1, col);
      g.fillStyle = core;
    } else {
      g.fillStyle = '#1a1a1c';
    }
    g.beginPath(); g.arc(m, m, r, 0, Math.PI * 2); g.fill();
    return c;
  };
  sprites = { on: mk(true), off: mk(false), pitch };
}
function drawLeds() {
  if (!R || !sprites) return;
  const { pitch } = sprites, W = CFG.W, px = W * CFG.H, base = pos * px;
  ledCtx.fillStyle = '#050505'; ledCtx.fillRect(0, 0, ledCanvas.width, ledCanvas.height);
  for (let y = 0; y < CFG.H; y++)
    for (let x = 0; x < W; x++)
      ledCtx.drawImage(R.count && R.frames[base + y * W + x] ? sprites.on : sprites.off, x * pitch, y * pitch);
}

// ------------------------------------------------------------------ Zeichnen: Zeitleiste
const tl = $('tlCanvas'), tlCtx = tl.getContext('2d');
let tlDrag = null;
function tlX(t) { return 12 + (tl.width - 24) * t / V.duration; }
function tlT(x) { return clamp((x - 12) / (tl.width - 24) * V.duration, 0, V.duration); }
function drawTimeline() {
  if (!V || !R) return;
  const dpr = window.devicePixelRatio || 1;
  if (tl.width !== Math.round(tl.clientWidth * dpr)) { tl.width = Math.round(tl.clientWidth * dpr); tl.height = Math.round(64 * dpr); }
  const w = tl.width, h = tl.height, accent = LED_COLORS[S.color];
  tlCtx.clearRect(0, 0, w, h);
  tlCtx.fillStyle = '#0f1216'; tlCtx.fillRect(0, 0, w, h);
  const xs = tlX(S.start), xe = tlX(S.end ?? V.duration), xu = tlX(R.usedEnd / V.fps);
  // genutzter / abgeschnittener Bereich
  tlCtx.fillStyle = accent + '2a'; tlCtx.fillRect(xs, 6 * dpr, xu - xs, h - 22 * dpr);
  if (xe > xu + 1) {
    tlCtx.fillStyle = 'rgba(255,176,32,.12)'; tlCtx.fillRect(xu, 6 * dpr, xe - xu, h - 22 * dpr);
  }
  // Striche für übernommene Bilder
  tlCtx.fillStyle = accent; tlCtx.globalAlpha = 0.75;
  for (const i of R.indices) tlCtx.fillRect(Math.round(tlX(i / V.fps)), 14 * dpr, Math.max(1, dpr), h - 38 * dpr);
  tlCtx.globalAlpha = 1;
  // Griffe
  for (const x of [xs, xe]) {
    tlCtx.fillStyle = '#fff'; tlCtx.fillRect(x - 2 * dpr, 4 * dpr, 4 * dpr, h - 18 * dpr);
    tlCtx.fillStyle = accent; tlCtx.fillRect(x - 5 * dpr, 4 * dpr, 10 * dpr, 6 * dpr);
  }
  // Abspielkopf / Hover
  const cur = hoverIdx ?? R.indices[pos];
  if (cur != null) {
    const x = tlX(cur / V.fps);
    tlCtx.fillStyle = hoverIdx != null ? '#ffffffaa' : '#fff';
    tlCtx.fillRect(x - dpr / 2, 2 * dpr, Math.max(1, dpr), h - 14 * dpr);
  }
  // Zeitachse
  tlCtx.fillStyle = '#8b95a3'; tlCtx.font = (10 * dpr) + 'px -apple-system, sans-serif';
  const steps = 6;
  for (let k = 0; k <= steps; k++) {
    const t = V.duration * k / steps, x = tlX(t);
    tlCtx.textAlign = k === 0 ? 'left' : k === steps ? 'right' : 'center';
    tlCtx.fillText(fmtTime(t), x, h - 3 * dpr);
  }
  tlCtx.textAlign = 'left';
}
function tlPointer(e) {
  const b = tl.getBoundingClientRect();
  return (e.clientX - b.left) * (tl.width / b.width);
}
tl.addEventListener('pointerdown', (e) => {
  if (!V) return;
  const x = tlPointer(e), dpr = window.devicePixelRatio || 1;
  const xs = tlX(S.start), xe = tlX(S.end ?? V.duration);
  if (Math.abs(x - xs) < 10 * dpr) tlDrag = 'start';
  else if (Math.abs(x - xe) < 10 * dpr) tlDrag = 'end';
  else {
    // auf nächstes übernommenes Bild springen
    const t = tlT(x) * V.fps;
    let best = 0;
    R.indices.forEach((i, k) => { if (Math.abs(i - t) < Math.abs(R.indices[best] - t)) best = k; });
    pos = best; setPlaying(false); dirty = true;
  }
  if (tlDrag) tl.setPointerCapture(e.pointerId);
});
tl.addEventListener('pointermove', (e) => {
  if (!V) return;
  const x = tlPointer(e), t = tlT(x);
  if (tlDrag === 'start') { S.start = Math.min(t, (S.end ?? V.duration) - 0.2); syncControls(); scheduleCompute(); }
  else if (tlDrag === 'end') { S.end = Math.max(t, S.start + 0.2); syncControls(); scheduleCompute(); }
  hoverIdx = clamp(Math.round(t * V.fps), 0, V.count - 1); dirty = true;
});
tl.addEventListener('pointerup', () => { tlDrag = null; });
tl.addEventListener('pointerleave', () => { if (!tlDrag) { hoverIdx = null; dirty = true; } });

// ------------------------------------------------------------------ Infos
function renderStatic() {
  if (!R) return;
  const sp = R.speed, n = R.count, dur = n * frameDur(sp), src = (R.usedEnd - R.s0) / V.fps;
  const factor = src / dur;
  const stats = [
    ['Bilder', n + ' / ' + CFG.max_frames],
    ['Tempo', sp + ' · ' + de(badgeFps(sp)) + ' B/s'],
    ['Auf dem Badge', fmtTime(dur)],
    ['Original-Bereich', fmtTime(src)],
    [R.step ? 'Abtastung' : 'Jedes N-te', R.step ? 'alle ' + de(R.step) + ' Bilder' : (R.n ? 'jedes ' + R.n + '.' : '–')],
    ['Geschwindigkeit', Math.abs(factor - 1) < 0.03 ? 'Echtzeit' : (factor > 1 ? de(factor) + '× schneller' : de(1 / factor) + '× langsamer')],
  ];
  $('stats').innerHTML = stats.map(([k, v]) => '<div class="stat"><b>' + v + '</b><span>' + k + '</span></div>').join('');
  const msgs = Math.ceil(n / CFG.frames_per_msg);
  $('memLabel').textContent = n + ' Bilder · ' + msgs + '/' + CFG.max_messages + ' Nachrichten · ' +
    de((64 + n * 66) / 1024) + ' KB';
  $('membar').innerHTML = Array.from({ length: CFG.max_messages }, (_, i) =>
    '<div><i style="width:' + (100 * clamp(n - i * CFG.frames_per_msg, 0, CFG.frames_per_msg) / CFG.frames_per_msg) + '%"></i></div>').join('');
  $('warn').textContent = R.warn; $('warn').classList.toggle('hidden', !R.warn);
  if (S.mode === 'every') {
    const target = V.fps / R.n, have = badgeFps(sp), f = target / have;
    let txt = 'Original: ' + de(V.fps) + ' B/s ÷ ' + R.n + ' = ' + de(target) + ' B/s nötig für Echtzeit. ';
    txt += 'Tempo ' + sp + ' zeigt ' + de(have) + ' B/s → ' +
      (Math.abs(f - 1) < 0.03 ? 'praktisch Echtzeit.' : f > 1 ? de(f, 2) + '× langsamer als das Original.' : de(1 / f, 2) + '× schneller als das Original.');
    if (target > badgeFps(8) * 1.03) txt += ' Schneller als ' + de(badgeFps(8)) + ' B/s kann das Badge nicht – größeres N wählen.';
    if (S.speed !== 'auto') txt += ' (Tempo „Automatisch“ wählt das passendste.)';
    $('everyHint').textContent = txt;
  }
  $('frameSlider').max = Math.max(0, n - 1);
  $('srcInfo').textContent = V.name + ' · ' + V.src_w + '×' + V.src_h + ' · ' + de(V.fps) + ' fps · ' + fmtTime(V.duration);
  drawHist();
  dirty = true;
}
function drawHist() {
  const c = $('histCanvas'), g = c.getContext('2d'), dpr = window.devicePixelRatio || 1;
  c.width = c.clientWidth * dpr; c.height = 40 * dpr;
  g.clearRect(0, 0, c.width, c.height);
  if (!R) return;
  const max = Math.max(1, ...Array.from(R.hist).map((v) => Math.log1p(v)));
  const bw = c.width / 64;
  for (let i = 0; i < 64; i++) {
    const v = Math.log1p(R.hist[i]) / max * (c.height - 4);
    const on = ((i * 4 >= S.threshold) !== S.invert);
    g.fillStyle = on ? LED_COLORS[S.color] : '#3a4350';
    g.fillRect(i * bw + 1, c.height - v, bw - 2, v);
  }
  const tx = S.threshold / 256 * c.width;
  g.fillStyle = '#fff'; g.fillRect(tx - dpr / 2, 0, dpr, c.height);
}

// ------------------------------------------------------------------ Schwellen-Vergleich (aktuelles Bild, 5 Schwellen)
const THR_STEPS = [-64, -32, 0, 32, 64];
function thrValues() { return THR_STEPS.map((d) => clamp(S.threshold + d, 1, 255)); }
function initThrStrip() {
  $('thrStrip').innerHTML = THR_STEPS.map((_, k) =>
    '<button data-k="' + k + '"><canvas width="132" height="33"></canvas><span></span></button>').join('');
  $('thrStrip').addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b) return;
    S.threshold = thrValues()[+b.dataset.k]; syncControls(); scheduleCompute();
  });
}
function drawThrStrip() {
  if (!R || !R.count) return;
  const idx = hoverIdx ?? R.indices[pos], r = R.rect, W = CFG.W, H = CFG.H;
  const gray = new Float32Array(r.dw * H), bits = new Uint8Array(W * H);
  resample(idx, r, R.wx, R.wy, gray);
  const col = LED_COLORS[S.color];
  $('thrStrip').querySelectorAll('button').forEach((b, k) => {
    const thr = thrValues()[k], c = b.querySelector('canvas'), g = c.getContext('2d'), p = c.width / W;
    bits.fill(0); binarize(gray, r, bits, 0, thr);
    g.fillStyle = '#050505'; g.fillRect(0, 0, c.width, c.height);
    for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
      g.fillStyle = bits[y * W + x] ? col : '#1c1c1e';
      g.fillRect(x * p + 0.4, y * p + 0.4, p - 0.8, p - 0.8);
    }
    b.querySelector('span').textContent = Math.round(thr / 255 * 100) + ' %';
    b.classList.toggle('on', thr === S.threshold);
  });
}

// ------------------------------------------------------------------ Abspielen
function setPlaying(p) { playing = p; $('playBtn').textContent = p ? '⏸' : '▶'; acc = 0; }
function loop(t) {
  const dt = lastT ? (t - lastT) / 1000 : 0; lastT = t;
  if (R && R.count && playing) {
    acc += dt;
    const fd = frameDur(R.speed);
    while (acc >= fd) { acc -= fd; pos = (pos + 1) % R.count; dirty = true; }
  }
  if (dirty && R) {
    dirty = false;
    drawLeds(); drawSource(); drawTimeline(); drawThrStrip();
    $('frameSlider').value = pos;
    $('frameLabel').textContent = (R.count ? pos + 1 : 0) + ' / ' + R.count;
  }
  requestAnimationFrame(loop);
}

// ------------------------------------------------------------------ Bedienelemente
function syncControls() {
  for (const seg of ['fitSeg', 'modeSeg', 'brightSeg'])
    $(seg).querySelectorAll('button').forEach((b) => {
      const key = { fitSeg: 'fit', modeSeg: 'mode', brightSeg: 'brightness' }[seg];
      b.classList.toggle('on', String(S[key]) === b.dataset.v);
    });
  $('colorSw').querySelectorAll('button').forEach((b) => b.classList.toggle('on', b.dataset.v === S.color));
  for (const [id, fmt] of [['cropY', (v) => Math.round(v * 100) + '%'], ['cropX', (v) => Math.round(v * 100) + '%'],
    ['zoom', (v) => de(v, 2) + '×'], ['threshold', (v) => Math.round(v / 255 * 100) + ' %'], ['everyN', (v) => String(v)]]) {
    $(id).value = S[id === 'everyN' ? 'everyN' : id];
    $(id + 'Out').textContent = fmt(S[id]);
  }
  $('invert').checked = S.invert; $('dither').checked = S.dither;
  $('speedSel').value = String(S.speed);
  document.querySelectorAll('[data-show]').forEach((el) => el.classList.toggle('hidden', el.dataset.show !== S.fit));
  document.querySelectorAll('[data-mode]').forEach((el) => el.classList.toggle('hidden', el.dataset.mode !== S.mode));
  $('stageHint').classList.toggle('hidden', S.fit !== 'crop');
  layoutStage();
  if (V) {
    if (document.activeElement !== $('startIn')) $('startIn').value = fmtTime(S.start);
    if (document.activeElement !== $('endIn')) $('endIn').value = fmtTime(S.end ?? V.duration);
  }
  document.documentElement.style.setProperty('--accent', LED_COLORS[S.color]);
  document.documentElement.style.setProperty('--accent-soft', LED_COLORS[S.color] + '2e');
}
function bindSeg(id, key, cast = (v) => v) {
  $(id).addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b) return;
    S[key] = cast(b.dataset.v); syncControls();
    if (key === 'brightness') makeSprites();
    scheduleCompute();
  });
}
function bindRange(id, cast = parseFloat) {
  $(id).addEventListener('input', () => { S[id] = cast($(id).value); syncControls(); scheduleCompute(); });
}
function persist() {
  if (!V) return;
  const { color, ...rest } = S;
  store.set('video:' + V.path, rest);
  store.set('color', color);
  store.set('last', V.path);
}

function initControls() {
  bindSeg('fitSeg', 'fit'); bindSeg('modeSeg', 'mode'); bindSeg('brightSeg', 'brightness', Number);
  ['cropY', 'cropX', 'zoom'].forEach((id) => bindRange(id));
  bindRange('threshold', (v) => parseInt(v, 10)); bindRange('everyN', (v) => parseInt(v, 10));
  $('invert').addEventListener('change', () => { S.invert = $('invert').checked; scheduleCompute(); });
  $('dither').addEventListener('change', () => { S.dither = $('dither').checked; scheduleCompute(); });
  const sel = $('speedSel');
  sel.innerHTML = '<option value="auto">Automatisch</option>' + [8, 7, 6, 5, 4, 3, 2, 1].map((s) =>
    '<option value="' + s + '">' + s + ' · ' + de(badgeFps(s)) + ' Bilder/s</option>').join('');
  sel.addEventListener('change', () => { S.speed = sel.value === 'auto' ? 'auto' : +sel.value; scheduleCompute(); });
  $('colorSw').addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b) return;
    S.color = b.dataset.v; syncControls(); makeSprites(); persist(); drawHist(); dirty = true; drawLogo();
  });
  for (const [id, key] of [['startIn', 'start'], ['endIn', 'end']]) {
    $(id).addEventListener('change', () => {
      const t = parseTime($(id).value);
      if (t != null && V) {
        if (key === 'start') S.start = clamp(t, 0, (S.end ?? V.duration) - 0.2);
        else S.end = clamp(t, S.start + 0.2, V.duration);
      }
      syncControls(); scheduleCompute();
    });
  }
  $('fullRangeBtn').addEventListener('click', () => { if (!V) return; S.start = 0; S.end = V.duration; syncControls(); scheduleCompute(); });
  $('playBtn').addEventListener('click', () => setPlaying(!playing));
  $('prevBtn').addEventListener('click', () => step(-1));
  $('nextBtn').addEventListener('click', () => step(1));
  $('frameSlider').addEventListener('input', () => { pos = +$('frameSlider').value; setPlaying(false); dirty = true; });
  document.addEventListener('keydown', (e) => {
    if (e.target.matches('input[type=text], select')) return;
    if (e.code === 'Space') { e.preventDefault(); setPlaying(!playing); }
    if (e.code === 'ArrowLeft') step(-1);
    if (e.code === 'ArrowRight') step(1);
  });
  $('sendUsb').addEventListener('click', () => send('usb'));
  $('sendBle').addEventListener('click', () => send('ble'));
  $('loadBtn').addEventListener('click', () => {
    const p = $('pathInput').value.trim() || $('videoSelect').value;
    if (p) loadVideo(p);
  });
  $('videoSelect').addEventListener('change', () => { if ($('videoSelect').value) loadVideo($('videoSelect').value); });
  $('pathInput').addEventListener('keydown', (e) => { if (e.key === 'Enter') $('loadBtn').click(); });
  window.addEventListener('resize', () => { if (CFG) { makeSprites(); dirty = true; drawHist(); } });
}
function step(d) { if (!R || !R.count) return; setPlaying(false); pos = (pos + d + R.count) % R.count; dirty = true; }

// ------------------------------------------------------------------ Laden
async function loadVideo(path) {
  $('loading').classList.remove('hidden'); $('empty').classList.add('hidden');
  try {
    const meta = await api('/api/load', { path });
    const buf = await (await fetch('/api/frames/' + meta.id)).arrayBuffer();
    V = { ...meta, data: new Uint8Array(buf) };
    Object.assign(S, DEFAULTS, store.get('video:' + V.path) || {}, { color: store.get('color') || S.color });
    if (S.end == null || S.end > V.duration) S.end = V.duration;
    if (S.start >= S.end) S.start = 0;
    if (![...$('videoSelect').options].some((o) => o.value === V.path)) {
      const o = document.createElement('option'); o.value = V.path; o.textContent = V.name; $('videoSelect').appendChild(o);
    }
    $('videoSelect').value = V.path; $('pathInput').value = '';
    pos = 0; setPlaying(true);
    syncControls(); makeSprites(); compute();
  } catch (err) {
    showMsg('Laden fehlgeschlagen: ' + err.message, 'err');
    if (!V) $('empty').classList.remove('hidden');
  } finally {
    $('loading').classList.add('hidden');
  }
}
async function loadList() {
  const list = await api('/api/videos');
  $('videoSelect').innerHTML = '<option value="">Video aus Downloads wählen …</option>' + list.map((v) =>
    '<option value="' + v.path.replace(/"/g, '&quot;') + '">' + v.name.replace(/</g, '&lt;') +
    ' (' + de(v.size / 1048576) + ' MB)</option>').join('');
  return list;
}

// ------------------------------------------------------------------ Senden
function showMsg(text, cls = '') { const m = $('sendMsg'); m.textContent = text; m.className = 'sendmsg ' + cls; }
async function send(transport) {
  if (!R || !R.count) return;
  let bin = '';
  const chunk = 0x8000;
  for (let i = 0; i < R.frames.length; i += chunk) bin += String.fromCharCode.apply(null, R.frames.subarray(i, i + chunk));
  $('sendUsb').disabled = $('sendBle').disabled = true;
  $('progressWrap').classList.remove('hidden'); $('progressBar').style.width = '0%';
  const eta = transport === 'usb' ? Math.ceil((64 + R.count * 66) / 64 * 0.1) : null;
  showMsg(transport === 'ble' ? 'Bluetooth: jetzt den Bluetooth-Knopf am Badge drücken …'
    : 'Übertrage per USB … (ca. ' + eta + ' s)');
  try {
    await api('/api/send', { frames: btoa(bin), speed: R.speed, brightness: S.brightness, transport });
    for (;;) {
      await new Promise((r) => setTimeout(r, 300));
      const st = await api('/api/status');
      if (st.total) $('progressBar').style.width = (100 * st.sent / st.total) + '%';
      if (st.state === 'sending') { if (st.message) showMsg(st.message + (st.total ? ' ' + Math.round(100 * st.sent / st.total) + ' %' : '')); continue; }
      showMsg(st.message, st.state === 'done' ? 'ok' : 'err');
      break;
    }
  } catch (err) {
    showMsg(err.message, 'err');
  } finally {
    $('sendUsb').disabled = $('sendBle').disabled = false;
    setTimeout(() => $('progressWrap').classList.add('hidden'), 1500);
  }
}

// ------------------------------------------------------------------ Logo (kleines LED-Raster)
function drawLogo() {
  const c = $('logo'), g = c.getContext('2d'), dpr = window.devicePixelRatio || 1;
  c.width = 36 * dpr; c.height = 36 * dpr; c.style.width = c.style.height = '36px';
  const pat = ['011110', '100001', '101101', '100001', '101101', '011110'];
  const p = c.width / 6;
  pat.forEach((row, y) => [...row].forEach((v, x) => {
    g.fillStyle = v === '1' ? LED_COLORS[S.color] : '#24282e';
    g.shadowColor = LED_COLORS[S.color]; g.shadowBlur = v === '1' ? 6 * dpr : 0;
    g.beginPath(); g.arc(x * p + p / 2, y * p + p / 2, p * 0.36, 0, Math.PI * 2); g.fill();
  }));
}

// ------------------------------------------------------------------ Start
async function main() {
  CFG = await api('/api/config');
  S.color = store.get('color') || S.color;
  initControls(); initThrStrip(); syncControls(); drawLogo();
  setInterval(() => fetch('/api/ping', { method: 'POST' }).catch(() => {}), 5000);
  fetch('/api/ping', { method: 'POST' }).catch(() => {});
  const list = await loadList();
  const last = store.get('last');
  if (last && list.some((v) => v.path === last)) loadVideo(last);
  requestAnimationFrame(loop);
}
main().catch((e) => showMsg('Start fehlgeschlagen: ' + e.message, 'err'));
