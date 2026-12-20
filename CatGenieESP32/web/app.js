'use strict';
const $ = id => document.getElementById(id);
const all = (q, r = document) => [...r.querySelectorAll(q)];
const ERRORS = {
  1: ['Water sensor needs cleaning', 'The water sensor reads high with an empty bowl. Wipe it, and this clears by itself.'],
  2: ['The bowl did not fill', 'Check that the water supply is on and that the bowl was empty to begin with.'],
  3: ['The water did not drain', 'Check the drain hose and pump for a blockage.'],
  4: ['The dryer has no power', 'Its thermal fuse is open. Let it cool and check it before trying again.'],
  5: ['No program selected', 'Choose a program first.'],
  6: ['The program is not valid', 'Open Programs and check or restore it.'],
  7: ['Safety limit reached', 'The water or dryer stayed on too long and was switched off.'],
  11: ['Stopped by hand', 'Clear this when you are ready to clean again.'],
  12: ['Stopped over MQTT', 'Your home automation reported an error.'],
  99: ['Power was restored', 'Check the bowl, then continue. With a cat sensor, automatic cleaning resumes by itself 3 minutes after start-up.']
};
const PROGRAMS = ['Full clean', 'Wash and dry', 'Dry only', 'Custom 1', 'Custom 2'];
const NAMES = {water: 'Water', dryer: 'Dryer', drain: 'Drain pump', bowl: 'Bowl', scoop: 'Scoop arm', dose: 'Soap pump'};
const PARTS = [
  ['bowl', '20 minutes', [['stop', 'Stop'], ['ccw', 'Left'], ['cw', 'Right']]],
  ['scoop', '20 seconds', [['stop', 'Stop'], ['up', 'Up'], ['down', 'Down']]],
  ['water', '110 seconds', [['off', 'Off'], ['on', 'On']]],
  ['drain', '2 minutes', [['off', 'Off'], ['on', 'On']]],
  ['dose', '10 seconds', [['off', 'Off'], ['on', 'On']]],
  ['dryer', '15 minutes', [['off', 'Off'], ['on', 'On']]]
];
const ZONES = [
  ['Eastern (Toronto, New York)', 'EST5EDT,M3.2.0,M11.1.0'], ['Central (Winnipeg, Chicago)', 'CST6CDT,M3.2.0,M11.1.0'],
  ['Mountain (Calgary, Denver)', 'MST7MDT,M3.2.0,M11.1.0'], ['Arizona', 'MST7'], ['Pacific (Vancouver, Los Angeles)', 'PST8PDT,M3.2.0,M11.1.0'],
  ['Alaska', 'AKST9AKDT,M3.2.0,M11.1.0'], ['Hawaii', 'HST10'], ['Atlantic (Halifax)', 'AST4ADT,M3.2.0,M11.1.0'],
  ["Newfoundland (St. John's)", 'NST3:30NDT,M3.2.0,M11.1.0'], ['UK and Ireland', 'GMT0BST,M3.5.0/1,M10.5.0'],
  ['Central Europe', 'CET-1CEST,M3.5.0,M10.5.0/3'], ['Eastern Europe', 'EET-2EEST,M3.5.0/3,M10.5.0/4']
];
let st = null, cfg = null, sending = 0, restarting = 0, scoopDown = false, seenAt = 0, lastSum = -1, movedAt = 0, slot = 1, editing = false, toastTimer;
const plans = {};                                    // parsed programs, by slot

// ---------------------------------------------------------------- talking to the controller

function toast(text) {
  $('toast').textContent = text; $('toast').hidden = false;
  clearTimeout(toastTimer); toastTimer = setTimeout(() => $('toast').hidden = true, 5000);
}
async function api(path, data) {
  const o = {signal: AbortSignal.timeout(8000)};
  if (data !== undefined) Object.assign(o, {method: 'POST', headers: {'X-CatGenie': '1', 'Content-Type': 'text/plain'}, body: new URLSearchParams(data).toString()});
  const r = await fetch('/api/' + path, o), j = await r.json().catch(() => ({}));
  if (!r.ok) throw Object.assign(new Error(j.error || 'Request failed (' + r.status + ')'), {answered: true});
  return j;
}
async function send(path, data, done) {
  let ok = true;
  sending++;
  try { await api(path, data); if (done) toast(done); }
  catch (e) { ok = false; toast(e.answered ? e.message : 'The controller did not answer. Check that it has power.'); }
  sending--;
  await refresh();
  return ok;
}
const cmd = (what, extra, done) => send('cmd', {do: what, ...extra}, done);

async function refresh() {
  try {
    const s = await api('status');
    if (sending) return;                             // a newer answer is on its way
    if (restarting && Date.now() > restarting) { restarting = 0; loadSettings(); }
    if (!restarting) $('offline').hidden = true;
    seenAt = Date.now();
    const sum = s.state ? s.phases[0] + s.phases[1] + s.phases[2] : -1;
    if (sum !== lastSum || !s.state) { lastSum = sum; movedAt = seenAt; }
    show(st = s); showTimers(); visitShow(s);
  } catch (e) {
    $('offline').textContent = restarting ? 'Restarting. If you changed the Wi-Fi, reconnect to that network.' : 'Connection lost. Trying again…';
    $('offline').hidden = false; $('main').disabled = true;
  }
}
async function loop() { await refresh(); setTimeout(loop, document.hidden ? 10000 : 1500); }
function expectRestart() { restarting = Date.now() + 4000; $('offline').textContent = 'Restarting…'; $('offline').hidden = false; }

// ---------------------------------------------------------------- wording

const localTime = m => ((m / 60 | 0) % 12 || 12) + ':' + String(m % 60).padStart(2, '0') + (m < 720 ? ' am' : ' pm');
const timer = s => (s / 60 | 0) + ':' + String(Math.floor(s % 60)).padStart(2, '0');
const mins = s => s >= 60 ? Math.ceil(s / 60) + ' min' : s + ' s';
const levels = () => cfg || {sensService: 350, sensFree: 580, sensFull: 850};
// Metal probes only tell dry from wet, and read low: their gauge spans only the range they reach.
const probeCal = () => { try { return JSON.parse(localStorage.probeCal || '{}'); } catch (e) { return {}; } };
const gaugeMax = () => !(cfg && cfg.probe) ? 1023 : Math.min(1023, Math.max(150, cfg.sensFull * 1.6, (probeCal().wet || 0) * 1.15));
const probeWord = (w, l) => w > l.sensFull ? 'Water at the probes' : w > l.sensService ? 'Unclear' : 'Dry';

function describe(s) {                               // [mood, headline, detail]
  if (s.state) {
    const end = s.clock < 0 ? '' : ', done around ' + localTime((s.clock + Math.ceil(s.remaining / 60)) % 1440);
    return [['', 'scoop', 'wash', 'dry'][s.state], ['', 'Scooping', 'Washing', 'Drying'][s.state], mins(s.remaining) + ' left' + end + '.'];
  }
  if (s.error === 99 && s.interrupted && !s.state) return ['idle', 'Power was restored', 'A cleaning was interrupted. Resume or cancel it below. Continue only dismisses this.'];
  if (s.error > 1) { const e = ERRORS[s.error] || ['Error ' + s.error, '']; return [s.error === 99 ? 'idle' : 'bad', ...e]; }
  if (s.service) return ['soon', 'Test mode', 'Normal cleaning is paused. Leave test mode on the Test page.'];
  if (s.pending) return ['soon', 'Waiting to clean', s.locked ? 'Cleaning is on hold.' : s.quiet ? 'Starts after quiet hours.' : 'Starts once the cat has gone.'];
  if (s.startIn) return ['soon', 'Cleaning soon', 'Starts in ' + mins(s.startIn) + '.'];
  if (s.catKind === 2 && s.catMm < 0 && !s.ignoreCat) return ['bad', 'No cat sensor signal', 'Cleaning waits until the sensor answers.'];
  if (s.cat && !s.ignoreCat) return ['cat', 'Cat in the bowl', 'Cleaning waits until the cat has gone.'];
  if (s.locked) return ['idle', 'On hold', 'Cleaning resumes within an hour, or when you release the hold.'];
  if (!s.catKind) return ['idle', 'Ready', 'Starts by hand only, because the cat sensor is off.'];
  return ['idle', 'Ready', s.auto ? 'Cleans by itself after the next visit.' : 'Automatic cleaning is off.'];
}
function whyNot(s) {
  if (s.state || s.error > 1 || s.service) return '';
  if (s.locked) return 'Release the hold to start.';
  if (s.ignoreCat) return '';
  if (s.catKind === 2 && s.catMm < 0) return 'The distance sensor does not answer, so this counts as a cat. Check its wiring.';
  if (s.cat) return 'An unplugged cat sensor also shows as a cat. You can ignore it on the Test page.';
  return s.catRecent ? 'You can start a minute after the cat has left.' : '';
}

// ---------------------------------------------------------------- live view

const flag = (id, on, name = 'on') => $(id).classList.toggle(name, !!on);
function show(s) {
  const [mood, head, text] = describe(s), o = s.out, bad = !s.state && s.error > 1;
  $('stage').dataset.mood = mood;
  if ($('headline').textContent !== head) $('headline').textContent = head;
  $('detail').textContent = text; $('why').textContent = whyNot(s);
  document.title = (s.state ? head + ', ' + mins(s.remaining) + ' left' : head) + ' - CatGenie';

  const m = $('main');
  m.textContent = s.state ? 'Stop cleaning' : s.error === 99 ? 'Continue' : bad ? 'Clear and go on' : 'Start cleaning';
  m.disabled = !s.state && !bad && (s.service || s.locked || (s.catRecent && !s.ignoreCat));
  $('pick').hidden = s.state || bad || s.service;
  if (document.activeElement !== $('selected')) $('selected').value = s.selected;
  $('run').hidden = !s.state;
  $('progress').hidden = !s.state;
  if (s.state) showRun(s);
  $('ignore').checked = !!s.ignoreCat; $('ignoring').hidden = !s.ignoreCat;
  $('ignoring').firstChild.textContent = 'The cat sensor is ignored for ' + mins(s.ignoreCat) + '. Check that the cat is not in the machine before you start anything.';
  $('intr').hidden = !s.interrupted || !!s.state;
  if (s.interrupted) {
    const n = s.interrupted, part = /^(Scooping|Washing)$/.test(n) ? 'the ' + n.toLowerCase() : n;
    $('intr').firstChild.textContent = 'Power was lost during ' + n + (s.intrList ? ' of ' + PROGRAMS[s.intrList - 1] : '') + '. Resume drains the bowl and raises the arm, then ' +
      (n === 'Drying' ? 'carries on drying.' : 'redoes ' + part + ' and carries on.') + ' Cancel only drains and raises the arm. ' +
      (s.resumeIn >= 0 ? 'Resumes by itself in ' + mins(s.resumeIn) + ' unless the cat is seen.' : 'Check that the cat is not inside first.');
  }
  $('notice').hidden = s.error !== 1;
  $('notice').firstChild.textContent = ERRORS[1][1];

  for (const [id, v] of [['auto', s.auto], ['lock', s.locked], ['childlock', s.childLock], ['serviceOn', s.service]]) $(id).checked = v;
  $('noCat').hidden = !!s.catKind;
  $('auto').disabled = s.service || s.error === 99 || !s.catKind; $('lock').disabled = $('childlock').disabled = s.service;
  const left = cfg && cfg.forceHours && s.auto && !s.state ? Math.max(0, cfg.forceHours - s.idle / 3600) : 0;
  $('single').hidden = !!s.state;
  for (const b of all('[data-stage]')) b.disabled = s.error > 1 || s.service || s.locked || (s.catRecent && !s.ignoreCat);
  $('autoNote').textContent = !s.catKind ? 'Needs a cat sensor' : 'Cleans after the cat has left' + (left ? ', or in ' + (left > 1 ? Math.round(left) + ' hours' : 'under an hour') + ' at the latest' : '');

  if (o.scoop) scoopDown = !o.scoopDir; else if (!s.state && !s.service) scoopDown = false;
  flag('arm', scoopDown, 'down'); flag('kitty', s.cat && !s.ignoreCat); flag('stream', o.water); flag('soap', o.dose); flag('drainpipe', o.drain); flag('heat', o.dryer);
  $('litter').setAttribute('class', o.bowl ? (o.bowlDir ? 'cw' : 'ccw') : '');
  const l = levels(), depth = s.water > l.sensFull ? 92 : s.water > l.sensFree ? 60 : 0;
  $('waterFill').style.transform = 'translateY(' + (120 - depth) + 'px)';
  const running = Object.keys(NAMES).filter(k => o[k]).map(k => NAMES[k]);
  $('scene').setAttribute('aria-label', 'Cleaning bowl. ' + (running.length ? 'Running: ' + running.join(', ') : 'Nothing running'));

  const far = s.catMm < 0 ? 'no answer' : s.catMm > 2000 ? 'nothing in range' : s.catMm + ' mm';
  $('catLive').textContent = s.catKind === 2 ? far : 'sensor off';
  const cat = !s.catKind ? 'Sensor off' : s.ignoreCat ? 'Sensor ignored' : s.catKind === 2 && s.catMm < 0 ? 'Sensor not answering' : s.cat ? 'Here now' : s.catRecent ? 'Just left' : 'Not seen';
  $('cat').textContent = cat;
  const probe = cfg && cfg.probe;
  $('waterWord').textContent = (probe ? probeWord(s.water, l) : s.water > l.sensFull ? 'Full' : s.water > l.sensFree ? 'Part full' : s.water > l.sensService ? 'Unclear' : 'Empty') + ' (' + s.water + ')';
  $('waterLive').textContent = s.water;
  $('probeCal').hidden = !probe;
  if (probe) {
    const c = probeCal();
    $('probeState').textContent = probeWord(s.water, l).toLowerCase();
    $('probeDry').textContent = c.dry ?? '–'; $('probeWet').textContent = c.wet ?? '–';
  }
  $('outs').textContent = running.join(', ') || 'Nothing';
  $('clock').textContent = s.clock < 0 ? 'Waiting for internet time' : localTime(s.clock);
  $('quietClock').textContent = s.clock < 0 ? 'They are ignored until the clock is set.' : 'It is ' + localTime(s.clock) + ' now.';
  for (const g of all('.gauge')) drawGauge(g, s.water);

  $('serviceRead').textContent = 'Cat: ' + cat.toLowerCase() + (s.catKind === 2 && s.catMm >= 0 ? ' (' + far + ')' : '') + '. Water sensor: ' + s.water + '.';
  if (window.flowLive) flowLive(s);
  for (const b of all('#parts button')) {
    const {part, action} = b.dataset, on = o[part], dir = o[part + 'Dir'];
    b.disabled = !s.service;
    b.setAttribute('aria-pressed', action === 'stop' || action === 'off' ? !on : action === 'on' ? on : on && dir === (action === 'cw' || action === 'down'));
    b.closest('.part').classList.toggle('live', on);
  }
}
function drawGauge(g, value) {
  const l = levels(), max = gaugeMax(), key = [l.sensService, l.sensFree, l.sensFull, max].join();
  if (g.dataset.key !== key) {
    g.dataset.key = key;
    g.innerHTML = '<i></i>' + [['sensService', 'Dirty'], ['sensFree', 'Empty'], ['sensFull', 'Full']]
      .map(([k, t]) => '<b style="left:' + Math.min(100, l[k] / max * 100) + '%"><span>' + t + '</span></b>').join('');
  }
  g.firstChild.style.width = Math.min(100, value / max * 100) + '%';
}
function showRun(s) {
  $('track').firstChild.style.width = (s.total ? Math.min(100, 100 - 100 * s.remaining / s.total) : 0) + '%';
  const li = all('#phases li'), p = plans[s.running];
  li.forEach((x, i) => x.classList.toggle('on', i + 1 === s.state));
  if (!p) { getPlan(s.running); return; }
  if (!p.total) return;
  if (s.stage) { li.forEach((x, i) => x.hidden = i + 1 !== s.stage); return; }
  // Each label is as wide as its phase, so it lines up with the bar.
  const dry = p.dry ?? p.total, wash = Math.min(p.wash ?? dry, dry);
  [wash, dry - wash, p.total - dry].forEach((t, i) => { li[i].hidden = !t; li[i].style.flexGrow = t / p.total * 10; });
}
const STAGES = ['Scoop', 'Wash', 'Dry'];
function planned(s) {                                // seconds each stage should take
  if (s.stage) return STAGES.map((x, i) => i + 1 === s.stage ? s.total : 0);
  const p = plans[s.running];
  if (!p || !p.total) return null;
  const dry = p.dry ?? p.total, wash = Math.min(p.wash ?? dry, dry);
  return [wash, dry - wash, p.total - dry];
}
function stepName(s) {
  const o = s.out, d = [];
  if (s.wait === 1) return 'Filling with water';
  if (s.wait === 2) return 'Checking that the bowl is empty';
  if (o.water) d.push('water running');
  if (o.drain) d.push('draining');
  if (o.dose) d.push('adding soap');
  if (o.scoop) d.push(o.scoopDir ? 'arm going up' : 'arm going down');
  if (o.dryer && !d.length) d.push('drying');
  if (o.bowl && d.length < 2) d.push(o.bowlDir ? 'bowl turning right' : 'bowl turning left');
  const t = d.join(', ') || 'pausing';
  return t[0].toUpperCase() + t.slice(1);
}
function health(s) {
  const quiet = (Date.now() - seenAt) / 1000;
  if (quiet > (document.hidden ? 25 : 8)) return ['stuck', 'No answer from the controller for ' + timer(quiet) + '. It cannot be followed right now.'];
  if (seenAt - movedAt > 8000) return ['stuck', 'Stuck. The program has not moved for ' + timer((Date.now() - movedAt) / 1000) + '. Press All off.'];
  if (s.slowDrain) return ['slow', 'Draining slowly. The pump has run for over a minute and there is still water in the bowl. Check the drain hose.'];
  if (s.wait === 1 && s.stepFor > s.stepMax * .75) return ['slow', 'Filling slowly. Cleaning stops if the bowl is not full in ' + Math.max(0, s.stepMax - s.stepFor) + ' s. Check the water supply.'];
  return ['ok', 'Running normally, step ' + s.step + ' of ' + s.steps];
}
// Runs twice a second, so the timers count smoothly between answers.
function showTimers() {
  const s = st;
  if (!s) return;
  const extra = Math.min(3, (Date.now() - seenAt) / 1000);
  for (const e of all('.partFor')) { const t = s.onFor[e.dataset.part]; e.textContent = t === undefined ? e.dataset.limit : 'On for ' + timer(t + extra); }
  if (!s.state) return;
  const plan = planned(s), [level, text] = health(s);
  if ($('health').textContent !== text) $('health').textContent = text;
  $('health').className = level; $('progress').className = 'card ' + level;
  $('stages').innerHTML = STAGES.map((name, i) => {
    const on = i + 1 === s.state, t = s.phases[i], skip = !t && !on && (s.stage || i + 1 < s.state || (plan && !plan[i]));
    const about = plan && plan[i] ? timer(plan[i]) : '';
    return '<li class="' + (on ? 'on' : t ? 'done' : '') + '"><span>' + name + '</span><span>' +
      (skip ? 'Skipped' : on ? timer(t + extra) + (about && ' of up to ' + about) : t ? 'Done in ' + timer(t) : about ? 'Next, up to ' + about : 'Next') + '</span></li>';
  }).join('');
  const now = Math.min(s.stepMax, s.stepFor + extra);
  $('step').textContent = stepName(s);
  $('stepTime').textContent = timer(now) + (s.wait === 1 ? ' of at most ' : ' of ') + timer(s.stepMax);
  $('stepBar').firstChild.style.width = (s.stepMax ? 100 * now / s.stepMax : 0) + '%';
  $('partTimes').innerHTML = Object.keys(NAMES).filter(k => s.onFor[k] !== undefined)
    .map(k => '<li><span>' + NAMES[k] + '</span><span>On for ' + timer(s.onFor[k] + extra) + '</span></li>').join('');
}
async function getPlan(n) {
  if (plans[n]) return;
  plans[n] = {};
  try { plans[n] = parse((await api('tasklist/' + n)).text); } catch (e) { delete plans[n]; }
}

// ---------------------------------------------------------------- programs

// Only for drawing. The controller does the real check when a program is saved.
function parse(text) {
  const WORDS = {scopper: 'scoop', bowl: 'bowl', water: 'water', dospump: 'dose', drainpump: 'drain', dryer: 'dryer'};
  const bars = [], open = {};
  let t = 0, wash = null, dry = null;
  const close = k => { if (open[k] && t > open[k].from) bars.push({...open[k], to: t}); delete open[k]; };
  for (const line of text.split('\n')) {
    const [a, b, c] = line.trim().split(/\s+/), k = WORDS[a];
    if (a === 'tasklist' && b === 'end') break;
    if (a === 'wait') t += +b || 0;
    else if (a === 'water' && (b === 'waitin' || b === 'waitout')) t += +c || 0;
    else if (k && b !== 'is') {
      close(k);
      if (b !== 'stop') open[k] = {k, from: t, alt: b === 'cw' || b === 'down'};
      if (k === 'water' && b === 'on') wash ??= t;
      if (k === 'dryer' && b === 'on') dry ??= t;
    }
  }
  Object.keys(open).forEach(close);
  return {bars, total: t, wash, dry};
}
function drawChart(p) {
  if (!p.total) { $('chart').innerHTML = '<p>Nothing to show yet.</p>'; return; }
  const step = [60, 120, 300, 600, 1200].find(x => p.total / x <= 8) || 3600, pc = x => (100 * x / p.total).toFixed(2) + '%';
  const COLORS = {scoop: '#7d76e0', bowl: '#8593a3', water: '#3ea6ff', dose: '#35b59b', drain: '#2f78c4', dryer: '#f0813a'};
  const LANES = [['scoop', 'Scoop arm'], ['bowl', 'Bowl'], ['water', 'Water'], ['dose', 'Soap'], ['drain', 'Drain'], ['dryer', 'Dryer']];
  let h = '';
  for (const [k, name] of LANES) {
    const two = k === 'scoop' || k === 'bowl', bars = p.bars.filter(b => b.k === k);
    h += '<div class="lane"><span>' + name + '</span><div class="bars" style="--tick:' + pc(step) + ';--k:' + COLORS[k] + '">' + bars.map(b => {
      const how = !two ? '' : k === 'scoop' ? (b.alt ? ' down' : ' up') : b.alt ? ' right' : ' left';
      return '<i class="' + (!two ? '' : b.alt ? 'alt' : 'main') + '" title="' + name + how + ', ' + mins(Math.round(b.to - b.from)) + '" style="left:' + pc(b.from) + ';width:' + pc(b.to - b.from) + '"></i>';
    }).join('') + '</div></div>';
  }
  h += '<div class="lane"><span></span><div class="ticks">';
  for (let t = 0; t < p.total * .97; t += step) h += '<span style="left:' + pc(t) + '">' + t / 60 + (t ? '' : ' min') + '</span>';
  $('chart').innerHTML = h + '</div></div>';
}
function edited() { editing = true; $('taskInfo').textContent = 'Not saved yet'; drawChart(parse($('text').value)); if ($('visual').open) drawVisual(); if (window.drawFlow) drawFlow(); }
async function loadTask() {
  const n = slot;
  for (const b of all('#slots button')) b.setAttribute('aria-pressed', +b.dataset.slot === n);
  $('taskName').textContent = PROGRAMS[n - 1];
  try {
    const t = await api('tasklist/' + n);
    if (n !== slot) return;
    editing = false;
    $('text').value = t.text;
    plans[n] = parse(t.text);
    drawChart(plans[n]);
    undo.length = 0; $('vundo').disabled = true;
    if ($('visual').open) drawVisual();
    if (window.drawFlow) drawFlow();
    $('taskInfo').textContent = t.error || 'Up to ' + Math.ceil(t.seconds / 60) + ' minutes, ' + t.steps + ' steps';
  } catch (e) { toast('Could not load the program.'); }
}
// ---------------------------------------------------------------- visual editor

// Works on the program text line by line, so comments and layout survive every edit.
const KINDS = [['wait', 'Wait'], ['bowl', 'Bowl'], ['scopper', 'Scoop arm'], ['water', 'Water'], ['dospump', 'Soap pump'],
  ['drainpump', 'Drain pump'], ['dryer', 'Dryer'], ['waitin', 'Fill until full'], ['waitout', 'Check the bowl is empty'],
  ['ison', 'Check the valve has power'], ['isoff', 'Check the valve is off']];
const ACTIONS = {bowl: [['stop', 'Stop'], ['ccw', 'Turn left'], ['cw', 'Turn right']], scopper: [['stop', 'Stop'], ['up', 'Up'], ['down', 'Down']],
  water: [['on', 'On'], ['stop', 'Off']], dospump: [['on', 'On'], ['stop', 'Off']], drainpump: [['on', 'On'], ['stop', 'Off']], dryer: [['on', 'On'], ['stop', 'Off']]};
const SECS = {wait: '1', waitin: '70', waitout: '1'};
const undo = [], vOpen = new Set();
const MARK = /^\s*\/\/\s*-{2,}\s*(.*?)\s*-*\s*$/;
function readStep(line) {
  const w = line.trim().split(/\s+/);
  if (w[0] === 'wait' && w.length === 2) return {kind: 'wait', secs: w[1]};
  if (w[0] === 'water' && (w[1] === 'waitin' || w[1] === 'waitout') && w.length === 3) return {kind: w[1], secs: w[2]};
  if (w[0] === 'water' && w[1] === 'is' && (w[2] === 'on' || w[2] === 'stop')) return {kind: w[2] === 'on' ? 'ison' : 'isoff'};
  if (ACTIONS[w[0]] && w.length === 2 && ACTIONS[w[0]].some(a => a[0] === w[1])) return {kind: w[0], act: w[1]};
  return {kind: 'other'};
}
function writeStep(s) {
  if (s.kind === 'wait') return 'wait ' + s.secs;
  if (s.kind === 'waitin' || s.kind === 'waitout') return 'water ' + s.kind + ' ' + s.secs;
  if (s.kind === 'ison' || s.kind === 'isoff') return 'water is ' + (s.kind === 'ison' ? 'on' : 'stop');
  return s.kind + ' ' + s.act;
}
function layout(text) {
  const lines = text.split('\n'), a = lines.findIndex(l => /^\s*tasklist\s+start\b/.test(l)), b = lines.findIndex((l, i) => i > a && /^\s*tasklist\s+end\b/.test(l));
  if (a < 0 || b < 0) return null;
  const blocks = [{name: 'Start', at: a + 1, steps: []}];
  for (let i = a + 1; i < b; i++) {
    const l = lines[i].trim(), m = lines[i].match(MARK);
    if (m) { blocks.push({name: m[1], at: i, mark: true, steps: []}); continue; }
    if (!l) continue;
    const note = l.startsWith('//');
    blocks.at(-1).steps.push({i, note: note ? l.replace(/^\/+\s*/, '') : null, ...(note ? {} : readStep(l))});
  }
  blocks.forEach((k, n) => k.end = n + 1 < blocks.length ? blocks[n + 1].at : b);
  if (!blocks[0].steps.length && blocks.length > 1) blocks.shift();
  return {lines, blocks, b};
}
// The same limits the controller applies when saving; it has the final say.
function problems(text) {
  let water = false, dryer = false, wt = 0, dt = 0, n = 0, on = false;
  for (const line of text.split('\n')) {
    const w = line.trim().split(/\s+/);
    if (w[0] === 'tasklist') { if (w[1] === 'end') break; on = true; continue; }
    if (!on || !w[0] || w[0].startsWith('//')) continue;
    const s = readStep(line);
    n++;
    if (s.kind === 'other') return 'not understood: ' + line.trim().slice(0, 40);
    if (s.secs !== undefined && !(+s.secs >= 0.1 && +s.secs <= 3600)) return 'times must be 0.1 to 3600 seconds';
    if (s.kind === 'water') { if (s.act === 'on' && !water) { water = true; wt = 0; } if (s.act === 'stop') water = false; }
    if (s.kind === 'dryer') { if (s.act === 'on' && !dryer) { dryer = true; dt = 0; } if (s.act === 'stop') dryer = false; }
    if (water && dryer) return 'the water and dryer would be on at the same time';
    if (s.secs) { if (water) wt += +s.secs; if (dryer) dt += +s.secs; }
    if (wt >= 120) return 'the water could stay on for 2 minutes or more';
    if (dt >= 1800) return 'the dryer could stay on for 30 minutes or more';
  }
  if (!on) return 'the program text is incomplete';
  if (n > 390) return 'more than 390 steps';
  return water ? 'the water is never turned off' : dryer ? 'the dryer is never turned off' : '';
}
const h = (tag, attrs = {}, ...kids) => {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) k.startsWith('on') ? e[k] = v : e.setAttribute(k, v);
  e.append(...kids.flat());
  return e;
};
const btn = (text, label, fn) => h('button', {type: 'button', 'aria-label': label, title: label, onclick: fn}, text);
const pretty = n => { const t = n.replace(/^start\s+/i, '').replace(/\bscop\b/ig, 'scoop'); return t ? t[0].toUpperCase() + t.slice(1) : 'Stage'; };
const lines = () => $('text').value.split('\n');
function setText(l) {
  undo.push($('text').value); if (undo.length > 50) undo.shift();
  $('text').value = l.join('\n'); $('vundo').disabled = false; edited();
}
const change = (i, str) => { const l = lines(); l[i] = str; setText(l); };
const splice = (i, n, ...add) => { const l = lines(); l.splice(i, n, ...add); setText(l); };
function stepRow(k, s, ro) {
  const row = h('div', {class: 'vrow'});
  if (s.note !== null) row.append(h('span', {class: 'vnote'}, s.note));
  else if (s.kind === 'other') row.append(h('input', {value: lines()[s.i].trim(), 'aria-label': 'Step', onchange: e => change(s.i, e.target.value)}), h('span'));
  else {
    const type = h('select', {'aria-label': 'Step', onchange: e => {
      const v = e.target.value; change(s.i, writeStep({kind: v, secs: SECS[v], act: ACTIONS[v] && ACTIONS[v][0][0]}));
    }}, KINDS.map(([v, t]) => h('option', {value: v}, t)));
    type.value = s.kind;
    row.append(type);
    if (ACTIONS[s.kind]) {
      const a = h('select', {'aria-label': 'Action', onchange: e => change(s.i, writeStep({...s, act: e.target.value}))}, ACTIONS[s.kind].map(([v, t]) => h('option', {value: v}, t)));
      a.value = s.act; row.append(a);
    } else if (s.secs !== undefined) row.append(h('span', {class: 'unit'}, h('input', {type: 'number', min: '0.1', max: '3600', step: '0.1', value: s.secs,
      'aria-label': 'Seconds', onchange: e => change(s.i, writeStep({...s, secs: e.target.value}))}), s.kind === 'wait' ? 'seconds' : 'seconds at most'));
    else row.append(h('span'));
  }
  if (ro) { for (const c of row.querySelectorAll('select,input')) c.disabled = true; return row; }
  const at = k.steps.indexOf(s), swap = d => { const o = k.steps[at + d]; if (!o) return; const l = lines(); [l[s.i], l[o.i]] = [l[o.i], l[s.i]]; setText(l); };
  row.append(h('span', {class: 'vbtns'}, btn('↑', 'Move up', () => swap(-1)), btn('↓', 'Move down', () => swap(1)),
    btn('+', 'Add a step below', () => splice(s.i + 1, 0, 'wait 1')), btn('✕', 'Remove this step', () => splice(s.i, 1))));
  return row;
}
function drawVisual() {
  const ro = slot <= 3, L = layout($('text').value), box = $('vblocks'), p = problems($('text').value);
  $('vlock').hidden = !ro; $('vbar').hidden = ro;
  $('vwarn').textContent = p ? 'Cannot be saved: ' + p + '.' : ro ? '' : 'Passes the safety checks.';
  $('vwarn').className = p ? 'bad' : '';
  box.replaceChildren();
  if (!L) { box.append(h('p', {}, 'Fix the program text first. It needs "tasklist start" and "tasklist end" lines.')); return; }
  L.blocks.forEach((k, n) => {
    const secs = k.steps.reduce((t, s) => t + (+s.secs || 0), 0), count = k.steps.filter(s => s.note === null).length;
    const d = h('details', {class: 'vblock'});
    d.open = vOpen.has(k.name);
    d.ontoggle = () => d.open ? vOpen.add(k.name) : vOpen.delete(k.name);
    d.append(h('summary', {}, h('b', {}, pretty(k.name)), h('span', {}, timer(secs) + ' · ' + count + ' steps')));
    if (!ro) {
      const swap = dir => {
        const A = L.blocks[dir < 0 ? n - 1 : n], B = L.blocks[dir < 0 ? n : n + 1];
        if (!A || !B) return;
        const l = L.lines.slice(), a = l.slice(A.at, A.end), b = l.slice(B.at, B.end);
        l.splice(A.at, B.end - A.at, ...b, ...a); setText(l);
      };
      const mark = name => '// ---- ' + name + ' ----';
      d.append(h('div', {class: 'vtools'},
        h('input', {value: pretty(k.name), 'aria-label': 'Stage name', onchange: e => {
          vOpen.add(e.target.value);
          if (k.mark) change(k.at, mark(e.target.value)); else splice(k.at, 0, mark(e.target.value));
        }}),
        btn('↑', 'Move this stage up', () => swap(-1)), btn('↓', 'Move this stage down', () => swap(1)),
        btn('Duplicate', 'Duplicate this stage', () => { const l = lines().slice(k.at, k.end); splice(k.end, 0, ...(k.mark ? l : [mark(pretty(k.name)), ...l])); }),
        btn('Remove', 'Remove this stage', () => confirm('Remove the stage "' + pretty(k.name) + '" and its ' + count + ' steps?') && splice(k.at, k.end - k.at))));
    }
    for (const s of k.steps) d.append(stepRow(k, s, ro));
    if (!ro) d.append(btn('Add a step', 'Add a step at the end of this stage', () => splice(k.steps.length ? k.steps.at(-1).i + 1 : k.at + (k.mark ? 1 : 0), 0, 'wait 1')));
    box.append(d);
  });
}
$('visual').ontoggle = () => $('visual').open && drawVisual();
$('vsave').onclick = () => $('saveTask').click();
$('vundo').onclick = () => { if (!undo.length) return; $('text').value = undo.pop(); $('vundo').disabled = !undo.length; edited(); };
$('vadd').onclick = () => { const L = layout($('text').value); if (!L) return; vOpen.add('New stage'); splice(L.b, 0, '', '// ---- New stage ----', 'wait 10'); };
for (const b of all('[data-copy]')) b.onclick = async () => {
  const n = +b.dataset.copy;
  if (!confirm('Replace ' + PROGRAMS[n - 1] + ' with a copy of ' + PROGRAMS[slot - 1] + '?')) return;
  const text = $('text').value.replace(/^(\s*tasklist\s+start\s+)\d+/m, '$1' + n);
  if (await send('tasklist/' + n, {text}, 'Copied to ' + PROGRAMS[n - 1] + '. You can edit it now.')) { editing = false; slot = n; await loadTask(); }
};

const mayDiscard = () => !editing || confirm('Discard the changes to this program?');

// ---------------------------------------------------------------- settings

const ago = s => s < 90 ? 'just now' : s < 5400 ? Math.round(s / 60) + ' minutes ago' : Math.round(s / 3600) + ' hours ago';
function setTime(el, m) {                            // keeps a time that is not on the quarter hour
  if (!all('option', el).some(o => +o.value === m)) el.add(new Option(localTime(m), m));
  el.value = m;
}
function showQuiet() {
  for (const q of all('.quiet')) q.lastElementChild.style.visibility = q.querySelector('[role=switch]').checked ? '' : 'hidden';
}
function showZone() {
  const tz = all('[name=tz]')[0].value, known = ZONES.some(z => z[1] === tz);
  $('zone').value = known ? tz : ''; $('tzRaw').hidden = known;
}
function showCatKind() {
  const k = $('cfg').catKind.value;
  $('catMmRow').hidden = k !== '2'; $('catLowRow').hidden = k !== '1';
}
$('cfg').catKind.addEventListener('change', showCatKind);
const showResume = () => { $('powerRow').hidden = $('cfg').resume.checked; };
$('cfg').resume.addEventListener('change', showResume);
async function loadSettings() {
  try {
    const c = cfg = await api('config'), s = await api('system');
    if (!$('cfg').classList.contains('dirty')) {
      for (const el of $('cfg').elements) {
        if (!el.name) continue;
        if (el.type === 'checkbox') el.checked = c[el.name];
        else if ('time' in el.dataset) setTime(el, c[el.name]);
        else el.value = c[el.name];
      }
      for (const q of all('.quiet')) q.querySelector('[role=switch]').checked = c[q.dataset.q + 'From'] !== c[q.dataset.q + 'To'];
      showQuiet(); showCatKind(); showResume();
    }
    for (const f of all('.sys')) if (!f.classList.contains('dirty'))
      for (const el of f.elements) if (el.name) { if (el.type === 'checkbox') el.checked = false; else el.value = el.type === 'password' ? '' : s[el.name] ?? ''; }
    showZone();
    $('net').textContent = s.sim ? 'This is the simulator. Network settings are not saved.' : s.ap ? 'The setup network' + (s.ble ? ' and Bluetooth setup are' : ' is') + ' active. Enter your Wi-Fi details.' :
      'Connected to ' + s.ssid + ' at ' + s.ip + ', ' + (s.rssi > -60 ? 'strong' : s.rssi > -75 ? 'fair' : 'weak') + ' signal (' + s.rssi + ' dBm).';
    $('sync').textContent = 'The clock is set from internet time servers. ' +
      (s.timeSync === undefined ? '' : s.timeSync < 0 ? 'It has not been set yet.' : 'Last set ' + ago(s.timeSync) + '.');
    $('mqttState').textContent = !s.mqttHost ? 'Off.' : s.mqttOk ? 'Connected to ' + s.mqttHost + '.' : 'Not connected to ' + s.mqttHost + '.';
    $('sim').hidden = !s.sim;
  } catch (e) { toast('Could not load the settings.'); }
}
function values(form) {
  const d = {};
  for (const el of form.elements) if (el.name) {
    if (el.type === 'checkbox') d[el.name] = el.checked ? 1 : 0;
    else if (el.type !== 'password' || el.value) d[el.name] = el.value;
  }
  return d;
}
$('cfg').onsubmit = async e => {
  e.preventDefault();
  const d = values(e.target);
  for (const q of all('.quiet')) {
    const k = q.dataset.q, on = q.querySelector('[role=switch]').checked;
    if (on && d[k + 'From'] === d[k + 'To']) return toast('Quiet hours need two different times.');
    if (!on) d[k + 'From'] = d[k + 'To'] = 0;
  }
  if (await send('config', d, 'Cleaning settings saved')) { e.target.classList.remove('dirty'); loadSettings(); }
};
for (const f of all('.sys')) f.onsubmit = async e => {
  e.preventDefault();
  sending++;                                         // hold the status display until the answer is in
  try { await api('system', values(f)); f.classList.remove('dirty'); toast('Saved'); expectRestart(); }
  catch (x) { toast(x.answered ? x.message : 'The controller did not answer.'); }
  sending--;
};
for (const f of all('form')) f.oninput = () => f.classList.add('dirty');
for (const q of all('.quiet')) q.querySelector('[role=switch]').onchange = e => {
  const [from, to] = all('[data-time]', q);
  if (e.target.checked && from.value === to.value) { setTime(from, 1320); setTime(to, 420); }
  showQuiet();
};
$('zone').onchange = e => { const i = all('[name=tz]')[0]; if (e.target.value) i.value = e.target.value; $('tzRaw').hidden = !!e.target.value; };
$('update').onsubmit = e => {
  e.preventDefault();
  const f = e.target, d = new FormData(), x = new XMLHttpRequest(), b = f.querySelector('button');
  const end = text => { b.disabled = false; $('upBar').hidden = true; toast(text); };
  d.append('fw', f.fw.files[0]);
  b.disabled = true; $('upBar').hidden = false; toast('Installing. Do not switch off the power.');
  x.upload.onprogress = p => $('upBar').value = 100 * p.loaded / p.total;
  x.onload = () => {
    if (x.status === 200) { f.reset(); f.classList.remove('dirty'); end('Installed'); expectRestart(); return; }
    let why = 'The update failed.';
    try { why = JSON.parse(x.responseText).error || why; } catch (e) {}
    end(why);
  };
  x.onerror = x.ontimeout = () => end('The update was interrupted. The old version is still installed.');
  x.open('POST', '/api/update'); x.timeout = 180000; x.setRequestHeader('X-CatGenie', '1'); x.send(d);
};

// ---------------------------------------------------------------- board details

const RESETS = ['Unknown', 'Power switched on', 'Reset button', 'Restarted by the software', 'Crash', 'Watchdog (interrupt)',
  'Watchdog (task)', 'Watchdog (other)', 'Woke from deep sleep', 'Supply voltage dropped too low', 'SDIO'];
const size = b => b >= 1048576 ? (b / 1048576).toFixed(2) + ' MB' : b >= 1024 ? (b / 1024).toFixed(1) + ' KB' : b + ' bytes';
const share = (used, total) => size(used) + ' of ' + size(total) + ' (' + Math.round(100 * used / total) + '%)';
function since(s) {
  const d = s / 86400 | 0, hr = s / 3600 % 24 | 0, m = s / 60 % 60 | 0;
  return (d ? d + ' d ' : '') + (d || hr ? hr + ' h ' : '') + m + ' min';
}
function showBoard(b) {
  const signal = b.rssi > -60 ? 'strong' : b.rssi > -75 ? 'fair' : 'weak';
  const groups = [
    ['Processor', [
      ['Chip', b.chip + ' revision ' + b.chipRev + ', ' + b.cores + ' cores at ' + b.mhz + ' MHz'],
      ['Core 0 busy', b.cpu0 + '%', 'Wi-Fi, Bluetooth', b.cpu0],
      ['Core 1 busy', b.cpu1 + '%', 'Machine control, web page, MQTT', b.cpu1],
      ['Tasks', b.tasks],
      ['Spare stack', 'Control ' + size(b.stackControl) + ', cat sensor ' + size(b.stackCat) + ', network ' + size(b.stackLoop), 'Lowest since start'],
    ]],
    ['Memory', [
      ['In use', share(b.heapSize - b.heapFree, b.heapSize), '', 100 * (b.heapSize - b.heapFree) / b.heapSize],
      ['Least free since start', size(b.heapMin)],
      ['Largest free block', size(b.heapBlock)],
      ['PSRAM', b.psram ? size(b.psram) : 'None'],
    ]],
    ['Storage', [
      ['Flash chip', size(b.flashSize) + ' at ' + b.flashMhz + ' MHz'],
      ['Firmware', share(b.appUsed, b.appSlot), 'Slot ' + b.appPart + '. An update must fit in it.', 100 * b.appUsed / b.appSlot],
      ['Files', share(b.fsUsed, b.fsSize), 'Programs and cleaning settings', 100 * b.fsUsed / b.fsSize],
      ['Settings store', b.nvsUsed + ' of ' + b.nvsSize + ' entries', 'Wi-Fi, MQTT and time zone', 100 * b.nvsUsed / b.nvsSize],
    ]],
    ['Network', [
      ['Wi-Fi', b.wifiUp ? 'Connected to ' + b.ssid : 'Not connected'],
      ...(b.wifiUp ? [
        ['Signal', b.rssi + ' dBm, ' + signal],
        ['Channel', b.channel + (b.channel <= 14 ? ' (2.4 GHz)' : ''), 'This board has no 5 GHz radio'],
        ['Access point', b.bssid],
        ['IP address', b.ip],
        ['Subnet mask', b.mask],
        ['Gateway', b.gateway],
        ['DNS server', b.dns],
      ] : []),
      ['Name', b.hostname + '.local'],
      ['Wi-Fi MAC', b.mac],
      ['Bluetooth MAC', b.btMac],
      ['Setup network', b.ap ? 'On, ' + b.apClients + (b.apClients === 1 ? ' device' : ' devices') + ' joined' : 'Off'],
      ['Bluetooth setup', b.ble ? 'On' : 'Off'],
      ['MQTT', b.mqtt ? 'Connected' : 'Not connected'],
      ['Clock', b.timeSync < 0 ? 'Not set yet' : 'Set ' + ago(b.timeSync)],
    ]],
    ['Software', [
      ['Installed version', b.version],
      ['Built', b.built],
      ['Arduino core', b.core],
      ['ESP-IDF', b.sdk],
      ['Running for', since(b.uptime)],
      ['Last restart', RESETS[b.reset] || 'Code ' + b.reset],
    ]],
  ];
  const dl = rows => rows.map(([k, v, note, pc]) => h('div', {},
    h('dt', {}, k, note ? h('small', {}, note) : ''),
    h('dd', {}, String(v)),
    pc === undefined ? '' : h('div', {class: 'use' + (pc > 85 ? ' high' : ''), style: '--pc:' + Math.min(100, pc).toFixed(1) + '%'})));
  // Software sits with the update controls, in its own form, so a chosen file is not lost on refresh.
  $('swInfo').replaceChildren(...dl(groups.pop()[1]));
  const sets = groups.map(([name, rows]) => h('fieldset', {}, h('legend', {}, name), h('dl', {}, dl(rows))));
  if (b.procs) sets.splice(1, 0, processes(b));
  sets.unshift(boardPicture(b, st || {out: {}}));
  $('board').replaceChildren(...sets);
}

// ---------------------------------------------------------------- board picture

// K1 to K8 from top to bottom, as on the board, with what each relay switches on this machine.
const RELAYS = [['K1', 33, 'scoopDir', 'Scoop direction', 'up', 'down'], ['K2', 32, 'bowlDir', 'Bowl direction', 'clockwise', 'anticlockwise'],
  ['K3', 13, 'scoop', 'Scoop motor'], ['K4', 12, 'bowl', 'Bowl motor'], ['K5', 21, 'dryer', 'Dryer'],
  ['K6', 19, 'water', 'Water valve'], ['K7', 18, 'dose', 'Soap pump'], ['K8', 5, 'drain', 'Drain pump']];
// The pin header, laid out as printed on the board.
const HEADER = [['IO22', 'IO26', 'IO34', 'IO39', 'NC', 'NC', 'IO35', 'IO15', 'IO14', 'GND', 'GND'],
  ['IO23', 'IO27', 'GND', 'IO36', 'NC', 'NC', 'NC', 'IO04', 'IO02', '3V3', '3V3']];
function pinUse(p, b, s) {                       // [what is connected, reading, in use, reading is "on"]
  const kind = s.catKind, probe = cfg && cfg.probe;
  switch (p) {
    case 'IO22': return ['Buzzer', kind === 2 ? 'off with the VL53L0X' : 'optional', kind !== 2];
    case 'IO14': return kind === 2 ? ['VL53L0X clock', s.catMm >= 0 ? s.catMm + ' mm' : 'no answer', 1, s.cat] : ['Free', '', 0];
    case 'IO23': return kind === 2 ? ['VL53L0X data', '', 1] : ['Cat sensor light', kind === 1 ? 'pulsing' : 'off', kind === 1, kind === 1];
    case 'IO26': return [probe ? 'Water probe power' : 'Water sensor light', '', 1];
    case 'IO27': return ['Cat sensor', kind === 1 ? (s.cat ? 'cat seen' : 'clear') : 'not used', kind === 1, kind === 1 && s.cat];
    case 'IO34': return [probe ? 'Water probe' : 'Water sensor', 'reads ' + (s.water ?? '–') + (probe && s.water != null ? ', ' + probeWord(s.water, levels()).toLowerCase() : ''), 1];
    case 'IO35': return ['Dryer fuse check', b.fuseOk ? 'power seen' : 'no power', 1, b.fuseOk];
    case 'IO36': return ['Water valve check', b.valveFb ? 'power seen' : 'no power', 1, b.valveFb];
    case 'IO04': return ['Start button', b.button ? 'pressed' : 'not pressed', 1, b.button];
    case 'GND': return ['Ground', '', 0];
    case '3V3': return ['3.3 V out', '', 0];
    case 'NC': return ['Not connected', '', 0];
    default: return ['Free', '', 0];
  }
}
function boardPicture(b, s) {
  const o = s.out || {}, on = '#3ddc84', g = [];
  g.push('<rect x="280" y="40" width="360" height="680" rx="12" fill="#161b21"/>');
  // ESP32 module and reset button
  g.push('<rect x="500" y="8" width="112" height="118" rx="4" fill="#2a3038"/><rect x="508" y="40" width="96" height="78" rx="3" fill="#c3c9d0"/>' +
    '<text x="556" y="86" text-anchor="middle" font-size="17" font-weight="700" fill="#2a3038">ESP32</text>' +
    '<rect x="455" y="50" width="22" height="22" rx="3" fill="#3a414b"/><circle cx="466" cy="61" r="6" fill="#111"/>' +
    '<text x="466" y="38" text-anchor="middle" font-size="13" fill="#8b96a3">Reset</text>');
  RELAYS.forEach(([k, io, key, name, onWord, offWord], i) => {
    const y = 58 + i * 82, live = !!o[key];
    g.push(`<rect x="288" y="${y}" width="44" height="66" rx="3" fill="#22272e"/>` +
      [0, 1, 2].map(n => `<circle cx="310" cy="${y + 13 + n * 20}" r="7" fill="#aab2bb"/><path d="M304 ${y + 13 + n * 20}h12" stroke="#555" stroke-width="2"/>`).join('') +
      `<rect x="340" y="${y + 3}" width="96" height="60" rx="4" fill="#0c0f13" stroke="${live ? on : '#39404a'}" stroke-width="${live ? 3 : 1.5}"/>` +
      `<text x="388" y="${y + 38}" text-anchor="middle" font-size="14" fill="#5d6773">${k}</text>` +
      `<circle cx="452" cy="${y + 33}" r="7" fill="${live ? on : '#2c323a'}"${live ? ' filter="url(#glow)"' : ''}/>` +
      `<text x="266" y="${y + 24}" text-anchor="end" font-size="21" font-weight="700" fill="currentColor">${k} ${name}</text>` +
      `<text x="266" y="${y + 50}" text-anchor="end" font-size="16" fill="${live ? on : '#8b96a3'}">IO${String(io).padStart(2, '0')} · ` +
      (onWord ? (live ? 'on, ' + onWord : 'off, ' + offWord) : live ? 'on' : 'off') + '</text>');
  });
  // optocouplers, as on the board
  for (const y of [120, 280, 515, 625]) g.push(`<rect x="478" y="${y}" width="40" height="18" rx="2" fill="#0c0f13"/><rect x="478" y="${y + 24}" width="40" height="18" rx="2" fill="#0c0f13"/>`);
  // pin header
  HEADER.forEach((row, r) => row.forEach((p, c) => {
    const used = pinUse(p, b, s)[2];
    g.push(`<rect x="${486 + c * 12}" y="${330 + r * 14}" width="9" height="9" fill="${used ? '#e0b85a' : '#59616b'}"/>`);
  }));
  g.push('<text x="560" y="470" text-anchor="middle" font-size="15" fill="#8b96a3">T-Relay-8</text>');
  // status light, USB and power
  const led = b.ledFlash ? 'blink' : '';
  g.push(`<circle class="${led}" cx="610" cy="640" r="8" fill="#ff3b30" filter="url(#glow)"/>` +
    '<rect x="618" y="560" width="26" height="40" rx="6" fill="#9aa3ad"/>' +
    '<rect x="586" y="672" width="48" height="40" rx="3" fill="#22272e"/><circle cx="600" cy="692" r="7" fill="#aab2bb"/><circle cx="620" cy="692" r="7" fill="#aab2bb"/>');
  const note = (y, t1, t2) => g.push(`<text x="660" y="${y}" font-size="20" font-weight="700" fill="currentColor">${t1}</text><text x="660" y="${y + 24}" font-size="16" fill="#8b96a3">${t2}</text>`);
  note(60, 'ESP32 module', 'Wi-Fi ' + (b.wifiUp ? 'connected' : 'off') + ' · Bluetooth ' + (b.ble ? 'setup on' : 'off'));
  note(342, 'Pin header', 'Listed below');
  note(580, 'USB-C', 'Flashing with the T-U2T adapter');
  note(636, 'IO25 status light', b.ledFlash ? 'Flashing: needs attention' : 'Solid: all is well');
  note(692, 'Power in', '12 to 24 V DC');
  const svg = '<svg viewBox="0 0 1000 740" role="img" aria-label="The board with its relays and pins"><defs><filter id="glow" x="-1" y="-1" width="3" height="3">' +
    '<feGaussianBlur stdDeviation="3" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter></defs>' + g.join('') + '</svg>';
  const pic = h('div', {class: 'boardpic'});
  pic.innerHTML = svg;
  const cells = HEADER.flat().map(p => {
    const [what, val, used, live] = pinUse(p, b, s);
    return h('div', {class: 'pin' + (used ? ' used' : '') + (live ? ' live' : '')}, h('b', {}, p), h('span', {}, what), val ? h('small', {}, val) : '');
  });
  return h('fieldset', {class: 'wide'}, h('legend', {}, 'Board'), h('div', {}, pic, h('div', {class: 'pins'}, cells)));
}

// Task names as the system gives them, in plain words.
const PROCS = {loopTask: 'Main loop', control: 'Machine control', cat: 'Cat sensor', tiT: 'Network stack', wifi: 'Wi-Fi driver',
  sys_evt: 'System events', arduino_events: 'Network events', esp_timer: 'Timers', 'Tmr Svc': 'Software timers', ipc0: 'Core-to-core calls',
  ipc1: 'Core-to-core calls', mdns: 'Name service (catgenie.local)', nimble_host: 'Bluetooth host', btController: 'Bluetooth radio'};
const pct = t => (t / 10).toFixed(t && t < 100 ? 1 : 0) + '%';
const peakText = p => pct(p.m) + (p.m ? ', ' + (p.a < 60 ? 'just now' : ago(p.a)) : '');
// Busiest first, so whatever causes a spike rises to the top. The main loop is split into what it was doing.
function processes(b) {
  const rows = [];
  const add = (name, raw, cores, p, child) => rows.push(h('tr', {class: (child ? 'sub' : '') + (p.u >= 200 && !p.idle ? ' hot' : '')},
    h('td', {}, name, raw ? h('small', {}, raw) : ''), h('td', {}, cores), h('td', {}, pct(p.u)), h('td', {}, peakText(p))));
  const coreText = c => c === 3 ? 'Both' : c === 2 ? '1' : '0';
  const tasks = [...b.procs].sort((x, y) => x.idle - y.idle || y.u - x.u || y.m - x.m);
  for (const p of tasks) {
    const name = p.idle ? 'Idle (nothing to do)' : PROCS[p.n] || p.n;
    add(name, p.n + (p.s >= 0 ? ' · ' + size(p.s) + ' stack spare' : ''), coreText(p.c), p);
    if (!p.main) continue;
    const web = b.loop.find(l => l.n === 'Web page');
    const parts = b.loop.filter(l => l !== web).concat(b.paths.map(x => ({...x, n: 'Web page ' + x.n})));
    if (web) {
      const rest = {n: 'Web page, other work', u: Math.max(0, web.u - b.paths.reduce((s, x) => s + x.u, 0)), m: web.m, a: web.a};
      parts.push(rest);
    }
    for (const l of parts.filter(l => l.m).sort((x, y) => y.u - x.u || y.m - x.m)) add(l.n, '', '', l, true);
  }
  return h('fieldset', {}, h('legend', {}, 'Processes'),
    h('div', {class: 'procs'},
      h('p', {}, 'Each core is checked 1000 times a second. Busiest first. Percent of one core over the last 2 seconds. Red: 20% or more.'),
      h('table', {}, h('thead', {}, h('tr', {}, h('th', {}, 'Process'), h('th', {}, 'Core'), h('th', {}, 'Now'), h('th', {}, 'Highest'))),
        h('tbody', {}, rows))));
}
// ---------------------------------------------------------------- log

// Errors 1 to 99 use ERRORS above. Board errors and events:
const LOG = {20: ['Wi-Fi lost', 'It was gone for at least 30 seconds.'], 21: ['Water shut off at the probes'], 101: ['Cleaning started'], 102: ['Cleaning ended'],
  201: ['Restarted'], 203: ['Update installed']};
const logName = c => (ERRORS[c] || LOG[c] || ['Code ' + c])[0];
function logWhat(e) {
  if (e.k === 'c') return 'Cleared: ' + logName(e.c);
  switch (e.c) {
    case 101: return 'Cleaning started: ' + (/^stage /.test(e.d) ? (STAGES[+e.d.slice(6) - 1] || e.d) + ' only' : PROGRAMS[+e.d - 1] || 'program ' + e.d);
    case 102: return 'Cleaning ended' + (e.d ? ' after ' + e.d + ' min' : '');
    case 201: return 'Restarted: ' + (RESETS[+e.d] || 'reason ' + e.d).toLowerCase();
    case 203: return 'Update installed' + (e.d ? ', ' + e.d : '');
    case 21: return 'Water shut off: it reached the probes' + (e.d ? ' (' + e.d + ')' : '');
    default: return logName(e.c) + (e.d ? ' (' + e.d + ')' : '');
  }
}
function logWhen(e) {
  if (!e.t) return e.b ? 'Since start-up, before the clock was set' : 'Time not known';
  const d = new Date(e.t * 1000), today = new Date().toDateString() === d.toDateString();
  const time = d.toLocaleTimeString('en-US', {hour: 'numeric', minute: '2-digit'}).toLowerCase();
  return (today ? 'Today' : d.toLocaleDateString('en-US', {weekday: 'short', month: 'short', day: 'numeric'})) + ', ' + time;
}
let logData = null, logSeen = -1;
function showLog() {
  if (!logData) return;
  const only = $('errorsOnly').checked;
  const rows = logData.e.filter(e => !only || e.k !== 'i').map(e => {
    const advice = e.k === 'e' ? (ERRORS[e.c] || LOG[e.c] || [])[1] : '';
    return h('tr', {class: e.k === 'e' ? 'err' : e.k === 'c' ? 'ok' : ''}, h('td', {}, logWhen(e)),
      h('td', {}, logWhat(e), advice ? h('small', {}, advice) : ''), h('td', {}, e.k === 'i' ? '' : String(e.c)));
  });
  $('logRows').replaceChildren(...(rows.length ? rows : [h('tr', {}, h('td', {colspan: 3}, only ? 'No errors.' : 'Nothing yet.'))]));
}
async function logLoad(changes) {
  if (changes === logSeen) return;
  try { logData = await api('log'); logSeen = changes; showLog(); } catch (e) {}
}
// Probe readings, dry and wet, fill in the three levels: dirty and empty just above dry, full halfway to wet.
for (const b of all('[data-probe]')) b.onclick = () => {
  if (!st) return;
  const c = probeCal(); c[b.dataset.probe] = st.water; localStorage.probeCal = JSON.stringify(c);
  if (c.dry == null || c.wet == null) return toast('Now take the other reading');
  const gap = c.wet - c.dry;
  if (gap < 30) return toast('Wet and dry read almost the same (' + c.dry + ' and ' + c.wet + '). Check the probe wiring.');
  const f = $('cfg'), set = (n, v) => f.elements[n].value = Math.round(v);
  set('sensService', c.dry + gap * .3); set('sensFree', c.dry + gap * .4); set('sensFull', c.dry + gap * .5);
  f.classList.add('dirty');
  toast('Levels filled in. Check them and save.');
};
$('errorsOnly').oninput = e => { e.stopPropagation(); showLog(); };    // only a view: the form is not "not saved"
$('clearLog').onclick = async () => {
  if (!confirm('Delete everything in the log?')) return;
  try { await api('log', {do: 'clear'}); logSeen = -1; logLoad(-2); } catch (e) { toast('The controller did not answer.'); }
};

// ---------------------------------------------------------------- cat visits

const VISIT_ROWS = 20;
let visitData = null, visitSeen = -1, visitAll = false, visitBusy = false;
const visitObj = a => ({t: a[0], up: a[1], secs: a[2], mm: a[3], clean: a[4], b: a[5]});
function stay(s) {
  if (s < 60) return s + ' s';
  if (s < 3600) return (s / 60 | 0) + ' min' + (s % 60 ? ' ' + s % 60 + ' s' : '');
  return (s / 3600 | 0) + ' h ' + Math.round(s % 3600 / 60) + ' min';
}
const clockOf = t => new Date(t * 1000).toLocaleTimeString('en-US', {hour: 'numeric', minute: '2-digit'}).toLowerCase();
function visitLeft(v) {
  if (!v.t) return '';
  const a = new Date(v.t * 1000), b = new Date((v.t + v.secs) * 1000);
  return a.toDateString() === b.toDateString() ? clockOf(v.t + v.secs) : logWhen({t: v.t + v.secs});
}
function visitShow(s) {
  const list = visitData ? visitData.v.map(visitObj) : [];
  $('visits').hidden = !s.catKind && !list.length;
  if (s.visits !== visitSeen && !visitBusy) visitLoad(s.visits);
  const today = new Date().toDateString(), todays = list.filter(v => v.t && new Date(v.t * 1000).toDateString() === today);
  const total = todays.reduce((n, v) => n + v.secs, 0);
  let sum = s.visitFor >= 0 ? 'The cat is in now, for ' + timer(s.visitFor) + '. ' : '';
  sum += !visitData ? 'Loading…' : todays.length ? 'Today: ' + todays.length + (todays.length === 1 ? ' visit, ' : ' visits, ') + stay(total) + ' in all.' : 'No visits yet today.';
  if (list.length && list[0].t) sum += ' Last went in ' + logWhen(list[0]).replace(/^Today, /, '') + '.';
  if ($('visitSum').textContent !== sum) $('visitSum').textContent = sum;
}
function visitRows() {
  const list = visitData.v.map(visitObj), shown = visitAll ? list : list.slice(0, VISIT_ROWS);
  const rows = shown.map(v => h('tr', {}, h('td', {}, logWhen(v)), h('td', {}, visitLeft(v)),
    h('td', {}, stay(v.secs), v.clean ? h('small', {}, 'During a cleaning') : ''), h('td', {}, v.mm >= 0 ? v.mm + ' mm' : '–')));
  $('visitRows').replaceChildren(...(rows.length ? rows : [h('tr', {}, h('td', {colspan: 4}, 'No visits recorded yet.'))]));
  $('visitMore').hidden = list.length <= VISIT_ROWS;
  $('visitMore').textContent = visitAll ? 'Show fewer' : 'Show all ' + list.length;
  $('visitCsv').disabled = !list.length;
}
async function visitLoad(changes) {
  visitBusy = true;
  try { visitData = await api('visits'); visitSeen = changes; } catch (e) { visitBusy = false; return; }   // tried again at the next refresh
  visitBusy = false;
  visitRows();
  if (st) visitShow(st);
}
$('visitMore').onclick = () => { visitAll = !visitAll; visitRows(); };
$('visitCsv').onclick = () => {
  const q = x => '"' + String(x).replace(/"/g, '""') + '"', when = t => t ? new Date(t * 1000).toLocaleString('en-US') : 'time not known';
  const lines = [['Went in', 'Left', 'Seconds', 'Closest (mm)', 'During a cleaning'].map(q).join(',')];
  for (const v of visitData.v.map(visitObj).reverse())
    lines.push([when(v.t), v.t ? when(v.t + v.secs) : '', v.secs, v.mm >= 0 ? v.mm : '', v.clean ? 'yes' : 'no'].map(q).join(','));
  const a = h('a', {href: URL.createObjectURL(new Blob([lines.join('\r\n') + '\r\n'], {type: 'text/csv'})),
    download: 'cat-visits-' + new Date().toISOString().slice(0, 10) + '.csv'});
  document.body.append(a); a.click(); a.remove(); setTimeout(() => URL.revokeObjectURL(a.href), 1000);
};
$('visitClear').onclick = async () => {
  if (!confirm('Delete every recorded visit?')) return;
  try { await api('visits', {do: 'clear'}); visitSeen = -1; } catch (e) { toast('The controller did not answer.'); }
};

let boardRun = 0;
async function boardLoop(run = ++boardRun) {    // a new call ends the old round
  if (run !== boardRun || location.hash !== '#settings') return;
  try { const b = await api('board'); if (run === boardRun) { showBoard(b); logLoad(b.logChanges); } }
  catch (e) { $('board').replaceChildren(h('p', {}, 'Board details are not available' + (e.answered ? ' here.' : ' right now.'))); }
  setTimeout(() => boardLoop(run), document.hidden ? 10000 : 2000);
}

// ---------------------------------------------------------------- set up the page

function route() {
  const id = ['home', 'programs', 'service', 'settings'].find(x => '#' + x === location.hash) || 'home';
  for (const s of all('main>section')) s.hidden = s.id !== id;
  for (const a of all('nav a')) a.hash === '#' + id ? a.setAttribute('aria-current', 'page') : a.removeAttribute('aria-current');
  scrollTo(0, 0);
  if (id === 'programs' && !editing) loadTask();
  if (id === 'settings') { loadSettings(); boardLoop(); }
}
for (const sel of [$('selected'), $('cfg').catTask, $('cfg').powerTask]) {
  if (sel.name === 'powerTask') sel.add(new Option('Do nothing', 0));
  PROGRAMS.forEach((t, i) => sel.add(new Option(t, i + 1)));
}
for (const sel of all('[data-time]')) for (let m = 0; m < 1440; m += 15) sel.add(new Option(localTime(m), m));
for (const [name, tz] of ZONES) $('zone').add(new Option(name, tz));
$('zone').add(new Option('Other…', ''));
PROGRAMS.forEach((t, i) => {
  const b = document.createElement('button');
  b.textContent = t; b.dataset.slot = i + 1;
  b.onclick = () => { if (slot !== i + 1 && mayDiscard()) { editing = false; slot = i + 1; loadTask(); } };
  $('slots').append(b);
});
for (const [part, limit, actions] of PARTS) {
  const d = document.createElement('div');
  d.className = 'card part';
  d.innerHTML = '<h2>' + NAMES[part] + '<small class="partFor" data-part="' + part + '" data-limit="Stops after ' + limit + '">Stops after ' + limit + '</small></h2><div class="seg" role="group" aria-label="' + NAMES[part] + '"></div>';
  for (const [a, label] of actions) {
    const b = document.createElement('button');
    b.textContent = label; b.dataset.part = part; b.dataset.action = a; b.disabled = true;
    b.onclick = () => cmd('output', {name: part, action: a});
    d.lastChild.append(b);
  }
  $('parts').append(d);
}
// Litter in the bowl: one pattern drawn twice, so turning the bowl loops without a seam.
{
  let dots = '', r = 7;
  const rnd = () => (r = r * 16807 % 2147483647) / 2147483647;
  for (let i = 0; i < 95; i++) {
    const x = 40 + rnd() * 240, y = 206 + rnd() * 42, s = (2.5 + rnd() * 2.2).toFixed(1);
    for (const dx of [0, -240]) dots += '<circle cx="' + (x + dx).toFixed(0) + '" cy="' + y.toFixed(0) + '" r="' + s + '"/>';
  }
  $('litter').innerHTML = dots;
}
$('main').onclick = () => !st ? 0 : st.state ? cmd('stop') : st.error > 1 ? cmd('clear') : cmd('start');
for (const b of all('[data-stage]')) b.onclick = () => cmd('stage', {stage: b.dataset.stage, minutes: b.dataset.stage === '3' ? $('dryFor').value : 0});
$('ignore').onchange = e => {
  if (e.target.checked && !confirm('The machine will start even if the cat is inside. Is the cat safely away from it?')) { e.target.checked = false; return; }
  cmd('ignorecat', {on: e.target.checked ? 1 : 0});
};
$('ignoreEnd').onclick = () => cmd('ignorecat', {on: 0});
$('noticeClear').onclick = () => cmd('clear');
$('intrGo').onclick = () => cmd('resume', {}, 'Resuming: draining and raising the arm first');
$('intrCancel').onclick = () => cmd('cancelResume', {}, 'Draining and raising the arm');
$('off').onclick = () => cmd('off', {}, 'Everything is off, including automatic cleaning');
$('selected').onchange = e => { const v = e.target.value; e.target.blur(); cmd('select', {list: v}); };
for (const [id, c] of [['auto', 'auto'], ['lock', 'lock'], ['childlock', 'childlock'], ['serviceOn', 'service']])
  $(id).onchange = e => cmd(c, {on: e.target.checked ? 1 : 0});
$('text').oninput = edited;
$('file').onchange = async e => {
  const f = e.target.files[0];
  if (f) { $('text').value = await f.text(); edited(); }
  e.target.value = '';
};
$('saveTask').onclick = async () => { if (await send('tasklist/' + slot, {text: $('text').value}, 'Program saved')) loadTask(); };
$('resetTask').onclick = async () => {
  if (confirm('Replace this program with the built-in one?') && await send('tasklist/' + slot, {}, 'Built-in program restored')) loadTask();
};
$('simCut').onclick = () => api('sim', {what: 'powerCut'}).then(refresh);
for (const el of all('[data-sim]')) el.onchange = () => api('sim', {what: el.dataset.sim, on: el.checked ? 1 : 0});
addEventListener('hashchange', route);
addEventListener('visibilitychange', () => document.hidden || refresh());
addEventListener('beforeunload', e => { if (editing) e.preventDefault(); });
setInterval(showTimers, 500);
route(); loadSettings(); loop();
