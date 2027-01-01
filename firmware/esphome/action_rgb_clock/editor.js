// LED clock editor, served by the clock itself: http://<clock>/#editor
//
// ESPHome's web_server `js_include` serves this file as /0.js on the stock web UI page.
// It adds an "Editor" button there; #editor shows the editor instead of the stock UI.
// Everything goes through the same REST API and event stream (/events) as the stock UI,
// so Home Assistant, the stock UI and this page always agree. No build step: plain JS.
//
// The preview is not an imitation: it asks the clock what every LED shows (GET /face, twice
// a second), and only while the editor is on screen and Live is on. Nothing else gets that
// picture (not Home Assistant, not the event stream), and with no editor open the clock
// doesn't build it at all. This page only knows where each LED sits on the face (the LED map
// below, = ledclock.h).

const HERE = location.pathname.replace(/[^/]*$/, ''); // "/" (or a proxy's sub-path)

// ------------------------------------------------------------------ entities used here
const ID = {
  preset: 'select/Preset', presetName: 'text/Preset name', presetStatus: 'text_sensor/Preset status',
  save: 'button/Save preset', rename: 'button/Rename preset', del: 'button/Delete preset',
  restore: 'button/Restore built-in presets', withLook: 'switch/Preset includes colours',
  withBrightness: 'switch/Preset includes brightness', presetMsg: 'number/Preset name for',
  big: 'select/Big digits', date: 'select/Date row', small: 'select/Small row',
  weekday: 'switch/Weekday LEDs', colon: 'select/Colon', dst: 'select/DST icon',
  pmIcon: 'select/PM icon', unitIcons: 'select/°C and °F icons', mdIcons: 'select/M and D icons',
  text: 'text/Custom text', alarm1: 'switch/Alarm 1 icon', alarm2: 'switch/Alarm 2 icon',
  drawn: 'text/Drawn segments', drawColour: 'select/Drawn segments colour', altColour: 'switch/Area colour in alternate view',
  anim: 'select/Animation', animMs: 'number/Animation time',
  altBig: 'select/Alternate big digits', altDate: 'select/Alternate date row',
  altSmall: 'select/Alternate small row', altEvery: 'number/Alternate every',
  altFor: 'number/Alternate for', hourly: 'select/On the hour',
  display: 'light/Display', effect: 'select/Effect', speed: 'number/Effect speed',
  accent: 'light/Accent colour', accent2: 'light/Accent colour 2', iconColour: 'select/Icons colour', iconDigits: 'text/Icons in digit colour',
  msStyle: 'select/Milliseconds', spinner: 'switch/Spinner while syncing',
  syncNow: 'button/Sync time now', syncShow: 'select/Manual sync shows', syncFor: 'number/Sync display for',
  lastSync: 'text_sensor/Last time sync', correction: 'sensor/Time correction', drift: 'sensor/Clock drift',
  source: 'text_sensor/Time source',
  bigColour: 'select/Big digits colour', smallColour: 'select/Top right colour', dateColour: 'select/Bottom right colour',
  msg: 'text/Message', msgArea: 'select/Message area', msgFor: 'number/Message for', msgStyle: 'select/Message style',
  msgShow: 'button/Show message', msgClear: 'button/Clear messages',
  cdArea: 'select/Countdown shows on',
  cdBeep: 'switch/Countdown beep', buzzerTest: 'button/Buzzer test', // boards with the buzzer wired
  remote: 'switch/Remote control', remoteBeep: 'switch/Remote beep', // boards with the IR receiver wired
  // Boards with the temperature sensor wired
  tempFrom: 'select/Temperature from', tempFix: 'number/Temperature correction', roomTemp: 'sensor/Room temperature',
  // Boards with the light sensor wired
  autoOn: 'switch/Auto brightness', autoLearn: 'switch/Auto brightness learns', autoMin: 'number/Auto brightness minimum',
  autoDark: 'number/Auto brightness dark level', autoBright: 'number/Auto brightness bright level',
  setDark: 'button/Set dark level', setBright: 'button/Set bright level',
  lightLevel: 'sensor/Light level', autoNow: 'sensor/Auto brightness now',
  autoStatus: 'text_sensor/Auto brightness status',
  tz: 'select/Timezone', tzMsg: 'number/Timezone name for', h12: 'switch/12-hour clock',
  leadingZero: 'switch/Leading zero', unit: 'select/Temperature unit', mode: 'select/Mode',
  refresh: 'select/Refresh', supply: 'select/Power supply',
  sleepOn: 'switch/Sleep schedule', sleepAt: 'time/Sleep at', wakeAt: 'time/Wake at',
  sleepShow: 'select/While asleep', sleepLevel: 'number/Brightness while asleep',
  sleepNow: 'button/Sleep now', wakeNow: 'button/Wake now', asleep: 'binary_sensor/Asleep',
};
const SCHEDULE = [1, 2, 3, 4, 5, 6, 7, 8].map((n) => ({ at: `time/Schedule ${n} at`, preset: `select/Schedule ${n} preset` }));
const ALL_IDS = [...Object.values(ID), ...SCHEDULE.flatMap((s) => [s.at, s.preset])].filter((id) => !id.startsWith('button/'));
// Selects whose options the clock changes at runtime (the preset list)
const DYNAMIC = [ID.preset, ...SCHEDULE.map((s) => s.preset)];
const CUSTOM = 'Custom';

// ------------------------------------------------------------------ state cache + REST
const cache = new Map(); // entity id -> latest JSON from the clock (merged)
let dirty = true;
let loadedName = ''; // the preset last loaded or saved (the select shows Custom after changes)
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function merge(d) {
  if (!d || !d.id) return;
  const old = cache.get(d.id);
  cache.set(d.id, { ...old, ...d });
  dirty = true;
  if (d.id === ID.preset && d.state && d.state !== CUSTOM) loadedName = d.state;
  if (d.id === ID.drawn && typeof drawLocal === 'string' && d.value === drawLocal) drawLocal = null; // echoed
  if (d.id === ID.presetStatus && old && old.state !== d.state) refreshDynamic();
  if (d.id === ID.preset && d.state && old?.option && !old.option.includes(d.state)) refreshDynamic();
}
const val = (id) => cache.get(id)?.value;
const st = (id) => cache.get(id)?.state;
const on = (id) => { const v = val(id); return v === true || st(id) === 'ON'; };
const options = (id) => cache.get(id)?.option || [];

function url(id, action, params) {
  const [domain, name] = [id.slice(0, id.indexOf('/')), id.slice(id.indexOf('/') + 1)];
  let u = `${HERE}${domain}/${encodeURIComponent(name)}`;
  if (action) u += `/${action}`;
  const q = Object.entries(params || {}).map(([k, v]) => `${k}=${encodeURIComponent(v)}`).join('&');
  return q ? `${u}?${q}` : u;
}

// One request at a time: the clock serves them one by one anyway, and order matters
// (e.g. set the preset name, then press Save).
let queue = Promise.resolve();
function post(id, action, params) {
  queue = queue.then(async () => {
    try {
      const r = await fetch(url(id, action, params), { method: 'POST' });
      if (!r.ok) toast(`${id}: HTTP ${r.status}`);
    } catch (e) {
      toast(`${id}: ${e.message}`);
    }
  });
  return queue;
}
async function fetchOne(id) {
  try {
    const r = await fetch(url(id, '', { detail: 'all' }));
    if (r.ok) merge(await r.json());
  } catch (e) { /* the event stream will bring it */ }
}
let refreshing = null;
function refreshDynamic() {
  // Option lists only come with the first event of each entity: ask again after a change.
  if (!refreshing) {
    refreshing = (async () => {
      for (const id of DYNAMIC) await fetchOne(id);
      refreshing = null;
    })();
  }
}
async function backfill() {
  // Read everything once: the event stream's first burst may have started before this script
  // ran, and the clock drops changes made while that burst (one entity per loop) is going on.
  for (const id of ALL_IDS) await fetchOne(id);
}

// The stock UI's event stream if it is there (one connection to the clock), else our own.
let source = window.source;
if (!source) {
  source = new EventSource(`${HERE}events`);
  window.source = source;
}
source.addEventListener('state', (e) => { try { merge(JSON.parse(e.data)); } catch (err) { /* ignore */ } });
source.addEventListener('open', () => { connected = true; dirty = true; });
source.addEventListener('error', () => { connected = false; dirty = true; });
let connected = source.readyState === 1;

// ------------------------------------------------------------------ the face: where each LED is
// LED numbers: chain A 0..67, then chain B 0..44 as 68..112 (= ledclock.h, Canvas::led()).
// Places: a 600 x 200 frame measured from hardware/photos/front-open-annotated.jpg
// (= init_geometry() in ledclock.h).
const NA = 68, R1 = 36, R11 = 25, N_LEDS = 113;
const B = (i) => NA + i;
const BIG = [ // big digits, left to right: segments a..g as [first, second] LED
  [[23, 24], [14, 15], [16, 17], [18, 19], [27, 28], [25, 26], [20, 21]],
  [[0, 1], [2, 3], [4, 5], [8, 9], [10, 11], [12, 13], [6, 7]],
  [[3, 4], [5, 6], [23, 24], [27, 28], [29, 30], [1, 2], [25, 26]].map((p) => p.map((i) => R1 + i)),
  [[9, 10], [11, 12], [15, 16], [17, 18], [21, 22], [7, 8], [19, 20]].map((p) => p.map((i) => R1 + i)),
];
const DATE = [[19, 18, 17, 16, 22, 20, 21], [11, 10, 9, 8, 14, 12, 13], [4, 3, 2, 1, 7, 5, 6]].map((d) => d.map(B));
const SMALL = [[6, 7, 8, 3, 2, 5, 4], [13, 14, 17, 10, 9, 12, 11]].map((d) => d.map((i) => B(R11 + i)));
const BIG_BOX = [[66, 26, 78, 148], [156, 26, 78, 148], [268, 26, 78, 148], [348, 26, 78, 148]];
const DATE_BOX = [[458, 114, 33, 54], [498, 114, 33, 54], [537, 114, 33, 54]];
const SMALL_BOX = [[489, 36, 32, 50], [525, 36, 32, 50]];
const LABELS = [ // [LED, text, x, y, size, area]
  ...['Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat', 'Sun'].map((n, k) => [[35, 34, 33, 32, 31, 30, 29][k], n, 36, 44 + k * 20.5, 11, 'icons']),
  [22, 'PM', 112, 67, 10, 'big'], [R1 + 14, 'AL1', 449, 54, 10, 'icons'], [R1 + 13, 'AL2', 449, 78, 10, 'icons'],
  [B(R11 + 15), '°C', 576, 48, 11, 'small'], [B(R11 + 16), '°F', 576, 66, 11, 'small'], [B(R11 + 18), 'DST', 576, 86, 8, 'icons'],
  [B(15), 'M', 495, 184, 10, 'date'], [B(0), 'D', 576, 184, 10, 'date'],
];
const DOTS = [[R1 + 0, 252, 72], [R1 + 31, 252, 128]]; // the colon
const ONES = [[B(24), B(23), 447, 114, 54, 'date'], [B(R11 + 0), B(R11 + 1), 478, 36, 50, 'small']]; // the "1"s

// Drawn segments as text: 29 hex digits, digit j = LEDs 4j..4j+3, lowest bit first (= Drawing).
function drawingFromHex(s) {
  const set = new Set();
  [...(s || '').replace(/[^0-9a-f]/gi, '')].forEach((c, j) => {
    const v = parseInt(c, 16);
    for (let b = 0; b < 4; b++) if ((v >> b) & 1 && 4 * j + b < N_LEDS) set.add(4 * j + b);
  });
  return set;
}
function drawingToHex(set) {
  if (!set.size) return '';
  let s = '';
  for (let j = 0; j * 4 < N_LEDS; j++) {
    let v = 0;
    for (let b = 0; b < 4; b++) if (set.has(4 * j + b)) v |= 1 << b;
    s += v.toString(16);
  }
  return s;
}

const NS = 'http://www.w3.org/2000/svg';
function el(tag, attrs = {}, parent) {
  const e = document.createElementNS(NS, tag);
  for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, v);
  if (parent) parent.appendChild(e);
  return e;
}
// Segment rectangles of a digit, a..g, as [x, y, w, h]
function segRects(x, y, w, h, t) {
  const hx = x + t * 0.7, hw = w - t * 1.4, vh = h / 2 - t * 1.1;
  return [
    [hx, y, hw, t], [x + w - t, y + t * 0.6, t, vh], [x + w - t, y + h / 2 + t * 0.5, t, vh],
    [hx, y + h - t, hw, t], [x, y + h / 2 + t * 0.5, t, vh], [x, y + t * 0.6, t, vh], [hx, y + h / 2 - t / 2, hw, t],
  ];
}
class Face {
  constructor(svg, onPick) {
    this.svg = svg;
    this.shapes = []; // {node, led, group (LEDs toggled together when drawing), area, text}
    el('rect', { x: 0, y: 0, width: 600, height: 200, rx: 16, class: 'face-bg' }, svg);
    const add = (node, led, group, area, text = false) => {
      node.addEventListener('click', () => onPick(group, area));
      this.shapes.push({ node, led, group, area, text });
    };
    BIG.forEach((digit, d) => segRects(...BIG_BOX[d], 12).forEach(([x, y, w, h], s) => {
      const across = s === 0 || s === 3 || s === 6; // two LEDs per segment: halves
      const halves = across ? [[x, y, w / 2 - 1, h], [x + w / 2 + 1, y, w / 2 - 1, h]] : [[x, y, w, h / 2 - 1], [x, y + h / 2 + 1, w, h / 2 - 1]];
      halves.forEach((r, k) => add(el('rect', { x: r[0], y: r[1], width: r[2], height: r[3], rx: 5 }, svg), digit[s][k], digit[s], 'big'));
    }));
    const small = (digits, boxes, area) => digits.forEach((digit, d) => segRects(...boxes[d], 5).forEach(([x, y, w, h], s) =>
      add(el('rect', { x, y, width: w, height: h, rx: 2.5 }, svg), digit[s], [digit[s]], area)));
    small(DATE, DATE_BOX, 'date');
    small(SMALL, SMALL_BOX, 'small');
    for (const [top, bottom, x, y, h, area] of ONES)
      [[top, y + 3], [bottom, y + h / 2 + 2.5]].forEach(([led, py]) =>
        add(el('rect', { x, y: py, width: 5, height: h / 2 - 5.5, rx: 2.5 }, svg), led, [led], area));
    for (const [led, x, y] of DOTS) add(el('circle', { cx: x, cy: y, r: 5.5 }, svg), led, [led], 'big');
    for (const [led, text, x, y, size, area] of LABELS) {
      const t = el('text', { x, y, 'font-size': size, 'text-anchor': 'middle', class: 'icon' }, svg);
      t.textContent = text;
      add(t, led, [led], area, true);
    }
  }
  /// `face`: the clock's Face text (6 characters per LED); `drawn`: LEDs in the drawing.
  draw(face, drawn, drawing) {
    for (const p of this.shapes) {
      const c = face ? face.substr(p.led * 6, 6) : '------';
      const lit = c.length === 6 && c !== '------';
      if (lit && c !== '000000') {
        p.node.setAttribute('fill', '#' + c);
        p.node.setAttribute('fill-opacity', 1);
      } else {
        p.node.setAttribute('fill', 'currentColor');
        p.node.setAttribute('fill-opacity', lit ? 0.4 : p.text ? 0.16 : 0.07); // lit but dark: Display off
      }
      p.node.classList.toggle('drawn', drawing && drawn.has(p.led));
    }
    this.svg.classList.toggle('drawing', drawing);
  }
}

// ------------------------------------------------------------------ controls
const hex = (rgb) => '#' + rgb.map((v) => Math.round(v).toString(16).padStart(2, '0')).join('');
const views = []; // functions that update the page from the cache
const h = (tag, attrs = {}, ...kids) => {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (k === 'class') e.className = v;
    else if (v !== false && v !== undefined) e.setAttribute(k, v === true ? '' : v);
  }
  for (const k of kids.flat()) if (k !== null && k !== undefined) e.append(k);
  return e;
};
const row = (label, ...ctl) => h('label', { class: 'row' }, h('span', {}, label), ...ctl);
const busy = (e) => document.activeElement === e;

function selectCtl(id, label) {
  const s = h('select', { 'data-id': id, onchange: () => post(id, 'set', { option: s.value }) });
  let last = '';
  views.push(() => {
    const o = options(id), key = o.join('\n');
    if (key !== last) {
      s.replaceChildren(...o.map((x) => h('option', { value: x }, x)));
      last = key;
    }
    if (!busy(s) && st(id) !== undefined) s.value = st(id);
    s.disabled = !cache.has(id);
  });
  return label === null ? s : row(label, s);
}
function switchCtl(id, label) {
  const c = h('input', { type: 'checkbox', 'data-id': id, onchange: () => post(id, c.checked ? 'turn_on' : 'turn_off') });
  views.push(() => { c.checked = on(id); c.disabled = !cache.has(id); });
  return h('label', { class: 'row check' }, c, h('span', {}, label));
}
function numberCtl(id, label) {
  const n = h('input', { type: 'number', 'data-id': id, onchange: () => post(id, 'set', { value: n.value }) });
  views.push(() => {
    const d = cache.get(id);
    if (!d) { n.disabled = true; return; }
    n.disabled = false;
    if (d.min_value !== undefined) { n.min = d.min_value; n.max = d.max_value; n.step = d.step; }
    if (!busy(n)) n.value = Number(d.value);
  });
  const unit = h('small', { class: 'unit' });
  views.push(() => { unit.textContent = (st(id) || '').replace(/^[-\d.]+\s*/, ''); });
  return row(label, n, unit);
}
function textCtl(id, label, attrs = {}) {
  const t = h('input', { type: 'text', 'data-id': id, ...attrs, onchange: () => post(id, 'set', { value: t.value }) });
  views.push(() => {
    const d = cache.get(id);
    t.disabled = !d;
    if (d?.max_length) t.maxLength = d.max_length;
    if (!busy(t) && d) t.value = d.value ?? '';
  });
  return label === null ? t : row(label, t);
}
function timeCtl(id, label) {
  const t = h('input', { type: 'time', 'data-id': id, onchange: () => post(id, 'set', { value: `${t.value}:00` }) });
  views.push(() => { t.disabled = !cache.has(id); if (!busy(t) && val(id)) t.value = String(val(id)).slice(0, 5); });
  return label === null ? t : row(label, t);
}
// Parts only some boards have: shown once the clock has sent `id` (not a button: those aren't read)
function onlyWith(id, ...body) {
  const e = h('div', { hidden: true }, ...body);
  views.push(() => { e.hidden = !cache.has(id); });
  return e;
}
function lightCtl(id, label, withSwitch) {
  const send = () => {
    const [r, g, b] = [1, 3, 5].map((i) => parseInt(colour.value.slice(i, i + 2), 16));
    post(id, 'turn_on', { r, g, b, brightness: bri.value });
  };
  const sw = withSwitch ? h('input', { type: 'checkbox', title: 'On / off', onchange: () => (sw.checked ? send() : post(id, 'turn_off')) }) : null;
  const colour = h('input', { type: 'color', onchange: send });
  const bri = h('input', { type: 'range', min: 1, max: 255, title: 'Brightness', onchange: send });
  views.push(() => {
    const d = cache.get(id);
    for (const e of [sw, colour, bri]) if (e) e.disabled = !d;
    if (!d) return;
    if (sw) sw.checked = d.state === 'ON';
    if (!busy(colour) && d.color) colour.value = hex([d.color.r, d.color.g, d.color.b]);
    if (!busy(bri) && d.brightness !== undefined) bri.value = d.brightness;
  });
  return row(label, ...[sw, colour, withSwitch ? bri : null].filter(Boolean));
}

// Icons that take their digits' colour: one chip per icon LED. The entity holds names
// (= ICONS in ledclock.h); it also takes COLON (both dots), ALARM1/2, °C/°F, DAYS and ALL.
const ICON_CHIPS = [
  ['MON', 'Mon'], ['TUE', 'Tue'], ['WED', 'Wed'], ['THU', 'Thu'], ['FRI', 'Fri'], ['SAT', 'Sat'], ['SUN', 'Sun'],
  ['PM', 'PM'], ['COLON-TOP', 'Colon, top dot'], ['COLON-BOTTOM', 'Colon, bottom dot'], ['AL1', 'AL1'], ['AL2', 'AL2'],
  ['C', '°C'], ['F', '°F'], ['DST', 'DST'], ['M', 'M'], ['D', 'D'],
];
const ICON_HOME = { C: 'top right', F: 'top right', DST: 'top right', M: 'bottom right', D: 'bottom right' };
function iconNames(s) {
  const all = ICON_CHIPS.map((c) => c[0]), set = new Set();
  for (let w of (s || '').toUpperCase().split(/[ ,]+/)) {
    w = w.replace(/^°/, '');
    if (w === 'COLON' || w === ':') ['COLON-TOP', 'COLON-BOTTOM'].forEach((n) => set.add(n));
    else if (w === 'ALARM1' || w === 'ALARM2') set.add('AL' + w.slice(-1));
    else if (w === 'DAYS') all.slice(0, 7).forEach((n) => set.add(n));
    else if (w === 'ALL') all.forEach((n) => set.add(n));
    else if (all.includes(w)) set.add(w);
  }
  return set;
}
function iconDigitsCtl(id) {
  // The list as last sent, until the clock echoes it (quick clicks build on it, like drawing)
  let local = null, sentAt = 0;
  const current = () => (local !== null && Date.now() - sentAt < 3000 ? local : val(id));
  const chips = ICON_CHIPS.map(([name, label]) => h('button', {
    class: 'chip',
    title: `${label}: in the ${ICON_HOME[name] || 'big digits'} colour (on) or the Icons colour (off)`,
    onclick: () => {
      const set = iconNames(current());
      set.has(name) ? set.delete(name) : set.add(name);
      local = ICON_CHIPS.map((c) => c[0]).filter((n) => set.has(n)).join(' ');
      sentAt = Date.now();
      dirty = true;
      post(id, 'set', { value: local });
    },
  }, label));
  views.push(() => {
    if (local !== null && val(id) === local) local = null;
    const set = iconNames(current());
    chips.forEach((c, k) => { c.classList.toggle('active', set.has(ICON_CHIPS[k][0])); c.disabled = !cache.has(id); });
  });
  return h('div', { class: 'chips', 'data-id': id }, ...chips);
}

// ------------------------------------------------------------------ the editor page
let editor = null, face = null, drawMode = false;
// The live picture (see pollFace): Live on/off is remembered per browser
let live = true, faceText = '', faceOk = null; // faceOk: null not asked yet, false no answer
try { live = localStorage.getItem('lc-editor-live') !== '0'; } catch { /* private mode */ }
// The drawing as last sent, until the clock echoes it back: clicks build on this, so quick
// clicks don't build on an older echo (and the preview doesn't flicker back).
let drawLocal = null, drawSentAt = 0;
const drawnHex = () => (drawLocal !== null && Date.now() - drawSentAt < 3000 ? drawLocal : val(ID.drawn));
function card(title, note, ...body) {
  return h('section', { class: 'card' }, h('h2', {}, title, note ? h('small', {}, note) : null), ...body);
}
function focusControl(id) {
  const c = editor.querySelector(`[data-id="${CSS.escape(id)}"]`);
  if (!c) return;
  c.scrollIntoView({ behavior: 'smooth', block: 'center' });
  c.focus({ preventScroll: true });
  c.closest('.row')?.classList.add('flash');
  setTimeout(() => c.closest('.row')?.classList.remove('flash'), 1200);
}

// The clock's Preset name entity silently drops a value it can't take (too many bytes), and
// Save/Rename/Delete act on whatever it holds: check first, and press only once it has the name.
const utf8 = new TextEncoder();
function checkName(n) {
  const max = cache.get(ID.presetName)?.max_length || 47, bytes = utf8.encode(n).length;
  const problem = !n ? 'Type a name first.'
    : bytes > max ? `That name is too long for the clock: ${bytes} bytes, at most ${max} (accented letters take 2).`
    : n === CUSTOM || n === 'Off' ? `“${n}” is reserved: pick another name.` : null;
  if (problem) toast(problem);
  return !problem;
}
async function setName(n) {
  await post(ID.presetName, 'set', { value: n });
  for (let i = 1; i <= 30; i++) {
    if (val(ID.presetName) === n) return true;
    await sleep(100);
    if (i % 5 === 0) await fetchOne(ID.presetName);
  }
  toast(`The clock didn't take the name “${n}”; nothing was saved.`);
  return false;
}

function presetBar() {
  const chips = h('div', { class: 'chips' });
  const note = h('p', { class: 'note' });
  const status = h('p', { class: 'status' });
  const nameInput = textCtl(ID.presetName, null, { placeholder: 'Preset name' });
  const ask = (q, def) => { const a = prompt(q, def); return a === null ? null : a.trim(); };
  const exists = (n) => options(ID.preset).includes(n) && n !== CUSTOM;
  const save = async (n, isNew) => {
    if (!checkName(n)) return;
    if (exists(n) && (isNew || n !== loadedName) && !confirm(`Save the current settings over the preset “${n}”?`)) return;
    if (await setName(n)) post(ID.save, 'press');
  };
  const rename = async (n) => {
    if (!checkName(n)) return;
    if (exists(n)) return toast(`There is already a preset called “${n}”.`);
    if (await setName(n)) post(ID.rename, 'press');
  };
  const remove = async (n) => {
    if (!exists(n)) return toast(n ? `There is no preset called “${n}”.` : 'Type the name of the preset to delete.');
    if (confirm(`Delete preset “${n}”?`) && (await setName(n))) post(ID.del, 'press');
  };
  let lastKey = '';
  views.push(() => {
    const list = options(ID.preset).filter((o) => o !== CUSTOM), cur = st(ID.preset);
    const key = list.join('\n') + '\n' + cur;
    if (key !== lastKey) {
      chips.replaceChildren(...list.map((name) => h('button', {
        class: 'chip' + (name === cur ? ' active' : ''), onclick: () => post(ID.preset, 'set', { option: name }),
      }, name)));
      lastKey = key;
    }
    const name = val(ID.presetName) || '';
    note.textContent = cur === CUSTOM
      ? (name ? `Changed since loading “${name}”: Save to keep it there, or Save as… for a new preset.` : 'Not a saved preset: Save as… to keep it.')
      : list.length ? `“${cur}” is loaded. Changes show here as Custom until you save.` : '';
    status.textContent = st(ID.presetStatus) || '';
  });
  return card('Presets', 'saved screens, like WLED',
    chips, note,
    h('div', { class: 'actions' },
      nameInput,
      h('button', { class: 'primary', title: 'Save the current settings under this name (over the preset with that name, or as a new one)', onclick: () => save(nameInput.value.trim(), false) }, 'Save'),
      h('button', { onclick: () => { const n = ask('Save the current settings as a new preset called:', ''); if (n) save(n, true); } }, 'Save as…'),
      h('button', { onclick: () => { if (!loadedName) return toast('Load a preset first.'); const n = ask(`Rename “${loadedName}” to:`, loadedName); if (n && n !== loadedName) rename(n); } }, 'Rename…'),
      h('button', { class: 'danger', onclick: () => remove(nameInput.value.trim()) }, 'Delete'),
    ),
    h('div', { class: 'grid' },
      switchCtl(ID.withLook, 'Save colours and effect with it'),
      switchCtl(ID.withBrightness, 'Save brightness with it'),
    ),
    h('div', { class: 'actions' },
      h('button', { class: 'quiet', onclick: () => { if (confirm('Put the built-in presets back? Presets with the same names are overwritten; your other presets stay.')) post(ID.restore, 'press'); } }, 'Restore built-in presets'),
    ),
    status);
}

// Click on the preview: in draw mode, toggle those LEDs in the drawing; otherwise jump to
// the setting of that area.
function pick(group, area) {
  if (drawMode) {
    const set = drawingFromHex(drawnHex());
    const on = !group.every((k) => set.has(k));
    group.forEach((k) => (on ? set.add(k) : set.delete(k)));
    drawLocal = drawingToHex(set);
    drawSentAt = Date.now();
    dirty = true;
    post(ID.drawn, 'set', { value: drawLocal });
    return;
  }
  focusControl({ big: ID.big, small: ID.small, date: ID.date, icons: ID.weekday }[area]);
}

// What the last NTP sync did (diagnostic entities; NaN = not known yet)
function syncInfo() {
  const p = h('p', { class: 'note' });
  const num = (id) => { const v = Number(val(id)); return val(id) === null || val(id) === undefined || Number.isNaN(v) ? null : v; };
  views.push(() => {
    const at = st(ID.lastSync), src = st(ID.source), c = num(ID.correction), d = num(ID.drift);
    if (!at) { p.textContent = 'Not synced since boot yet.'; return; }
    const parts = [`Last sync ${at}${src ? ` from ${src}` : ''}.`];
    parts.push(c === null ? 'It set the clock from scratch (first sync since boot).'
      : `It moved the clock ${c >= 0 ? 'forward' : 'back'} ${Math.abs(c).toFixed(1)} ms.`);
    if (d !== null) parts.push(`Average drift since boot: ${d.toFixed(1)} ppm (${(Math.abs(d) * 0.0864).toFixed(2)} s a day ${d < 0 ? 'slow' : 'fast'}).`);
    parts.push('It syncs on its own every 15 minutes; only Sync time now shows on the face.');
    p.textContent = parts.join(' ');
  });
  return p;
}

// Schedule: the entries in use (preset not Off), in time order, then any opened with "Add entry"
// (at the end until they get a preset). Entry numbers are only storage slots (the clock checks all
// of them every minute), so they aren't shown. Remove = preset Off and time 00:00: an empty slot,
// tidy in Home Assistant too. Rows aren't reordered while one of them has the focus.
function scheduleRows() {
  const opened = [];
  const used = (k) => (val(SCHEDULE[k].preset) ?? 'Off') !== 'Off';
  const remove = (k) => {
    const i = opened.indexOf(k);
    if (i >= 0) opened.splice(i, 1);
    post(SCHEDULE[k].preset, 'set', { option: 'Off' });
    post(SCHEDULE[k].at, 'set', { value: '00:00:00' });
    dirty = true;
  };
  const rows = SCHEDULE.map((s, k) => h('div', { class: 'sched-row' },
    timeCtl(s.at, null), selectCtl(s.preset, null),
    h('button', { class: 'quiet', title: 'Remove this entry', onclick: () => remove(k) }, '✕')));
  const list = h('div', { class: 'sched' });
  const empty = h('p', { class: 'note' }, 'No entries. To turn the display off at night, use Sleep above.');
  const add = h('button', {
    onclick: () => {
      const k = SCHEDULE.findIndex((_, i) => !used(i) && !opened.includes(i));
      if (k >= 0) { opened.push(k); dirty = true; }
    },
  }, 'Add entry');
  let order = null;
  views.push(() => {
    const inUse = SCHEDULE.map((_, k) => k).filter(used)
      .sort((a, b) => String(val(SCHEDULE[a].at) ?? '').localeCompare(String(val(SCHEDULE[b].at) ?? '')));
    const shown = [...inUse, ...opened.filter((k) => !used(k))];
    const key = shown.join(',');
    if (key !== order && !list.contains(document.activeElement)) {
      order = key;
      list.replaceChildren(...shown.map((k) => rows[k]));
    }
    empty.style.display = shown.length ? 'none' : '';
    add.style.display = shown.length < SCHEDULE.length ? '' : 'none';
  });
  return [list, empty, h('div', { class: 'actions' }, add)];
}

function sleepInfo() {
  const p = h('p', { class: 'note' });
  views.push(() => {
    const now = st(ID.asleep) === 'ON' ? 'Asleep now.' : 'Awake now.';
    p.textContent = `${now} Dark, messages show: only messages and a running countdown, at most at Brightness while asleep. Pop-ups and the hourly show stay off while asleep. Sleep now / Wake now last until the window next starts or ends.`;
  });
  return p;
}

function roomTempInfo() {
  const p = h('p', { class: 'note' });
  views.push(() => {
    const t = val(ID.roomTemp);
    const now = cache.has(ID.roomTemp) && t !== null && Number.isFinite(Number(t)) ? `The clock’s own sensor reads ${Number(t).toFixed(1)} °C, correction included.` : 'No reading from the clock’s own sensor.';
    p.textContent = `${now} To calibrate, put a thermometer next to the clock and change the correction by the difference. Home Assistant’s temperature counts for 30 minutes.`;
  });
  return p;
}
function autoBrightnessInfo() {
  const p = h('p', { class: 'note' });
  views.push(() => {
    const level = Number(val(ID.lightLevel)), share = Number(val(ID.autoNow));
    const known = (id, v) => cache.has(id) && val(id) !== null && Number.isFinite(v);
    const seen = known(ID.lightLevel, level) ? `Light level now: ${level.toFixed(3)}.` : 'No light level yet.';
    const status = st(ID.autoStatus) || '';
    const used = !on(ID.autoOn) ? ''
      : status.startsWith('Learning') ? ` ${status}, at full brightness until then.`
        : status.startsWith('Waiting') ? ' At full brightness until both levels are set, or learned.'
          : known(ID.autoNow, share) ? ` Showing ${Math.round(share)} % of the Display brightness.` : '';
    const lit = st(ID.display) === 'ON' ? ' The Display is on, so its own light counts too: turn it off before setting a level.' : '';
    p.textContent = seen + used + lit;
  });
  return p;
}

function build() {
  const svg = el('svg', { viewBox: '0 0 600 200', class: 'face', role: 'img', 'aria-label': 'What the clock shows now' });
  face = new Face(svg, pick);
  const drawToggle = h('button', { class: 'tool', onclick: () => { drawMode = !drawMode; drawToggle.classList.toggle('on', drawMode); dirty = true; } }, '✎ Draw segments');
  const clearDrawing = h('button', { class: 'tool quiet', onclick: () => { if (confirm('Remove all drawn segments?')) { drawLocal = ''; drawSentAt = Date.now(); dirty = true; post(ID.drawn, 'set', { value: '' }); } } }, 'Clear drawing');
  const previewNote = h('small', {});
  const liveToggle = h('button', { class: 'tool', title: 'Live picture of the LEDs (asks the clock twice a second while this page is on screen)', onclick: () => setLive(!live) }, '● Live');
  views.push(() => { liveToggle.classList.toggle('on', live); svg.classList.toggle('paused', !live); });
  const conn = h('span', { class: 'conn' });
  // Home Assistant can darken the colour itself ("colour brightness"); this page can't undo that
  // (ESPHome's web API has no parameter for it), so say so.
  const cbNote = h('p', { class: 'note' });
  views.push(() => {
    const c = cache.get(ID.display)?.color, max = c ? Math.max(c.r, c.g, c.b) : 255;
    cbNote.textContent = max > 0 && max < 250
      ? `The Display colour is darkened to ${Math.round(max / 2.55)} % by its colour brightness (set by Home Assistant or a preset). Picking a colour here keeps that; set the colour in Home Assistant to undo it.`
      : '';
  });
  const modeNote = h('p', { class: 'note warn' });
  views.push(() => {
    conn.textContent = connected ? '● connected' : '○ reconnecting…';
    conn.classList.toggle('bad', !connected);
    const mode = st(ID.mode);
    modeNote.textContent = mode && mode !== 'Live' ? `Mode is “${mode}”: the clock shows a test pattern or nothing.` : st(ID.display) === 'OFF' ? 'The Display light is off: lit LEDs show grey here.' : '';
    previewNote.textContent = drawMode
      ? 'Drawing: click segments and icons to light them on top of the screen (saved in the preset). Outlined = drawn.'
      : !live
        ? 'Live picture paused (last one shown): the clock isn\u2019t asked for it. Click an area to change what it shows.'
        : faceOk === false
          ? 'No live picture from the clock (GET /face): is the firmware up to date?'
          : 'Live: what the LEDs show now. Click an area to change what it shows.';
    clearDrawing.hidden = !drawMode;
  });

  editor = h('div', { id: 'lc-editor' },
    h('header', {},
      h('a', { href: '#', class: 'back' }, '← Web UI'),
      h('h1', {}, 'LED clock editor'),
      conn),
    h('main', {},
      h('section', { class: 'card preview' },
        svg,
        h('div', { class: 'preview-bar' }, previewNote, h('span', { class: 'tools' }, clearDrawing, drawToggle, liveToggle)),
        modeNote),
      presetBar(),
      card('Layout', 'saved in presets',
        h('div', { class: 'grid' },
          selectCtl(ID.big, 'Big digits'), selectCtl(ID.small, 'Top right (small row)'), selectCtl(ID.date, 'Bottom right (date row)'),
          selectCtl(ID.msStyle, 'Milliseconds'), selectCtl(ID.colon, 'Colon'), switchCtl(ID.weekday, 'Weekday LEDs'), selectCtl(ID.dst, 'DST icon'),
          selectCtl(ID.pmIcon, 'PM icon'), selectCtl(ID.unitIcons, '°C / °F icons'), selectCtl(ID.mdIcons, 'M / D icons')),
        textCtl(ID.text, 'Custom text', { placeholder: 'shown by areas set to Custom text' }),
        h('p', { class: 'note' }, 'Icons: Auto follows what the areas show (PM with 12-hour time after noon, °C/°F with the temperature top right, M/D with the date bottom right). Milliseconds: Simulated keeps the hundreds real and makes up the tens and ones, which no refresh can show (use Refresh “Calm digits, fast rows” or Smooth). In any text, {abg} is one digit with segments a, b and g lit: a top, b top right, c bottom right, d bottom, e bottom left, f top left, g middle. Drawn segments (✎ on the preview) light any LED on top.')),
      card('Behaviour', 'saved in presets',
        h('div', { class: 'grid' },
          selectCtl(ID.anim, 'Animate changes'), numberCtl(ID.animMs, 'Animation time'),
          selectCtl(ID.hourly, 'On the hour')),
        h('h3', {}, 'Alternate view'),
        h('p', { class: 'note' }, 'For the last seconds of each period, areas set here show something else (e.g. the temperature on the big digits for 5 s every 30 s).'),
        h('div', { class: 'grid' },
          selectCtl(ID.altBig, 'Big digits'), selectCtl(ID.altSmall, 'Top right (small row)'), selectCtl(ID.altDate, 'Bottom right (date row)'),
          numberCtl(ID.altEvery, 'Every'), numberCtl(ID.altFor, 'For'))),
      card('Colours and effects', 'saved in presets if “Save colours” is on',
        cbNote,
        h('div', { class: 'grid' },
          lightCtl(ID.display, 'Display', true), selectCtl(ID.effect, 'Effect'), numberCtl(ID.speed, 'Effect speed'),
          lightCtl(ID.accent, 'Accent colour', false), lightCtl(ID.accent2, 'Accent colour 2', false)),
        h('h3', {}, 'Colour per area'),
        h('div', { class: 'grid' },
          selectCtl(ID.bigColour, 'Big digits'), selectCtl(ID.smallColour, 'Top right'),
          selectCtl(ID.dateColour, 'Bottom right'), selectCtl(ID.drawColour, 'Drawn segments'),
          selectCtl(ID.iconColour, 'Icons'), switchCtl(ID.altColour, 'Keep it in the alternate view')),
        h('h3', {}, 'Icons in their digits’ colour'),
        h('p', { class: 'note' }, 'Picked icons take the colour of the digits they sit next to instead of the Icons colour: weekdays, PM, the colon dots and AL1/AL2 the big digits; °C, °F and DST the top right; M and D the bottom right. Each colon dot on its own.'),
        iconDigitsCtl(ID.iconDigits)),
      card('Messages', 'on top of the screen for a while, not saved',
        h('div', { class: 'grid' },
          textCtl(ID.msg, 'Text'), selectCtl(ID.msgArea, 'Area'), numberCtl(ID.msgFor, 'For'), selectCtl(ID.msgStyle, 'Style')),
        h('div', { class: 'actions' },
          h('button', { class: 'primary', onclick: () => post(ID.msgShow, 'press') }, 'Show message'),
          h('button', { onclick: () => post(ID.msgClear, 'press') }, 'Clear messages')),
        h('p', { class: 'note' }, 'For 0 s = until cleared. The Icons area takes icon names: AL1 AL2 PM C F DST M D COLON MON … SUN. From Home Assistant: esphome.<node>_show_text (message, area: big / top / bottom / face / icons, seconds, color: "" / accent / accent2 / #rrggbb / red …, blink) and esphome.<node>_clear_messages; <node> = the node name with _ for - (action_rgb_clock_kitchen).')),
      card('Sleep', 'every day, the display goes dark for a while; clock-wide, not in presets',
        h('div', { class: 'grid' },
          switchCtl(ID.sleepOn, 'Sleep schedule'), timeCtl(ID.sleepAt, 'Sleep at'), timeCtl(ID.wakeAt, 'Wake at'),
          selectCtl(ID.sleepShow, 'While asleep'), numberCtl(ID.sleepLevel, 'Brightness while asleep')),
        h('div', { class: 'actions' },
          h('button', { onclick: () => post(ID.sleepNow, 'press'), title: 'Until the window next starts or ends' }, 'Sleep now'),
          h('button', { onclick: () => post(ID.wakeNow, 'press'), title: 'Until the window next starts or ends' }, 'Wake now')),
        sleepInfo()),
      onlyWith(ID.autoOn, card('Auto brightness', 'follows the light in the room; clock-wide, not in presets',
        h('div', { class: 'grid' },
          switchCtl(ID.autoOn, 'Auto brightness'), numberCtl(ID.autoMin, 'In the dark'),
          numberCtl(ID.autoDark, 'Dark level'), numberCtl(ID.autoBright, 'Bright level'),
          switchCtl(ID.autoLearn, 'Learn both levels from the last days')),
        h('div', { class: 'actions' },
          h('button', { onclick: () => post(ID.setDark, 'press'), title: 'Store the light level now as the dark level' }, 'Set dark level'),
          h('button', { onclick: () => post(ID.setBright, 'press'), title: 'Store the light level now as the bright level' }, 'Set bright level')),
        autoBrightnessInfo(),
        h('p', { class: 'note' }, 'At the bright level the clock shows the full Display brightness; at the dark level, the share under In the dark. Levels you set work at once (0 = not set). Learning first watches the light for 24 hours after a restart, then moves both levels slowly, also ones you set.'))),
      card('Schedule', 'every day, loads a preset at a time', ...scheduleRows()),
      card('Clock', 'clock-wide, not in presets',
        h('div', { class: 'grid' },
          selectCtl(ID.tz, 'Timezone'), numberCtl(ID.tzMsg, 'Show its name for'), numberCtl(ID.presetMsg, 'Show preset name for'),
          switchCtl(ID.h12, '12-hour clock'), switchCtl(ID.leadingZero, 'Leading zero'), selectCtl(ID.unit, 'Temperature unit'),
          selectCtl(ID.cdArea, 'Countdown shows on'), selectCtl(ID.refresh, 'Refresh'), selectCtl(ID.supply, 'Power supply'),
          switchCtl(ID.spinner, 'Spinner top right until the time is synced')),
        onlyWith(ID.cdBeep,
          h('h3', {}, 'Buzzer'),
          h('div', { class: 'grid' }, switchCtl(ID.cdBeep, 'Beep when a countdown ends')),
          h('div', { class: 'actions' },
            h('button', { onclick: () => post(ID.buzzerTest, 'press'), title: 'The countdown beeps, then a short tune' }, 'Test the buzzer'))),
        onlyWith(ID.remote,
          h('h3', {}, 'Remote control'),
          h('div', { class: 'grid' }, switchCtl(ID.remote, "Use the clock's remote"), switchCtl(ID.remoteBeep, 'Beep on each button')),
          h('p', { class: 'note' }, 'Set: next preset. Display colour: next colour; hold for the next effect. Brightness: 10 to 100 %; hold for auto brightness. Count: shows the countdown; Set picks hours, minutes or seconds, + and − change them, Count again starts and pauses it, hold to reset. + and − otherwise: brightness. OK: back to the normal screen, stop the beeping, clear messages.')),
        onlyWith(ID.tempFrom,
          h('h3', {}, 'Temperature'),
          h('div', { class: 'grid' }, selectCtl(ID.tempFrom, 'Temperature from'), numberCtl(ID.tempFix, 'Correction')),
          roomTempInfo()),
        h('h3', {}, 'Time sync'),
        h('div', { class: 'grid' },
          selectCtl(ID.syncShow, 'Manual sync shows'), numberCtl(ID.syncFor, 'For at least')),
        h('div', { class: 'actions' },
          h('button', { onclick: () => post(ID.syncNow, 'press'), title: 'Ask the NTP server now (shows on the face as set above)' }, 'Sync time now')),
        syncInfo()),
      h('p', { class: 'foot' }, 'Changes apply to the clock at once. A preset only changes when you Save. Home Assistant sees new or renamed presets after it reconnects.')),
    h('div', { id: 'lc-toast' }));
  document.body.appendChild(editor);
}

function toast(msg) {
  const t = document.getElementById('lc-toast');
  if (!t) return;
  t.textContent = msg;
  t.classList.add('show');
  clearTimeout(toast.timer);
  toast.timer = setTimeout(() => t.classList.remove('show'), 4000);
}

// ------------------------------------------------------------------ page switching
const STYLE = `
#lc-editor-btn{position:fixed;right:16px;bottom:16px;z-index:10;padding:10px 16px;border-radius:999px;background:#1f6feb;color:#fff;font:600 14px system-ui,sans-serif;text-decoration:none;box-shadow:0 2px 8px #0004}
#lc-editor{--bg:#f6f7f9;--card:#fff;--fg:#1d2330;--muted:#5d6675;--line:#d9dde4;--accent:#1f6feb;--danger:#c62828;--face:#14161a;
  font:15px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;color:var(--fg);background:var(--bg);min-height:100vh}
@media (prefers-color-scheme:dark){#lc-editor{--bg:#111418;--card:#1a1e24;--fg:#e6e9ee;--muted:#9aa3b0;--line:#2c323b;--accent:#4c8dff;--danger:#ef5350;--face:#050608}}
#lc-editor *{box-sizing:border-box}
#lc-editor header{position:sticky;top:0;z-index:5;display:flex;align-items:center;gap:16px;padding:10px 16px;background:var(--card);border-bottom:1px solid var(--line)}
#lc-editor h1{font-size:18px;margin:0;flex:1}
#lc-editor .back{color:var(--accent);text-decoration:none;font-weight:600}
#lc-editor .conn{font-size:13px;color:#2e7d32}#lc-editor .conn.bad{color:var(--danger)}
#lc-editor main{max-width:880px;margin:0 auto;padding:16px;display:grid;gap:16px}
#lc-editor .card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:16px}
#lc-editor h2{font-size:16px;margin:0 0 12px;display:flex;gap:10px;align-items:baseline;flex-wrap:wrap}
#lc-editor h2 small,#lc-editor .note,#lc-editor .foot,#lc-editor .unit,#lc-editor .preview-bar small{color:var(--muted);font-weight:400;font-size:13px}
#lc-editor h3{font-size:14px;margin:16px 0 4px}
#lc-editor .note{margin:6px 0}#lc-editor .warn{color:var(--danger)}
#lc-editor .face{width:100%;height:auto;display:block;color:#fff}
#lc-editor .face-bg{fill:var(--face)}
#lc-editor .face .icon{font-family:system-ui,sans-serif;font-weight:700}
#lc-editor .face rect,#lc-editor .face circle,#lc-editor .face text{cursor:pointer}
#lc-editor .face .face-bg{cursor:default}
#lc-editor .face.paused{opacity:.55}
#lc-editor .face.drawing rect:not(.face-bg):hover,#lc-editor .face.drawing circle:hover{stroke:#fff;stroke-width:1.5}
#lc-editor .face .drawn{stroke:#ffd54a;stroke-width:2;stroke-dasharray:3 2}
#lc-editor .tools{display:inline-flex;gap:8px}
#lc-editor button.tool{padding:5px 12px;font-size:13px}
#lc-editor button.tool.on{background:#ffd54a;border-color:#ffd54a;color:#222}
#lc-editor .preview-bar{display:flex;justify-content:space-between;align-items:center;gap:8px;margin-top:8px;flex-wrap:wrap}
#lc-editor .grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(300px,1fr));gap:8px 20px}
#lc-editor .row{display:flex;align-items:center;gap:8px;min-height:36px;border-radius:8px;transition:background .3s}
#lc-editor .row>span:first-child{flex:0 0 120px;color:var(--muted);font-size:14px}
#lc-editor .row.check>span{flex:1;color:var(--fg)}
#lc-editor .row.flash{background:color-mix(in srgb,var(--accent) 18%,transparent)}
#lc-editor select,#lc-editor input[type=text],#lc-editor input[type=number],#lc-editor input[type=time]{flex:1;min-width:0;font:inherit;padding:6px 8px;border:1px solid var(--line);border-radius:8px;background:var(--bg);color:var(--fg)}
#lc-editor input[type=number]{max-width:110px}
#lc-editor input[type=color]{width:44px;height:32px;border:1px solid var(--line);border-radius:8px;background:none;padding:2px}
#lc-editor input[type=range]{flex:1;min-width:60px}
#lc-editor input[type=checkbox]{width:18px;height:18px;accent-color:var(--accent)}
#lc-editor button{font:inherit;padding:7px 14px;border-radius:8px;border:1px solid var(--line);background:var(--bg);color:var(--fg);cursor:pointer}
#lc-editor button:hover{border-color:var(--accent)}
#lc-editor button.primary{background:var(--accent);border-color:var(--accent);color:#fff}
#lc-editor button.danger{color:var(--danger)}
#lc-editor button.quiet{border-style:dashed;color:var(--muted)}
#lc-editor .actions{display:flex;flex-wrap:wrap;gap:8px;margin:10px 0}
#lc-editor .actions input{flex:1 1 160px}
#lc-editor .chips{display:flex;flex-wrap:wrap;gap:8px}
#lc-editor .chip{border-radius:999px}
#lc-editor .chip.active{background:var(--accent);border-color:var(--accent);color:#fff}
#lc-editor .chip:disabled{opacity:.5;cursor:default}
#lc-editor .status{font-size:13px;color:var(--muted);margin:4px 0 0;min-height:1.2em}
#lc-editor .seg{display:inline-flex;border:1px solid var(--line);border-radius:8px;overflow:hidden}
#lc-editor .seg[hidden]{display:none}
#lc-editor .seg button{border:0;border-radius:0;padding:5px 10px;font-size:13px}
#lc-editor .seg button.on{background:var(--accent);color:#fff}
#lc-editor .sched{display:grid;gap:8px}
#lc-editor .sched-row{display:grid;grid-template-columns:130px 1fr auto;gap:8px;align-items:center}
#lc-toast{position:fixed;left:50%;bottom:20px;transform:translateX(-50%);background:#323232;color:#fff;padding:10px 16px;border-radius:8px;opacity:0;transition:opacity .3s;pointer-events:none;max-width:90vw}
#lc-toast.show{opacity:1}
@media (max-width:520px){#lc-editor .row>span:first-child{flex-basis:96px}#lc-editor .sched-row{grid-template-columns:110px 1fr auto}}
`;

function route() {
  const want = location.hash === '#editor';
  const app = document.querySelector('esp-app');
  if (want && !editor) {
    build();
    setTimeout(backfill, 3000);
  }
  if (editor) editor.hidden = !want;
  if (app) app.style.display = want ? 'none' : '';
  btn.hidden = want;
  if (want) document.title = 'LED clock editor';
  else if (document.title === 'LED clock editor') document.title = stockTitle;
  if (want) { dirty = true; window.scrollTo(0, 0); }
}

const stockTitle = document.title;
// The stock page has no viewport tag: without one, phones render it 980 px wide, scaled down
if (!document.querySelector('meta[name=viewport]'))
  document.head.appendChild(Object.assign(document.createElement('meta'), { name: 'viewport', content: 'width=device-width, initial-scale=1' }));
document.head.appendChild(Object.assign(document.createElement('style'), { textContent: STYLE }));
const btn = Object.assign(document.createElement('a'), { id: 'lc-editor-btn', href: '#editor', textContent: '✎ Editor' });
document.body.appendChild(btn);
window.addEventListener('hashchange', route);
route();

// The live picture: GET /face, 6 characters per LED. Asked for only while the editor is shown
// (not the stock page), the tab is visible and Live is on; one request at a time, every 500 ms
// (every 5 s after a failure). The clock stops building it 3 s after the last request.
function setLive(on) {
  live = on; dirty = true;
  try { localStorage.setItem('lc-editor-live', on ? '1' : '0'); } catch { /* private mode */ }
}
(async function pollFace() {
  for (;;) {
    if (!editor || editor.hidden || document.hidden || !live) { await sleep(300); continue; }
    try {
      const r = await fetch(HERE + 'face', { cache: 'no-store' });
      if (!r.ok) throw new Error(r.status);
      const t = await r.text();
      if (t !== faceText || faceOk !== true) { faceText = t; faceOk = true; dirty = true; }
      await sleep(t ? 500 : 100); // empty: the clock starts building it on the first request
    } catch {
      if (faceOk !== false) { faceOk = false; dirty = true; }
      await sleep(5000);
    }
  }
})();

// Redraw: controls when something changed, the preview when a new picture came in.
setInterval(() => {
  if (!editor || editor.hidden || !dirty) return;
  dirty = false;
  for (const v of views) v();
  face.draw(faceText, drawingFromHex(drawnHex()), drawMode);
}, 100);
