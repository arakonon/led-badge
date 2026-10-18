'use strict';
// Badge Studio - die komplette Bildberechnung passiert hier im Browser.
// Gesendet werden genau die Bits, die die Vorschau zeigt.

const $ = (id) => document.getElementById(id);
const IMAGE_EXT = /\.(png|jpe?g|webp|bmp|tiff?)$/i;   // wie IMAGE_EXT in gui.py
const LED_COLORS = { red: '#ff3b30', green: '#30d158', blue: '#3a8bff', white: '#f2f2f2' };
const ON_ACCENT = { red: '#fff', green: '#0b0d10', blue: '#fff', white: '#0b0d10' };   // lesbare Schrift auf der LED-Farbe
const DEFAULTS = { fit: 'crop', cropY: 0.5, cropX: 0.5, zoom: 1, threshold: 128, invert: false, dither: false,
  mode: 'realtime', everyN: 10, color: 'red', start: 0, end: null };

let CFG = null;          // Grenzen + Tempo-Modell vom Server
let V = null;            // geladenes Video/Bild {id, w, h, fps, count, duration, image, data}
let R = null;            // Ergebnis {indices, speed, n, frames, hist, warn, ...}
const S = { ...DEFAULTS, src: 'video' };   // src: video | text | draw
const T = { text: 'Hallo :heart:', anim: 0, speed: 1, invert: false, flash: false, marquee: false };
const D = { frames: [new Uint8Array(44 * 11)], cur: 0, dur: 200, tool: 'pen', onion: true, keep: true };
let pos = 0, playing = true, acc = 0, lastT = 0;
let hoverIdx = null, dirty = true;

// ------------------------------------------------------------------ Hilfen
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
const de = (x, d = 1) => x.toFixed(d).replace('.', ',');
const fmtSize = (b) => (b < 1024 ? b + ' B' : de(b / 1024) + ' KB');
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

// ------------------------------------------------------------------ Ziel: Animation, Startbild, Ladebild
// Wie STORE_ANIM/STORE_BOOT/STORE_CHARGE in firmware/src/store.h
let TARGET = 0;
const CHARGE_X0 = 16;   // Ladebild: Spalten 16-43, links davon die Akkuanzeige
function area() { return TARGET === 2 ? { x0: CHARGE_X0, w: CFG.W - CHARGE_X0 } : { x0: 0, w: CFG.W }; }
function capacity() { return TARGET ? CFG.os.sprite_capacity : CFG.os.capacity; }
function tooBig(extra = '') {
  return 'Zu groß: ' + fmtSize(R.bytes) + ', ' + ['das Badge hat ', 'das Startbild hat ', 'das Ladebild hat '][TARGET] +
    de(capacity() / 1024) + ' KB.' + extra;
}
// Akkuanzeige des Ladebildschirms (res/bat-icon.xbm an Spalte 2, Zeile 2), hier 70 % voll
const BATTERY = (() => {
  const rows = ['############.', '#######....#.', '#######....##', '#######....##', '#######....##', '#######....#.', '############.'];
  const out = [];
  rows.forEach((r, y) => [...r].forEach((c, x) => { if (c === '#') out.push((y + 2) * 44 + x + 2); }));
  return out;
})();

// ------------------------------------------------------------------ Geometrie: welcher Teil des Bildes wird genutzt
function srcRect() {
  const vw = V.w, vh = V.h, H = CFG.H, A = area();
  if (S.fit === 'stretch') return { x: 0, y: 0, w: vw, h: vh, dw: A.w, dx: A.x0 };
  if (S.fit === 'letterbox') {
    const dw = clamp(Math.round(H * (V.src_w / V.src_h)), 1, A.w);
    return { x: 0, y: 0, w: vw, h: vh, dw, dx: A.x0 + Math.floor((A.w - dw) / 2) };
  }
  // crop: größtes Rechteck im Seitenverhältnis des nutzbaren Bereichs (44:11 bzw. 28:11),
  // durch Zoom verkleinert, per cropX/cropY verschoben
  let w = vw, h = vw * H / A.w;
  if (h > vh) { h = vh; w = vh * A.w / H; }
  w /= S.zoom; h /= S.zoom;
  return { x: (vw - w) * S.cropX, y: (vh - h) * S.cropY, w, h, dw: A.w, dx: A.x0 };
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
// Jede Bilddauer geht, Grenze ist der Speicher (240 KB)
function selection() {
  const fps = V.fps, MAX = CFG.os.max_frames;
  const s0 = clamp(Math.round(S.start * fps), 0, V.count - 1);
  const s1 = clamp(Math.round((S.end ?? V.duration) * fps), s0 + 1, V.count);
  const n = S.mode === 'realtime' || V.image ? 1 : S.everyN;
  const indices = [];
  for (let i = s0; i < s1 && indices.length < MAX; i += n) indices.push(i);
  const usedEnd = indices.length ? Math.min(indices[indices.length - 1] + n, s1) : s1;
  const frameDur = (S.mode === 'timelapse' ? 1 : n) / fps;
  return { indices, n, frameDur, warn: '', s0, s1, usedEnd };
}

// Größe im Format ANIM v1 (gleiches Verfahren wie tools/anim_codec.py), in Bytes mit Kopf
const SNAKE = (() => {
  const o = [];
  for (let x = 0; x < 44; x++) for (let yy = 0; yy < 11; yy++) o.push((x % 2 ? 10 - yy : yy) * 44 + x);
  return o;
})();
const bitlen = (v) => 32 - Math.clz32(v);
const egLen = (v, k) => 2 * bitlen((v >> k) + 1) - 1 + k;
function animSize(frames, count) {
  const NP = SNAKE.length, px = CFG.W * CFG.H;
  let prev = new Uint8Array(NP), cur = new Uint8Array(NP), bits = 0, rep = 0;
  for (let k = 0; k < count; k++) {
    const base = k * px;
    let same = true;
    for (let i = 0; i < NP; i++) { cur[i] = frames[base + SNAKE[i]]; if (cur[i] !== prev[i]) same = false; }
    if (same) { rep++; continue; }
    if (rep) { bits += 2 + egLen(rep - 1, 2); rep = 0; }
    let xor = 2, rle = 2, n = 0, last = -1, run = 0, val = 0;
    for (let i = 0; i < NP; i++) {
      if (cur[i] !== prev[i]) { xor += egLen(i - last - 1, 3); last = i; n++; }
      if (cur[i] !== val) { rle += egLen(run, 2); run = 0; val ^= 1; }
      run++;
    }
    xor += egLen(n, 4); rle += egLen(run, 2);
    bits += Math.min(xor, rle);
    [prev, cur] = [cur, prev];
  }
  if (rep) bits += 2 + egLen(rep - 1, 2);
  return 16 + Math.ceil(bits / 8);
}

// ------------------------------------------------------------------ Berechnen
// ------------------------------------------------------------------ Text und Zeichnen -> Bilder
function finishOwn(frames, n, frameDur) {
  R = { count: n, frames, frameDur, warn: '', bytes: animSize(frames, n) + 20, n: 1 };
  if (R.bytes > capacity()) R.warn = tooBig();
  if (pos >= n) pos = 0;
  dirty = true;
  renderStatic();
}

let textCols = [], textFor = null, textReq = 0;
async function fetchText() {
  const t = T.text, id = ++textReq;
  const r = await api('/api/text', { text: t });
  if (id !== textReq) return;
  textCols = r.cols; textFor = t;
  scheduleCompute();
}
// Effekte der Badge-Magic-App, Bild für Bild wie ani_* in firmware/src/animation.c und
// lconv_next() in firmware/src/legacyconv.c (so zeigt der Badge eine Nachricht aus der App)
const FLASH_MS = 500, MARQUE_MS = 100;
const mod = (a, b) => ((a % b) + b) % b;
const sshift = (v, n) => (n >= 0 ? v >>> n : v << -n);   // SIGNED_SHIFT
function b16dialate(w, from, to) {
  let ret = 0, i = 0, j = from;
  for (; i < from; i++) ret |= w & (1 << i);
  for (; i < to; i++, j += 2) ret |= ((w >> i) & 1) << j;
  for (; i < 16; i++, j++) ret |= ((w >> i) & 1) << j;
  return ret;
}
function makeAnis(buf, COLS, ROWS) {
  const width = buf.length, pages = Math.ceil(width / COLS);
  const bm = { step: 0 };
  function xOffset(frame) {   // get_x_offset
    if (pages > 1) return 0;
    const fs = frame * COLS;
    let cw = 0;
    for (let k = 0; k < COLS && fs + k < width; k++) if (buf[fs + k]) cw = k + 1;
    return cw < COLS ? Math.floor((COLS - cw) / 2) : 0;
  }
  function still(fb, frame) {
    const xo = xOffset(frame);
    let j = 0, i = frame * COLS;
    for (; j < xo; j++) fb[j] = 0;
    for (; j < COLS && i < width; j++, i++) fb[j] = buf[i];
    for (; j < COLS; j++) fb[j] = 0;
  }
  function shiftY(fb, y, frame) {
    const fs = frame * COLS, xo = xOffset(frame), size = Math.min(COLS - xo, width - fs);
    let j = 0;
    for (; j < xo; j++) fb[j] = 0;
    for (let i = 0; i < size; j++, i++) fb[j] = sshift(buf[fs + i], y);
    for (; j < COLS; j++) fb[j] = 0;
  }
  function scrollX(fb, dir) {
    const total = width + COLS, x = mod(bm.step, total) - COLS;
    bm.step += dir ? -1 : 1;
    for (let i = 0; i < COLS; i++) fb[i] = i + x >= width || i + x < 0 ? 0 : buf[i + x];
    return mod(bm.step, total);
  }
  function scrollY(fb, dir) {
    const fsteps = ROWS * 3, total = fsteps * pages;
    const frame = Math.floor(mod(bm.step, total) / fsteps), y = mod(bm.step, fsteps);
    if (y < ROWS) shiftY(fb, y - ROWS, frame);
    else if (y < ROWS * 2) shiftY(fb, 0, frame);
    else shiftY(fb, y - ROWS * 2, frame);
    bm.step += dir;
    return mod(bm.step, total);
  }
  function paged(fb, fsteps) {   // ani_fixed, ani_animation
    const total = fsteps * pages, frame = Math.floor(mod(bm.step, total) / fsteps);
    bm.step++;
    still(fb, frame);
    return mod(bm.step, total);
  }
  function laser(fb) {
    const fsteps = COLS * 3, total = fsteps * pages;
    const frame = Math.floor(mod(bm.step, total) / fsteps), xo = xOffset(frame), c = mod(bm.step, fsteps);
    const fs = frame * COLS, cc = COLS - xo, end = xo + Math.min(cc, width - fs);
    bm.step++;
    if (c < COLS) {   // laser_in
      const k = mod(c - COLS, cc);
      let i = 0;
      for (; i < xo; i++) fb[i] = 0;
      for (; i < xo + k; i++) fb[i] = fs + i - xo < width ? buf[fs + i - xo] : 0;
      for (; i < end; i++) fb[i] = fs + k < width ? buf[fs + k] : 0;
      for (; i < COLS; i++) fb[i] = 0;
    } else if (c < COLS * 2) {
      still(fb, frame);
    } else {          // laser_out
      const k = mod(c - COLS * 2, cc);
      let i = 0;
      for (; i < xo + k; i++) fb[i] = 0;
      for (; i < end; i++) fb[i] = fs + i - xo < width ? buf[fs + i - xo] : 0;
      for (; i < COLS; i++) fb[i] = 0;
    }
    return mod(bm.step, total);
  }
  function snowflake(fb) {
    const fsteps = ROWS * 6, total = fsteps * pages;
    const frame = Math.floor(mod(bm.step, total) / fsteps), xo = xOffset(frame), c = mod(bm.step, fsteps);
    bm.step++;
    if (c >= ROWS * 2 && c <= ROWS * 4) { still(fb, frame); return mod(bm.step, total); }
    const fs = frame * COLS, size = Math.min(COLS - xo, width - fs);
    const inn = c < ROWS * 2, y = mod(inn ? c - ROWS * 2 : -(c - ROWS * 4), ROWS * 2) - ROWS;
    let i = 0;
    for (; i < xo; i++) fb[i] = 0;
    for (let k = 0; k < size; k++, i++) {
      const w = buf[fs + k];
      if (inn) fb[i] = y < 0 ? sshift(b16dialate(w, 0, ROWS), ROWS - y) : sshift(b16dialate(w, 0, ROWS - y), ROWS - y);
      else fb[i] = y <= 0 ? sshift(b16dialate(w, 0, ROWS), y) : b16dialate(w, y, ROWS);
    }
    for (; i < COLS; i++) fb[i] = 0;
    return mod(bm.step, total);
  }
  function picture(fb) {
    const hc = COLS >> 1, frames = pages + 1, total = COLS * frames - hc;
    const frame = Math.floor(mod(bm.step, COLS * frames) / COLS);
    bm.step++;
    let range, f = 0;
    if (frame === frames - 1) {   // picture_out
      range = mod(bm.step, COLS);
      if (range <= hc) {
        let i = 0;
        for (; i <= range; i++) fb[hc + i - 1] = fb[hc - i] = 0;
        if (i < hc) fb[hc + i - 1] = fb[hc - i] = 0xffff;
      }
      if (mod(bm.step, COLS) >= hc) { bm.step = 0; return 0; }
      return mod(bm.step, total);
    }
    range = mod(bm.step - 1, COLS);
    if (range > hc) { still(fb, frame); return mod(bm.step, total); }
    f = frame * COLS;
    let i = 0;
    for (; i <= range; i++) {
      fb[hc + i - 1] = hc + i - 1 + f >= width ? 0 : buf[hc + i - 1 + f];
      fb[hc - i] = hc - i + f >= width ? 0 : buf[hc - i + f];
    }
    if (i < hc) fb[hc + i - 1] = fb[hc - i] = 0xffff;
    return mod(bm.step, total);
  }
  return [(fb) => scrollX(fb, 0), (fb) => scrollX(fb, 1), (fb) => scrollY(fb, 1), (fb) => scrollY(fb, -1),
    (fb) => paged(fb, COLS), (fb) => paged(fb, 5), snowflake, picture, laser];
}
function marque(fb, step, COLS, ROWS) {   // ani_marque
  const tpl = 0b000100010001;
  for (let i = 0; i < COLS - 1; i++) {
    fb[i] &= ~((1 << (ROWS - 1)) | 1);
    fb[i] |= (tpl >> ((step + i) % 4)) & 1;
    fb[i] |= ((tpl >> mod(-step + i - 2, 4)) & 1) << (ROWS - 1);
  }
  fb[0] = tpl << (step % 4);
  fb[COLS - 1] = tpl >> ((step + 3) % 4);
}
// Ein Durchlauf als Spaltenbilder, dazu der Bildabstand in ms
function appFrames(cols, o, COLS, ROWS, maxFrames) {
  const mask = (1 << ROWS) - 1;
  const buf = Uint16Array.from(cols, (c) => (o.invert ? ~c : c) & mask);
  const ani = makeAnis(buf, COLS, ROWS)[o.anim];
  const tick = 200 - 25 * (o.speed - 1);
  let base = tick;
  const gcd = (a, b) => (b ? gcd(b, a % b) : a);
  if (o.marquee) base = gcd(base, MARQUE_MS);
  if (o.flash) base = gcd(base, FLASH_MS);
  const content = new Uint16Array(COLS), out = [];
  let t = 0, last = false, more = true;
  while (more && out.length < maxFrames) {
    if (t % tick === 0) last = ani(content) === 0;
    const fb = Uint16Array.from(content);
    if (o.flash && Math.floor(t / FLASH_MS) & 1) fb.fill(0);
    if (o.marquee) marque(fb, Math.floor(t / MARQUE_MS), COLS, ROWS);
    out.push(fb);
    t += base;
    more = !(last && t % tick === 0);
  }
  return { out, base, cut: more };
}
function computeText() {
  if (textFor !== T.text) {
    fetchText().catch((e) => showMsg('Text: ' + e.message, 'err'));
    if (textFor === null) return;
  }
  const A = area(), H = CFG.H, px = CFG.W * H;
  if (!textCols.length) { finishOwn(new Uint8Array(px), 1, 1); return; }
  const { out, base, cut } = appFrames(textCols, T, A.w, H, CFG.os.max_frames);
  const n = out.length, frames = new Uint8Array(n * px);
  for (let k = 0; k < n; k++) {
    const fb = out[k], b = k * px + A.x0;
    for (let x = 0; x < A.w; x++)
      for (let y = 0; y < H; y++) frames[b + y * CFG.W + x] = (fb[x] >> y) & 1;
  }
  finishOwn(frames, n, base / 1000);
  if (cut) { R.warn = 'Text zu lang: nach ' + n + ' Bildern abgeschnitten.'; renderStatic(); }
}
function computeDraw() {
  const px = CFG.W * CFG.H, n = D.frames.length, frames = new Uint8Array(n * px), x0 = area().x0;
  D.frames.forEach((f, k) => frames.set(f, k * px));
  // Ladebild: links neben der Akkuanzeige bleibt alles dunkel
  if (x0) for (let i = 0; i < frames.length; i++) if (i % CFG.W < x0) frames[i] = 0;
  finishOwn(frames, n, D.dur / 1000);
}

function compute() {
  if (!CFG) return;
  if (S.src === 'text') return computeText();
  if (S.src === 'draw') return computeDraw();
  if (!V) return;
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
  R.bytes = animSize(frames, n) + 20;   // + Inhaltsverzeichnis
  if (R.bytes > capacity()) R.warn = tooBig(' Bereich kürzen oder „Jedes N-te“/„Zeitraffer“ mit größerem N.');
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
// Anzeige ca. 640 px breit (Video: 128 px Arbeitsbreite x 5)
const srcScale = () => Math.max(2, Math.round(640 / V.w));

function drawSource() {
  if (!V || !R) return;
  const idx = hoverIdx ?? R.indices[pos] ?? R.s0;
  const vw = V.w, vh = V.h, d = V.data, off = idx * vw * vh;
  if (!frameImg || frameImg.width !== vw || frameImg.height !== vh) { frameCanvas.width = vw; frameCanvas.height = vh; frameImg = frameCtx.createImageData(vw, vh); }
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
  const label = 'Ausschnitt → ' + r.dw + '×11';
  srcCtx.font = '600 ' + (13 * srcScale() * V.w / 512) + 'px -apple-system, sans-serif';
  const tw = srcCtx.measureText(label).width + 16, ty = ry > 30 ? ry - 30 : Math.min(ch - 28, ry + rh + 6);
  srcCtx.fillStyle = 'rgba(0,0,0,.75)'; srcCtx.fillRect(rx, ty, tw, 24);
  srcCtx.fillStyle = '#fff'; srcCtx.fillText(label, rx + 8, ty + 17);
  drawTimestamp(idx, cw, ch);
}
function drawTimestamp(idx, cw, ch) {
  if (V.image) return;
  const ts = fmtTime(idx / V.fps) + (hoverIdx != null ? '  (Zeitleiste)' : '');
  srcCtx.fillStyle = 'rgba(0,0,0,.75)'; srcCtx.fillRect(cw - 150, ch - 30, 144, 24);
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
  const squeeze = (V.src_w / V.src_h) / (r.dw / CFG.H);
  const label = S.fit === 'stretch'
    ? 'gestreckt auf ' + r.dw + '×11 – ' + de(1 / squeeze, 1) + '× in die Breite gezogen'
    : 'ganzes Bild – ' + r.dw + '×11 LEDs mittig, Rest bleibt dunkel';
  srcCtx.font = '600 15px -apple-system, sans-serif';
  srcCtx.fillStyle = 'rgba(0,0,0,.75)'; srcCtx.fillRect(6, 6, srcCtx.measureText(label).width + 16, 24);
  srcCtx.fillStyle = '#fff'; srcCtx.fillText(label, 14, 23);
  drawTimestamp(idx, cw, ch);
}

// Bühne: Ausschnitt = Originalformat, Strecken/Ganz = Badge-Format 4:1
function layoutStage() {
  if (!V) return;
  const badge = S.fit !== 'crop';
  const cw = V.w * srcScale(), ch = badge ? Math.round(cw * CFG.H / CFG.W) : V.h * srcScale();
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
      const col = LED_COLORS[S.color];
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
  if (TARGET === 2)
    for (const i of BATTERY) ledCtx.drawImage(sprites.on, (i % W) * pitch, Math.floor(i / W) * pitch);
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
function memOs() {
  if (!TARGET) return memList();
  const cap = capacity(), pct = 100 * R.bytes / cap;
  $('memLabel').style.color = '';
  $('memLabel').textContent = fmtSize(R.bytes) + ' / ' + de(cap / 1024, 0) + ' KB · ' + de(R.bytes / Math.max(1, R.count)) + ' B/Bild';
  $('membar').style.gridTemplateColumns = '1fr';
  $('membar').innerHTML = '<div><i style="width:' + clamp(pct, 0, 100) + '%' + (pct > 100 ? ';background:#ff453a' : '') + '"></i></div>';
}
function renderStaticOwn() {
  const n = R.count, dur = n * R.frameDur;
  const stats = [
    ['Bilder', String(n)],
    ['Bilddauer', R.frameDur >= 1 ? de(R.frameDur) + ' s' : de(R.frameDur * 1000, 0) + ' ms'],
    ['Ein Durchlauf', n === 1 ? 'steht' : fmtTime(dur)],
    ['Größe', fmtSize(R.bytes)],
  ];
  $('stats').innerHTML = stats.map(([k, v]) => '<div class="stat"><b>' + v + '</b><span>' + k + '</span></div>').join('');
  memOs();
}
function renderStaticImage() {
  const stats = [
    ['Bilder', '1'],
    ['Auf dem Badge', 'steht'],
    ['Größe', fmtSize(R.bytes)],
  ];
  $('stats').innerHTML = stats.map(([k, v]) => '<div class="stat"><b>' + v + '</b><span>' + k + '</span></div>').join('');
  memOs();
}
function renderStaticOs() {
  if (V.image) return renderStaticImage();
  const n = R.count, dur = n * R.frameDur, src = (R.usedEnd - R.s0) / V.fps, factor = src / dur;
  const stats = [
    ['Bilder', String(n)],
    ['Bildrate', de(1 / R.frameDur) + ' B/s'],
    ['Auf dem Badge', fmtTime(dur)],
    ['Original-Bereich', fmtTime(src)],
    ['Jedes N-te', R.n === 1 ? 'alle' : 'jedes ' + R.n + '.'],
    ['Geschwindigkeit', Math.abs(factor - 1) < 0.03 ? 'Echtzeit' : (factor > 1 ? de(factor) + '× schneller' : de(1 / factor) + '× langsamer')],
  ];
  $('stats').innerHTML = stats.map(([k, v]) => '<div class="stat"><b>' + v + '</b><span>' + k + '</span></div>').join('');
  memOs();
  if (S.mode !== 'realtime')
    $('everyHint').textContent = S.mode === 'every'
      ? 'Jedes ' + R.n + '. Bild, je ' + de(R.frameDur * 1000, 0) + ' ms lang: so lange wie das Original, aber ruckeliger.'
      : 'Jedes ' + R.n + '. Bild im Originaltakt: ' + R.n + '× schneller als das Original.';
}

function renderStatic() {
  if (!R) return;
  $('nameIn').placeholder = 'Name: ' + suggestName();
  $('warn').textContent = R.warn; $('warn').classList.toggle('hidden', !R.warn);
  $('frameSlider').max = Math.max(0, R.count - 1);
  if (S.src !== 'video') {
    renderStaticOwn();
    dirty = true;
    return;
  }
  $('srcInfo').textContent = V.name + ' · ' + V.src_w + '×' + V.src_h +
    (V.image ? ' · Bild' : ' · ' + de(V.fps) + ' fps · ' + fmtTime(V.duration));
  renderStaticOs();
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
    const fd = R.frameDur;
    while (acc >= fd) { acc -= fd; pos = (pos + 1) % R.count; dirty = true; }
  }
  if (dirty && R) {
    dirty = false;
    drawLeds();
    if (S.src === 'video' && V) { drawSource(); if (!V.image) drawTimeline(); drawThrStrip(); }
    $('frameSlider').value = pos;
    $('frameLabel').textContent = (R.count ? pos + 1 : 0) + ' / ' + R.count;
  }
  requestAnimationFrame(loop);
}

// ------------------------------------------------------------------ Bedienelemente
function syncControls() {
  if (!['realtime', 'every', 'timelapse'].includes(S.mode)) S.mode = 'realtime';
  document.querySelectorAll('[data-src]').forEach((el) => el.classList.toggle('hidden', el.dataset.src !== S.src));
  $('targetSeg').querySelectorAll('button').forEach((b) => b.classList.toggle('on', +b.dataset.v === TARGET));
  $('clearBle').classList.toggle('hidden', !TARGET);
  $('playlist').classList.toggle('hidden', !!TARGET);
  $('forceBle').classList.add('hidden');
  renderSendBtn();
  $('targetHint').textContent = [
    'Animationen sammeln sich in der Liste unten, „Liste senden“ ersetzt damit den ganzen Animationsspeicher.',
    'Läuft beim Einschalten einmal durch, ein Tastendruck überspringt es. Ein einzelnes Bild steht ' +
      de(BOOT_STILL_S) + ' s.',
    'Läuft in Schleife, wenn der Badge am USB-Kabel eingeschaltet wird. Nutzbar sind die rechten ' +
      (CFG ? CFG.W - CHARGE_X0 : 28) + '×11 Pixel, links bleibt die Akkuanzeige.',
  ][TARGET];
  // Bild: keine Zeitleiste, keine Zeit-Einstellungen
  if (V && V.image) document.querySelectorAll('[data-moving]').forEach((el) => el.classList.add('hidden'));
  for (const [seg, val] of [['srcSeg', S.src], ['effSeg', String(T.anim)], ['toolSeg', D.tool]])
    $(seg).querySelectorAll('button').forEach((b) => b.classList.toggle('on', b.dataset.v === val));
  $('tSpeed').value = T.speed; $('tSpeedOut').textContent = T.speed;
  $('dDur').value = D.dur; $('dDurOut').textContent = D.dur + ' ms';
  $('tInvert').checked = T.invert; $('tFlash').checked = T.flash; $('tMarquee').checked = T.marquee;
  $('onion').checked = D.onion; $('keepIn').checked = D.keep;
  if (document.activeElement !== $('textIn')) $('textIn').value = T.text;
  for (const seg of ['fitSeg', 'modeSeg'])
    $(seg).querySelectorAll('button').forEach((b) => {
      const key = { fitSeg: 'fit', modeSeg: 'mode' }[seg];
      b.classList.toggle('on', String(S[key]) === b.dataset.v);
    });
  $('colorSw').querySelectorAll('button').forEach((b) => b.classList.toggle('on', b.dataset.v === S.color));
  for (const [id, fmt] of [['cropY', (v) => Math.round(v * 100) + '%'], ['cropX', (v) => Math.round(v * 100) + '%'],
    ['zoom', (v) => de(v, 2) + '×'], ['threshold', (v) => Math.round(v / 255 * 100) + ' %'], ['everyN', (v) => String(v)]]) {
    $(id).value = S[id === 'everyN' ? 'everyN' : id];
    $(id + 'Out').textContent = fmt(S[id]);
  }
  $('invert').checked = S.invert; $('dither').checked = S.dither;
  document.querySelectorAll('[data-show]').forEach((el) => el.classList.toggle('hidden', el.dataset.show !== S.fit));
  document.querySelectorAll('[data-mode]').forEach((el) => el.classList.toggle('hidden', !el.dataset.mode.split(' ').includes(S.mode)));
  $('stageHint').classList.toggle('hidden', S.fit !== 'crop');
  layoutStage();
  if (V) {
    if (document.activeElement !== $('startIn')) $('startIn').value = fmtTime(S.start);
    if (document.activeElement !== $('endIn')) $('endIn').value = fmtTime(S.end ?? V.duration);
  }
  document.documentElement.style.setProperty('--accent', LED_COLORS[S.color]);
  document.documentElement.style.setProperty('--accent-soft', LED_COLORS[S.color] + '2e');
  document.documentElement.style.setProperty('--on-accent', ON_ACCENT[S.color]);
}
function bindSeg(id, key, cast = (v) => v) {
  $(id).addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b) return;
    S[key] = cast(b.dataset.v); syncControls();
    scheduleCompute();
  });
}
function bindRange(id, cast = parseFloat) {
  $(id).addEventListener('input', () => { S[id] = cast($(id).value); syncControls(); scheduleCompute(); });
}
function persist() {
  if (!V) return;
  const { color, src, ...rest } = S;
  store.set('video:' + V.path, rest);
  store.set('color', color);
  store.set('last', V.path);
}

function initControls() {
  bindSeg('fitSeg', 'fit'); bindSeg('modeSeg', 'mode');
  ['cropY', 'cropX', 'zoom'].forEach((id) => bindRange(id));
  bindRange('threshold', (v) => parseInt(v, 10)); bindRange('everyN', (v) => parseInt(v, 10));
  $('invert').addEventListener('change', () => { S.invert = $('invert').checked; scheduleCompute(); });
  $('dither').addEventListener('change', () => { S.dither = $('dither').checked; scheduleCompute(); });
  $('colorSw').addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b) return;
    S.color = b.dataset.v; syncControls(); makeSprites(); persist(); store.set('color', S.color); drawHist(); dirty = true; drawLogo();
    drawEditor(); renderFrames(); renderPlaylist();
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
    if (e.target.matches('input[type=text], select, textarea')) return;
    if (e.code === 'Space') { e.preventDefault(); setPlaying(!playing); }
    if (e.code === 'ArrowLeft') step(-1);
    if (e.code === 'ArrowRight') step(1);
  });
  $('sendBle').addEventListener('click', () => send(false));
  $('forceBle').addEventListener('click', () => send(true));
  initPlaylist();
  $('clearBle').addEventListener('click', clearSprite);
  $('targetSeg').addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b) return;
    TARGET = +b.dataset.v; store.set('target', TARGET);
    syncControls(); compute(); drawEditor(); renderFrames();
  });
  $('loadBtn').addEventListener('click', () => {
    const p = $('pathInput').value.trim() || $('videoSelect').value;
    if (p) loadVideo(p);
  });
  $('videoSelect').addEventListener('change', () => { if ($('videoSelect').value) loadVideo($('videoSelect').value); });
  $('pathInput').addEventListener('keydown', (e) => { if (e.key === 'Enter') $('loadBtn').click(); });
  window.addEventListener('resize', () => { if (CFG) { makeSprites(); dirty = true; drawHist(); } });
}
function step(d) { if (!R || !R.count) return; setPlaying(false); pos = (pos + d + R.count) % R.count; dirty = true; }

// ------------------------------------------------------------------ Text und Zeichnen: Bedienung
function saveOwn() {
  store.set('src', S.src);
  store.set('text', T);
  store.set('draw', { frames: D.frames.map((f) => f.join('')), cur: D.cur, dur: D.dur, tool: D.tool, onion: D.onion, keep: D.keep });
}
function loadOwn() {
  S.src = store.get('src') || S.src;
  const t = store.get('text') || {};
  if (typeof t.text === 'string') T.text = t.text;
  if (Number.isInteger(t.anim) && t.anim >= 0 && t.anim <= 8) T.anim = t.anim;
  if (Number.isInteger(t.speed) && t.speed >= 1 && t.speed <= 8) T.speed = t.speed;   // früher px/s
  for (const k of ['invert', 'flash', 'marquee']) T[k] = !!t[k];
  const d = store.get('draw');
  if (d && Array.isArray(d.frames) && d.frames.length) {
    D.frames = d.frames.map((str) => Uint8Array.from(String(str).padEnd(484, '0').slice(0, 484), (c) => (c === '1' ? 1 : 0)));
    Object.assign(D, { cur: clamp(d.cur | 0, 0, D.frames.length - 1), dur: d.dur || D.dur, tool: d.tool || D.tool, onion: d.onion !== false, keep: d.keep !== false });
  }
}
function ownChanged() { saveOwn(); scheduleCompute(); drawEditor(); renderFrames(); }

const drawCanvas = $('drawCanvas'), drawCtx = drawCanvas.getContext('2d');
function drawEditor() {
  if (S.src !== 'draw' || !CFG) return;
  const W = CFG.W, H = CFG.H, dpr = window.devicePixelRatio || 1;
  const pitch = Math.max(8, Math.floor(drawCanvas.clientWidth * dpr / W));
  if (drawCanvas.width !== pitch * W) { drawCanvas.width = pitch * W; drawCanvas.height = pitch * H; }
  const f = D.frames[D.cur], n = D.frames.length;
  const prev = D.onion && n > 1 ? D.frames[(D.cur + n - 1) % n] : null;
  const on = LED_COLORS[S.color], x0 = area().x0, bat = new Set(x0 ? BATTERY : []);
  drawCtx.fillStyle = '#050505'; drawCtx.fillRect(0, 0, drawCanvas.width, drawCanvas.height);
  for (let y = 0; y < H; y++)
    for (let x = 0; x < W; x++) {
      const i = y * W + x;
      // Ladebild: links die Akkuanzeige (nicht bemalbar)
      if (x < x0) drawCtx.fillStyle = bat.has(i) ? '#5a6270' : '#101215';
      else drawCtx.fillStyle = f[i] ? on : prev && prev[i] ? on + '44' : '#1c1f24';
      drawCtx.beginPath(); drawCtx.arc((x + 0.5) * pitch, (y + 0.5) * pitch, pitch * 0.4, 0, Math.PI * 2); drawCtx.fill();
    }
}
function renderFrames() {
  if (!CFG) return;
  const strip = $('framesStrip'), W = CFG.W, H = CFG.H;
  if (strip.children.length !== D.frames.length)
    strip.innerHTML = D.frames.map((_, k) => '<canvas width="' + W + '" height="' + H + '" data-k="' + k + '" title="Bild ' + (k + 1) + '"></canvas>').join('');
  [...strip.children].forEach((c, k) => {
    const g = c.getContext('2d'), img = g.createImageData(W, H), f = D.frames[k];
    const rgb = LED_COLORS[S.color].match(/\w\w/g).map((h) => parseInt(h, 16));
    for (let i = 0; i < W * H; i++) {
      const v = f[i] ? rgb : [28, 31, 36];
      img.data.set([v[0], v[1], v[2], 255], i * 4);
    }
    g.putImageData(img, 0, 0);
    c.classList.toggle('on', k === D.cur);
  });
  $('framesStrip').children[D.cur]?.scrollIntoView({ block: 'nearest', inline: 'nearest' });
}
function shiftFrame(f, dx, dy) {
  const W = CFG.W, H = CFG.H, out = new Uint8Array(W * H);
  for (let y = 0; y < H; y++)
    for (let x = 0; x < W; x++) {
      const sx = x - dx, sy = y - dy;
      if (sx >= 0 && sx < W && sy >= 0 && sy < H) out[y * W + x] = f[sy * W + sx];
    }
  return out;
}
function drawAction(act) {
  const f = D.frames[D.cur], n = D.frames.length;
  switch (act) {
    case 'clear': f.fill(0); break;
    case 'invert': f.forEach((v, i) => { f[i] = v ^ 1; }); break;
    case 'left': D.frames[D.cur] = shiftFrame(f, -1, 0); break;
    case 'right': D.frames[D.cur] = shiftFrame(f, 1, 0); break;
    case 'up': D.frames[D.cur] = shiftFrame(f, 0, -1); break;
    case 'down': D.frames[D.cur] = shiftFrame(f, 0, 1); break;
    case 'add': D.frames.splice(D.cur + 1, 0, D.keep ? Uint8Array.from(f) : new Uint8Array(f.length)); D.cur++; break;
    case 'dup': D.frames.splice(D.cur + 1, 0, Uint8Array.from(f)); D.cur++; break;
    case 'del':
      if (n === 1) f.fill(0);
      else { D.frames.splice(D.cur, 1); D.cur = Math.min(D.cur, D.frames.length - 1); }
      break;
    case 'prev': if (D.cur > 0) { [D.frames[D.cur - 1], D.frames[D.cur]] = [D.frames[D.cur], D.frames[D.cur - 1]]; D.cur--; } break;
    case 'next': if (D.cur < n - 1) { [D.frames[D.cur + 1], D.frames[D.cur]] = [D.frames[D.cur], D.frames[D.cur + 1]]; D.cur++; } break;
    default: return;
  }
  pos = D.cur;
  ownChanged();
}
let paintVal = null, paintLast = null;
function paintAt(e) {
  const r = drawCanvas.getBoundingClientRect();
  const x = Math.floor((e.clientX - r.left) / r.width * CFG.W), y = Math.floor((e.clientY - r.top) / r.height * CFG.H);
  // Linie vom letzten Punkt, sonst fehlen bei schnellem Ziehen Pixel
  const [x0, y0] = paintLast || [x, y], steps = Math.max(Math.abs(x - x0), Math.abs(y - y0), 1);
  const f = D.frames[D.cur];
  let changed = false;
  for (let k = 0; k <= steps; k++) {
    const px = Math.round(x0 + (x - x0) * k / steps), py = Math.round(y0 + (y - y0) * k / steps);
    if (px < area().x0 || py < 0 || px >= CFG.W || py >= CFG.H) continue;
    const i = py * CFG.W + px;
    if (f[i] !== paintVal) { f[i] = paintVal; changed = true; }
  }
  paintLast = [x, y];
  if (changed) { drawEditor(); scheduleCompute(); }
}
function initOwn() {
  $('srcSeg').addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b || b.dataset.v === S.src) return;
    S.src = b.dataset.v; R = null; pos = 0; saveOwn(); syncControls();
    if (S.src === 'video') {
      const last = store.get('last');
      if (V) compute(); else if (last) loadVideo(last); else $('empty').classList.remove('hidden');
    } else {
      compute(); drawEditor(); renderFrames();
    }
  });
  $('effSeg').addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b) return;
    T.anim = +b.dataset.v; syncControls(); ownChanged();
  });
  $('toolSeg').addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b) return;
    D.tool = b.dataset.v; syncControls(); saveOwn();
  });
  for (const [id, obj, key, cast] of [['tSpeed', T, 'speed', parseInt], ['dDur', D, 'dur', parseInt]])
    $(id).addEventListener('input', () => { obj[key] = cast($(id).value, 10); syncControls(); ownChanged(); });
  for (const [id, key] of [['tInvert', 'invert'], ['tFlash', 'flash'], ['tMarquee', 'marquee']])
    $(id).addEventListener('change', () => { T[key] = $(id).checked; ownChanged(); });
  $('onion').addEventListener('change', () => { D.onion = $('onion').checked; ownChanged(); });
  $('keepIn').addEventListener('change', () => { D.keep = $('keepIn').checked; saveOwn(); });
  $('textIn').addEventListener('input', () => { T.text = $('textIn').value; ownChanged(); });
  $('iconList').addEventListener('click', (e) => {
    const b = e.target.closest('button[data-icon]'); if (!b) return;
    const ta = $('textIn'), ins = ':' + b.dataset.icon + ':', p = ta.selectionStart ?? ta.value.length;
    ta.value = ta.value.slice(0, p) + ins + ta.value.slice(ta.selectionEnd ?? p);
    ta.focus(); ta.selectionStart = ta.selectionEnd = p + ins.length;
    T.text = ta.value; ownChanged();
  });
  document.querySelector('.drawcard').addEventListener('click', (e) => {
    const b = e.target.closest('button[data-act]'); if (b) drawAction(b.dataset.act);
  });
  $('framesStrip').addEventListener('click', (e) => {
    const c = e.target.closest('canvas'); if (!c) return;
    D.cur = +c.dataset.k; pos = D.cur; saveOwn(); drawEditor(); renderFrames(); dirty = true;
  });
  drawCanvas.addEventListener('contextmenu', (e) => e.preventDefault());
  drawCanvas.addEventListener('pointerdown', (e) => {
    const erase = (e.button === 2 || e.altKey) !== (D.tool === 'erase');
    paintVal = erase ? 0 : 1;
    paintLast = null;
    drawCanvas.setPointerCapture(e.pointerId);
    paintAt(e);
  });
  drawCanvas.addEventListener('pointermove', (e) => { if (paintVal !== null) paintAt(e); });
  drawCanvas.addEventListener('pointerup', () => { if (paintVal !== null) { paintVal = null; ownChanged(); } });
  window.addEventListener('resize', drawEditor);
}

// ------------------------------------------------------------------ Laden
async function loadVideo(path) {
  $('loading').classList.remove('hidden'); $('empty').classList.add('hidden');
  try {
    const meta = await api('/api/load', { path });
    const buf = await (await fetch('/api/frames/' + meta.id)).arrayBuffer();
    V = { ...meta, data: new Uint8Array(buf) };
    Object.assign(S, DEFAULTS, store.get('video:' + V.path) || {},
      { color: store.get('color') || S.color, src: 'video' });
    saveOwn();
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
  const opt = (v) => '<option value="' + v.path.replace(/"/g, '&quot;') + '">' + v.name.replace(/</g, '&lt;') +
    ' (' + de(v.size / 1048576) + ' MB)</option>';
  const isImage = (v) => IMAGE_EXT.test(v.name);
  const group = (label, items) => items.length ? '<optgroup label="' + label + '">' + items.map(opt).join('') + '</optgroup>' : '';
  $('videoSelect').innerHTML = '<option value="">Video oder Bild aus Downloads wählen …</option>' +
    group('Videos und GIFs', list.filter((v) => !isImage(v))) + group('Bilder', list.filter(isImage));
  return list;
}

// ------------------------------------------------------------------ Senden
function showMsg(text, cls = '') { const m = $('sendMsg'); m.textContent = text; m.className = 'sendmsg ' + cls; }
// Startbild aus einem einzelnen Bild: so lange steht es beim Einschalten
const BOOT_STILL_S = 1.5;
// Die Bilder der aktuellen Animation für den Server
function framesPayload() {
  let bin = '';
  const chunk = 0x8000;
  for (let i = 0; i < R.frames.length; i += chunk) bin += String.fromCharCode.apply(null, R.frames.subarray(i, i + chunk));
  const frameDur = TARGET === 1 && R.count === 1 ? BOOT_STILL_S : R.frameDur;
  return { frames: btoa(bin), frame_us: Math.round(frameDur * 1e6) };
}
// Animationsspeicher: die Liste senden (force = auch fremden Inhalt ersetzen), sonst die aktuelle Animation
async function send(force) {
  $('forceBle').classList.add('hidden');
  if (!TARGET) {
    if (!PL.items.length) { showMsg('Die Liste ist leer: erst eine Animation mit „+ Zur Liste“ hinzufügen.', 'err'); return; }
    const st = await runBadgeJob('/api/send', { target: 0, force });
    if (st && st.state === 'conflict') $('forceBle').classList.remove('hidden');
    loadPlaylist();
    return;
  }
  if (!R || !R.count) return;
  if (R.bytes > capacity()) { showMsg(R.warn, 'err'); return; }
  await runBadgeJob('/api/send', { ...framesPayload(), target: TARGET });
}
async function clearSprite() {
  await runBadgeJob('/api/clear', { target: TARGET });
}
// Auftrag an den Server geben und dessen Fortschritt anzeigen, bis er fertig ist
async function runBadgeJob(path, body) {
  $('sendBle').disabled = $('clearBle').disabled = true;
  $('progressWrap').classList.remove('hidden'); $('progressBar').style.width = '0%';
  showMsg('Bluetooth: am Badge BT-PAIRING wählen …');
  try {
    await api(path, { ...body, pin: $('pinIn').value.trim() });
    for (;;) {
      await new Promise((r) => setTimeout(r, 300));
      const st = await api('/api/status');
      if (st.total) $('progressBar').style.width = (100 * st.sent / st.total) + '%';
      if (st.state === 'sending') { if (st.message) showMsg(st.message + (st.total ? ' ' + Math.round(100 * st.sent / st.total) + ' %' : '')); continue; }
      showMsg(st.message, st.state === 'done' ? 'ok' : 'err');
      return st;
    }
  } catch (err) {
    showMsg(err.message, 'err');
  } finally {
    $('sendBle').disabled = $('clearBle').disabled = false;
    renderSendBtn();
    setTimeout(() => $('progressWrap').classList.add('hidden'), 1500);
  }
  return null;
}

// ------------------------------------------------------------------ Liste für den Animationsspeicher
// Liegt beim Server (.cache/badge_list.json), geht als Ganzes per „Liste senden“ an den Badge
let PL = { items: [], bytes: 0, synced: false };
function suggestName() {   // höchstens 16 Zeichen wie am Badge (Umlaute macht der Server zu ae, ...)
  let s = 'Zeichnung';
  if (S.src === 'video') s = V ? V.name.replace(/\.[^.]+$/, '') : 'Video';
  if (S.src === 'text') s = T.text.replace(/:[a-z0-9_-]+:/gi, ' ').replace(/\s+/g, ' ').trim() || 'Text';
  return s.slice(0, 16).trim();
}
function renderSendBtn() {
  if (TARGET) { $('sendBle').textContent = 'Per Bluetooth senden'; return; }
  const n = PL.items.length;
  $('sendBle').textContent = n ? 'Liste senden (' + n + ')' : 'Liste senden';
  if (!$('progressWrap').classList.contains('hidden')) return;   // läuft gerade
  $('sendBle').disabled = !n;
}
function memList() {
  const cap = capacity(), list = PL.bytes, add = R ? R.bytes : 0, over = list + add > cap;
  $('memLabel').textContent = 'Liste ' + fmtSize(list) + (add ? ' + diese ' + fmtSize(add) : '') + ' / ' + de(cap / 1024, 0) + ' KB';
  $('memLabel').style.color = over ? 'var(--err)' : '';
  $('membar').style.gridTemplateColumns = '1fr';
  $('membar').innerHTML = '<div style="display:flex"><i style="width:' + clamp(100 * list / cap, 0, 100) + '%"></i>' +
    '<i style="width:' + clamp(100 * add / cap, 0, 100) + '%;opacity:.35' + (over ? ';background:#ff453a' : '') + '"></i></div>';
}
function drawThumb(c, cols) {
  const g = c.getContext('2d');
  g.fillStyle = '#050505'; g.fillRect(0, 0, 44, 11);
  g.fillStyle = LED_COLORS[S.color];
  cols.forEach((v, x) => { for (let y = 0; y < 11; y++) if (v >> y & 1) g.fillRect(x, y, 1, 1); });
}
const escAttr = (t) => String(t).replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;');
function renderPlaylist() {
  const ol = $('plItems'), n = PL.items.length;
  ol.innerHTML = PL.items.map((it, k) => {
    const dur = it.frames * it.frame_us / 1e6;
    return '<li data-k="' + k + '"><canvas class="pl-thumb" width="44" height="11"></canvas>' +
      '<input class="pl-name" type="text" maxlength="16" spellcheck="false" value="' + escAttr(it.name) +
        '" placeholder="ANIM ' + (k + 1) + '" title="Name im Menü des Badges">' +
      '<label class="pl-rep" title="So oft hintereinander bei ALL">×<input type="number" min="1" max="999" value="' + it.repeat + '"></label>' +
      '<span class="pl-meta">' + it.frames + (it.frames === 1 ? ' Bild' : ' Bilder · ' + fmtTime(dur)) + ' · ' + fmtSize(it.bytes) + '</span>' +
      '<div class="pl-btns">' +
        '<button class="btn ghost" data-act="replace" title="Durch die aktuelle Animation ersetzen (Name und ×N bleiben)">Ersetzen</button>' +
        '<button class="btn ghost" data-act="up" title="Nach oben"' + (k ? '' : ' disabled') + '>↑</button>' +
        '<button class="btn ghost" data-act="down" title="Nach unten"' + (k < n - 1 ? '' : ' disabled') + '>↓</button>' +
        '<button class="btn ghost" data-act="del" title="Aus der Liste entfernen">✕</button>' +
      '</div></li>';
  }).join('');
  ol.querySelectorAll('canvas').forEach((c, k) => drawThumb(c, PL.items[k].thumb));
  $('plInfo').textContent = n ? n + (n === 1 ? ' Animation · ' : ' Animationen · ') + fmtSize(PL.bytes) + ' · ' +
    (PL.synced ? 'so auf dem Badge' : 'noch nicht gesendet') : '';
  renderSendBtn();
  if (R && !TARGET) memList();
}
function setPlaylist(p) { PL = p; renderPlaylist(); }
async function loadPlaylist() {
  try { setPlaylist(await api('/api/list')); } catch (err) { showMsg('Liste: ' + err.message, 'err'); }
}
async function editPlaylist(items) {
  try { setPlaylist(await api('/api/list/edit', { items: items.map(({ id, name, repeat }) => ({ id, name, repeat })) })); } catch (err) { showMsg(err.message, 'err'); loadPlaylist(); }
}
async function addToList(replace) {
  if (!R || !R.count) return;
  $('addBtn').disabled = true;
  showMsg('Kodiere …');
  try {
    const name = $('nameIn').value.trim() || (replace ? '' : suggestName());
    setPlaylist(await api('/api/list/add', { ...framesPayload(), name, replace }));
    $('nameIn').value = '';
    showMsg(replace ? 'Eintrag ersetzt. Zum Übertragen „Liste senden“.' : 'Zur Liste hinzugefügt. Zum Übertragen „Liste senden“.', 'ok');
  } catch (err) {
    showMsg(err.message, 'err');
  } finally {
    $('addBtn').disabled = false;
  }
}
function initPlaylist() {
  $('addBtn').addEventListener('click', () => addToList(null));
  $('nameIn').addEventListener('keydown', (e) => { if (e.key === 'Enter') addToList(null); });
  $('plItems').addEventListener('click', (e) => {
    const b = e.target.closest('button[data-act]'); if (!b) return;
    const k = +b.closest('li').dataset.k, items = PL.items.slice();
    if (b.dataset.act === 'replace') return addToList(items[k].id);
    if (b.dataset.act === 'del') items.splice(k, 1);
    if (b.dataset.act === 'up' && k > 0) [items[k - 1], items[k]] = [items[k], items[k - 1]];
    if (b.dataset.act === 'down' && k < items.length - 1) [items[k + 1], items[k]] = [items[k], items[k + 1]];
    editPlaylist(items);
  });
  $('plItems').addEventListener('change', (e) => {
    const li = e.target.closest('li'); if (!li) return;
    const k = +li.dataset.k, items = PL.items.map((it) => ({ ...it }));
    if (e.target.matches('.pl-name')) items[k].name = e.target.value;
    else items[k].repeat = clamp(parseInt(e.target.value, 10) || 1, 1, 999);
    editPlaylist(items);
  });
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
  TARGET = [0, 1, 2].includes(store.get('target')) ? store.get('target') : 0;
  loadOwn();
  initControls(); initThrStrip(); initOwn(); syncControls(); drawLogo(); makeSprites();
  api('/api/icons').then((names) => {
    $('iconList').innerHTML = names.map((n) => '<button data-icon="' + n + '">:' + n + ':</button>').join(' ');
  }).catch(() => {});
  setInterval(() => fetch('/api/ping', { method: 'POST' }).catch(() => {}), 5000);
  fetch('/api/ping', { method: 'POST' }).catch(() => {});
  loadPlaylist();
  const list = await loadList();
  const last = store.get('last');
  if (S.src === 'video' && last && list.some((v) => v.path === last)) loadVideo(last);
  else if (S.src !== 'video') { $('empty').classList.add('hidden'); compute(); }
  requestAnimationFrame(loop);
}
main().catch((e) => showMsg('Start fehlgeschlagen: ' + e.message, 'err'));
