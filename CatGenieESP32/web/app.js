'use strict';
const $ = id => document.getElementById(id);
const ERRORS = {
  1: ['Water sensor needs cleaning', 'It reads high with an empty bowl. Wipe the sensor; this clears by itself.'],
  2: ['Bowl did not fill correctly', 'Check that the water supply is on and that the bowl was empty to begin with.'],
  3: ['Water did not drain', 'Check the drain hose and pump for a blockage.'],
  4: ['Dryer fuse open', 'The dryer has no power through its thermal fuse. Let it cool and check it before trying again.'],
  5: ['No program selected', 'Choose a program first.'],
  6: ['Program is not valid', 'Open Programs and check or restore the program.'],
  7: ['Safety time limit reached', 'The water or dryer stayed on too long and was switched off.'],
  11: ['Stopped by hand', ''], 12: ['Error set over MQTT', ''],
  99: ['Power was restored', 'Check the bowl, then continue. Automatic mode resumes by itself after 3 minutes.']
};
const PHASES = ['', 'Scooping', 'Washing', 'Drying'];
const NAMES = {water: 'water', dryer: 'dryer', drain: 'drain pump', bowl: 'bowl', scoop: 'scoop arm', dose: 'dosage pump'};
const PARTS = [
  ['bowl', 'Bowl', '20 minutes', ['stop', 'ccw', 'cw'], ['Stop', 'Counter-clockwise', 'Clockwise']],
  ['scoop', 'Scoop arm', '20 seconds', ['stop', 'up', 'down'], ['Stop', 'Up', 'Down']],
  ['drain', 'Drain pump', '2 minutes', ['off', 'on'], ['Off', 'On']],
  ['water', 'Water valve', '110 seconds', ['off', 'on'], ['Off', 'On']],
  ['dose', 'Dosage pump', '10 seconds', ['off', 'on'], ['Off', 'On']],
  ['dryer', 'Dryer', '15 minutes', ['off', 'on'], ['Off', 'On']]
];
let st = null, loadedSettings = false, toastTimer;

function toast(text) {
  $('toast').textContent = text; $('toast').hidden = false;
  clearTimeout(toastTimer); toastTimer = setTimeout(() => $('toast').hidden = true, 5000);
}
async function api(path, data) {
  const o = data === undefined ? {} : {
    method: 'POST', headers: {'X-CatGenie': '1'}, body: data instanceof FormData ? data : new URLSearchParams(data).toString()
  };
  if (o.body && !(data instanceof FormData)) o.headers['Content-Type'] = 'text/plain';
  o.signal = AbortSignal.timeout(data instanceof FormData ? 180000 : 8000);
  const r = await fetch('/api/' + path, o);
  const j = await r.json().catch(() => ({}));
  if (!r.ok) throw Object.assign(new Error(j.error || 'Request failed (' + r.status + ')'), {answered: true});
  return j;
}
async function send(path, data, done) {
  try { await api(path, data); if (done) toast(done); await refresh(); return true; }
  catch (e) { toast(e.answered ? e.message : 'The controller did not answer.'); await refresh(); return false; }
}
const cmd = (what, extra) => send('cmd', {do: what, ...extra});
const mins = s => s >= 60 ? Math.ceil(s / 60) + ' min' : s + ' s';

function show(s) {
  const real = s.error > 1 && s.error < 99;
  let head = 'Ready', text = s.auto ? 'Waiting for the cat.' : 'Automatic cleaning is off.';
  if (s.state) { head = PHASES[s.state]; text = 'About ' + mins(s.remaining) + ' left, program ' + s.running + '.'; }
  else if (s.error === 99) { head = 'Restarted'; text = ''; }
  else if (real) { head = 'Stopped'; text = 'Nothing runs until the problem is cleared.'; }
  else if (s.service) { head = 'Service mode'; text = 'Normal cleaning is paused.'; }
  else if (s.pending) { head = 'Waiting to clean'; text = s.locked ? 'Cleaning is on hold.' : s.quiet ? 'Starts after quiet hours.' : 'Starts when the cat has gone.'; }
  else if (s.startIn) { head = 'Cleaning soon'; text = 'Starts in ' + mins(s.startIn) + '.'; }
  else if (s.cat) { head = 'Cat visiting'; text = 'Cleaning waits until the cat has gone.'; }
  else if (s.locked) text = 'Cleaning is on hold.';
  $('headline').textContent = head; $('detail').textContent = text;

  const e = ERRORS[s.error];
  $('alert').hidden = !s.error;
  if (s.error) {
    $('alertTitle').textContent = e ? e[0] : 'Error ' + s.error;
    $('alertText').textContent = e ? e[1] : '';
    $('clear').textContent = s.error === 99 ? 'Continue' : 'Clear';
  }
  const m = $('main');
  m.textContent = s.state ? 'Stop cleaning' : 'Start cleaning';
  m.disabled = !s.state && (real || s.error === 99 || s.service || s.locked || s.catRecent);
  $('auto').checked = s.auto; $('lock').checked = s.locked; $('childlock').checked = s.childLock; $('serviceOn').checked = s.service;
  $('auto').disabled = $('lock').disabled = $('childlock').disabled = s.service;
  if (document.activeElement !== $('selected')) $('selected').value = s.selected;

  $('progress').style.strokeDasharray = (s.total ? Math.min(100, 100 - 100 * s.remaining / s.total) : 0) + ' 100';
  $('progress').style.opacity = s.state ? 1 : 0;
  const level = s.water > 850 ? 120 : s.water > 580 ? 70 : 0;
  $('waterFill').style.transform = 'translateY(' + (180 - level) + 'px)';
  $('spin').setAttribute('class', s.out.bowl ? (s.out.bowlDir ? 'cw' : 'ccw') : '');
  $('cat').textContent = s.cat ? 'Here now' : s.catRecent ? 'Left within the last minute' : 'Not seen';
  $('water').textContent = s.water;
  $('outs').textContent = Object.keys(NAMES).filter(k => s.out[k]).map(k => NAMES[k]).join(', ') || 'Nothing';
  $('clock').textContent = s.clock < 0 ? 'Not set yet' : clock(s.clock);

  for (const b of document.querySelectorAll('#parts button')) {
    const {part, action} = b.dataset, on = s.out[part], dir = s.out[part + 'Dir'];
    b.disabled = !s.service;
    b.setAttribute('aria-pressed', action === 'stop' || action === 'off' ? !on : action === 'on' ? on : on && dir === (action === 'cw' || action === 'down'));
  }
}
const clock = m => String(m / 60 | 0).padStart(2, '0') + ':' + String(m % 60).padStart(2, '0');

async function refresh() {
  try { st = await api('status'); $('offline').hidden = true; show(st); }
  catch (e) { $('offline').hidden = false; $('main').disabled = true; }
}
async function loop() { await refresh(); setTimeout(loop, document.hidden ? 10000 : 1500); }

async function loadTask() {
  try {
    const t = await api('tasklist/' + $('slot').value);
    $('text').value = t.text;
    $('taskInfo').textContent = t.error || t.steps + ' steps, up to ' + Math.ceil(t.seconds / 60) + ' minutes';
  } catch (e) { toast('Could not load the program.'); }
}
async function loadSettings() {
  try {
    const c = await api('config'), s = await api('system');
    for (const el of $('cfg').elements) {
      if (!el.name) continue;
      if (el.type === 'checkbox') el.checked = c[el.name];
      else el.value = el.type === 'time' ? clock(c[el.name]) : c[el.name];
    }
    for (const el of $('sys').elements) if (el.name && el.type !== 'password' && el.type !== 'checkbox') el.value = s[el.name] ?? '';
    $('net').textContent = s.sim ? 'Simulator: network settings are not saved.' : s.ap ? 'Setup network is active. Enter your Wi-Fi details.' :
      'Connected to ' + s.ssid + ' at ' + s.ip + ', signal ' + s.rssi + ' dBm' + (s.mqttHost ? ', MQTT ' + (s.mqttOk ? 'connected' : 'not connected') : '') + '.';
    $('noPass').hidden = !s.hasPassword;
    $('version').textContent = 'Installed version: ' + s.version;
    $('sim').hidden = !s.sim;
    loadedSettings = true;
  } catch (e) { toast('Could not load settings.'); }
}
function route() {
  const id = ['home', 'programs', 'service', 'settings'].find(x => '#' + x === location.hash) || 'home';
  for (const s of document.querySelectorAll('main>section')) s.hidden = s.id !== id;
  for (const a of document.querySelectorAll('nav a')) a.hash === '#' + id ? a.setAttribute('aria-current', 'page') : a.removeAttribute('aria-current');
  if (id === 'programs') loadTask();
  if (id === 'settings') loadSettings();
}

const TASKS = ['Full clean', 'Wash and dry', 'Dry only', 'Custom', 'Custom'];
for (const sel of [$('selected'), $('slot'), $('cfg').catTask, $('cfg').powerTask]) {
  if (sel.name === 'powerTask') sel.add(new Option('Do nothing', 0));
  TASKS.forEach((t, i) => sel.add(new Option(i + 1 + ': ' + t, i + 1)));
}
for (const [part, name, limit, actions, labels] of PARTS) {
  const d = document.createElement('div'); d.className = 'part';
  d.innerHTML = '<span>' + name + '<small>Limit ' + limit + '</small></span>';
  actions.forEach((a, i) => {
    const b = document.createElement('button'); b.textContent = labels[i]; b.dataset.part = part; b.dataset.action = a; b.disabled = true;
    b.onclick = () => cmd('output', {name: part, action: a}); d.append(b);
  });
  $('parts').append(d);
}
$('main').onclick = () => cmd(st && st.state ? 'stop' : 'start');
$('off').onclick = () => cmd('off');
$('clear').onclick = () => cmd('clear');
$('selected').onchange = e => { const v = e.target.value; e.target.blur(); cmd('select', {list: v}); };
for (const [id, c] of [['auto', 'auto'], ['lock', 'lock'], ['childlock', 'childlock'], ['serviceOn', 'service']])
  $(id).onchange = e => cmd(c, {on: e.target.checked ? 1 : 0});
$('slot').onchange = loadTask;
$('file').onchange = async e => {
  const f = e.target.files[0];
  if (f) { $('text').value = await f.text(); $('taskInfo').textContent = 'Not saved yet'; }
  e.target.value = '';
};
$('saveTask').onclick = async () => { if (await send('tasklist/' + $('slot').value, {text: $('text').value}, 'Program saved')) loadTask(); };
$('resetTask').onclick = async () => {
  if (confirm('Replace this program with the built-in one?') && await send('tasklist/' + $('slot').value, {}, 'Built-in program restored')) loadTask();
};
$('cfg').onsubmit = e => {
  e.preventDefault();
  const d = {};
  for (const el of e.target.elements) if (el.name) {
    if (el.type === 'checkbox') d[el.name] = el.checked ? 1 : 0;
    else if (el.type === 'time') { const [h, m] = (el.value || '00:00').split(':'); d[el.name] = h * 60 + +m; }
    else d[el.name] = el.value;
  }
  send('config', d, 'Cleaning settings saved');
};
$('sys').onsubmit = e => {
  e.preventDefault();
  const d = {};
  for (const el of e.target.elements) if (el.name) {
    if (el.type === 'checkbox') d[el.name] = el.checked ? 1 : 0;
    else if (el.type !== 'password' || el.value) d[el.name] = el.value;
  }
  send('system', d, 'Saved. The controller is restarting.');
};
$('update').onsubmit = async e => {
  e.preventDefault();
  const f = e.target.fw.files[0], d = new FormData();
  d.append('fw', f);
  toast('Installing. Do not switch off the power.');
  await send('update', d, 'Installed. The controller is restarting.');
};
for (const el of document.querySelectorAll('[data-sim]')) el.onchange = () => api('sim', {what: el.dataset.sim, on: el.checked ? 1 : 0});
addEventListener('hashchange', route);
route(); loadSettings(); loop();
