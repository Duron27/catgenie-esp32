'use strict';
// Flow view of a program, drawn like Node-RED. It edits the same program text as the other editors.
const FLOW = {stage: null, sel: null, zoom: 1, drag: null, slot: 0, tap: 0, L: null, geo: null};
const FCOL = {wait: '#e9e39b', bowl: '#c9d6e3', scopper: '#cdbff2', water: '#a3d3f7', waitin: '#a3d3f7', waitout: '#b7dcc9',
  ison: '#d3e4ec', isoff: '#d3e4ec', dospump: '#a9e2d0', drainpump: '#95bde9', dryer: '#f9bd8f', other: '#f0b4b4', note: '#fbfbf3', start: '#c8c8c8', stage: '#d9d9d9'};
const FICON = {
  wait: 'M8 2a6 6 0 1 0 0 12A6 6 0 0 0 8 2zM8 5v3l2 2', bowl: 'M3 8a5 5 0 1 0 2-4M3 1.5V5h3.5', scopper: 'M2 4h12M5 4v7M8 4v7M11 4v7',
  water: 'M8 2C6 6 4 8 4 10a4 4 0 0 0 8 0c0-2-2-4-4-8z', waitin: 'M8 2C6 6 4 8 4 10a4 4 0 0 0 8 0c0-2-2-4-4-8zM4.5 10h7',
  waitout: 'M3 8l3 3 7-7', ison: 'M3 8l3 3 7-7', isoff: 'M3 8l3 3 7-7', dospump: 'M5 3C4 6 3 7 3 9a2.5 2.5 0 0 0 5 0c0-2-1-3-3-6zM12 6v6M9 9h6',
  drainpump: 'M8 2v8M5 7l3 3 3-3M3 13h10', dryer: 'M4 13c-2-3 2-4 0-8M8 13c-2-3 2-4 0-8M12 13c-2-3 2-4 0-8',
  other: 'M8 3v6M8 12v.5', note: 'M3 3h10v7l-3 3H3zM10 13v-3h3', start: 'M5 3l8 5-8 5z', end: 'M4 4h8v8H4z', stage: 'M3 4h10M3 8h10M3 12h6'};
const FNOTE = {
  wait: 'Pauses before the next step. Parts that are on keep running.',
  waitin: 'Waits for the water sensor to read full. Cleaning stops with an error if it takes longer.',
  waitout: 'Checks that the water sensor reads empty. Cleaning stops with an error if it does not within this time.',
  ison: 'Cleaning stops with an error if the valve has no power. Skipped when the valve check is off.',
  isoff: 'Cleaning stops with an error if the valve still has power. Skipped when the valve check is off.',
  note: 'A comment. It does nothing.', other: 'The controller does not understand this line and will refuse the program.'};
const esc = s => String(s).replace(/[&<>"]/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;'})[c]);
const cut = (s, n) => s.length > n ? s.slice(0, n - 1) + '…' : s;
const kindName = k => (KINDS.find(x => x[0] === k) || [k, 'Note'])[1];
const markLine = name => '// ---- ' + name + ' ----';
const blockSecs = k => k.steps.reduce((t, s) => t + (+s.secs || 0), 0);
const blockCount = k => k.steps.filter(s => s.note === null).length;

function stepLabel(s) {
  if (s.note !== null) return s.note || 'Note';
  if (s.kind === 'wait') return 'Wait ' + s.secs + ' s';
  if (s.kind === 'waitin') return 'Fill, up to ' + s.secs + ' s';
  if (s.kind === 'waitout') return 'Empty? up to ' + s.secs + ' s';
  if (s.kind === 'ison') return 'Valve has power?';
  if (s.kind === 'isoff') return 'Valve is off?';
  if (s.kind === 'other') return 'Not understood';
  return kindName(s.kind) + ': ' + ACTIONS[s.kind].find(a => a[0] === s.act)[1].toLowerCase();
}
function stageKind(k) {
  const on = new Set(k.steps.filter(s => s.act === 'on' || s.kind === 'waitin').map(s => s.kind === 'waitin' ? 'water' : s.kind));
  for (const x of ['dryer', 'water', 'dospump', 'drainpump']) if (on.has(x)) return x;
  return k.steps.some(s => s.kind === 'scopper' && s.act !== 'stop') ? 'scopper' : 'bowl';
}
const newLine = k => k === 'note' ? '// note' : writeStep({kind: k, secs: SECS[k], act: ACTIONS[k] && ACTIONS[k][k === 'bowl' || k === 'scopper' ? 1 : 0][0]});
// A first stage without its own heading would merge into whatever is moved in front of it.
function normLines() {
  const l = lines(), L = layout(l.join('\n'));
  if (L && !L.blocks[0].mark) l.splice(L.blocks[0].at, 0, markLine('Start'));
  return l;
}
const stepPos = (k, j) => j < k.steps.length ? k.steps[j].i : k.steps.length ? k.steps.at(-1).i + 1 : k.at + (k.mark ? 1 : 0);

function flowInsert(j, kind) {
  if (FLOW.stage === null) {
    const l = normLines(), L = layout(l.join('\n'));
    l.splice(j < L.blocks.length ? L.blocks[j].at : L.b, 0, markLine('New stage'), 'wait 10', '');
    FLOW.sel = j; setText(l); return;
  }
  const L = layout($('text').value), l = L.lines.slice();
  l.splice(stepPos(L.blocks[FLOW.stage], j), 0, newLine(kind));
  FLOW.sel = j; setText(l);
}
function flowMove(a, j) {
  if (j === a || j === a + 1 || j < 0) return false;
  const sel = j > a ? j - 1 : j;
  if (FLOW.stage === null) {
    const l = normLines(), L = layout(l.join('\n')), A = L.blocks[a], pos = j < L.blocks.length ? L.blocks[j].at : L.b, part = l.slice(A.at, A.end);
    l.splice(pos, 0, ...part); l.splice(A.at + (pos <= A.at ? part.length : 0), part.length);
    FLOW.sel = sel; setText(l);
  } else {
    const L = layout($('text').value), k = L.blocks[FLOW.stage], l = L.lines.slice(), from = k.steps[a].i, pos = stepPos(k, j);
    if (j > k.steps.length) return false;
    l.splice(pos, 0, l[from]); l.splice(from + (pos <= from ? 1 : 0), 1);
    FLOW.sel = sel; setText(l);
  }
  return true;
}
function flowRemove(i) {
  if (FLOW.stage === null) {
    const k = FLOW.L.blocks[i];
    if (!confirm('Remove the stage "' + pretty(k.name) + '" and its ' + blockCount(k) + ' steps?')) return;
    const l = normLines(), L = layout(l.join('\n')), A = L.blocks[i];
    l.splice(A.at, A.end - A.at); FLOW.sel = null; setText(l); return;
  }
  const l = lines(); l.splice(FLOW.L.blocks[FLOW.stage].steps[i].i, 1); FLOW.sel = null; setText(l);
}
function flowDuplicate(i) {
  if (FLOW.stage === null) {
    const l = normLines(), L = layout(l.join('\n')), A = L.blocks[i];
    l.splice(A.end, 0, ...l.slice(A.at, A.end)); FLOW.sel = i + 1; setText(l); return;
  }
  const s = FLOW.L.blocks[FLOW.stage].steps[i], l = lines();
  l.splice(s.i + 1, 0, l[s.i]); FLOW.sel = i + 1; setText(l);
}
function openStage(n) { FLOW.stage = n; FLOW.sel = null; $('flowCanvas').scrollTo(0, 0); drawFlow(); }
function closeStage() { FLOW.sel = FLOW.stage; FLOW.stage = null; drawFlow(); }

function drawFlow() {
  if ($('flowView').hidden) return;
  if (FLOW.slot !== slot) { FLOW.slot = slot; FLOW.stage = FLOW.sel = null; }
  const ro = slot <= 3, text = $('text').value, L = FLOW.L = layout(text), svg = $('flowSvg'), p = problems(text);
  $('flowLock').hidden = !ro; $('flowPal').hidden = ro; $('flowView').classList.toggle('ro', ro); $('fSave').hidden = $('fUndo').hidden = ro;
  $('fUndo').disabled = !undo.length;
  $('flowWarn').textContent = ro ? '' : p ? 'Cannot be saved: ' + p + '.' : editing ? 'Passes the safety checks. Not saved yet.' : '';
  $('flowWarn').className = p ? 'bad' : '';
  if (!L) { svg.innerHTML = ''; $('flowCrumb').textContent = 'Fix the program text first.'; drawPanel(); return; }
  if (FLOW.stage !== null && !L.blocks[FLOW.stage]) FLOW.stage = null;
  const top = FLOW.stage === null, k0 = top ? null : L.blocks[FLOW.stage];
  const items = top ? L.blocks.map(k => ({kind: stageKind(k), label: pretty(k.name), sub: timer(blockSecs(k)) + ' · ' + blockCount(k) + ' steps'}))
    : k0.steps.map(s => ({kind: s.note !== null ? 'note' : s.kind, label: stepLabel(s)}));
  if (FLOW.sel !== null && FLOW.sel >= items.length) FLOW.sel = null;

  $('flowCrumb').replaceChildren(...(top ? [h('b', {}, PROGRAMS[slot - 1])] :
    [h('button', {type: 'button', onclick: closeStage}, '‹ ' + PROGRAMS[slot - 1]), h('b', {}, pretty(k0.name)), h('span', {}, timer(blockSecs(k0)))]));
  const pal = top ? [['stage', 'Stage']] : [...KINDS, ['note', 'Note']];
  $('flowPal').replaceChildren(h('h3', {}, top ? 'Add' : 'Add a step'), ...pal.map(([k, name]) => {
    const el = h('div', {class: 'pal', 'data-kind': k, role: 'button', tabindex: '0', style: 'background:' + (FCOL[k] || FCOL.stage)},
      h('i', {}), h('span', {}, name));
    el.firstChild.innerHTML = '<svg viewBox="0 0 16 16"><path class="ficon" d="' + FICON[k] + '"/></svg>';
    el.onkeydown = e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); flowInsert(FLOW.sel === null ? items.length : FLOW.sel + 1, k); } };
    return el;
  }));

  const W = top ? 196 : 176, H = top ? 50 : 34, GX = 46, GY = 40, PAD = 40;
  const avail = ($('flowCanvas').clientWidth || 700) / FLOW.zoom, cols = Math.max(1, Math.floor((avail - 2 * PAD + GX) / (W + GX)));
  const slots = items.length + 2, pos = i => ({x: PAD + (i % cols) * (W + GX), y: PAD + Math.floor(i / cols) * (H + GY)});
  const cw = PAD * 2 + cols * (W + GX) - GX, ch = PAD * 2 + Math.ceil(slots / cols) * (H + GY) - GY;
  FLOW.geo = {W, H, GX, GY, PAD, cols, n: items.length, pos};
  svg.setAttribute('viewBox', '0 0 ' + cw + ' ' + ch);
  svg.setAttribute('width', cw * FLOW.zoom); svg.setAttribute('height', ch * FLOW.zoom);
  let out = '';
  for (let i = 0; i < slots - 1; i++) {
    const a = pos(i), b = pos(i + 1), ax = a.x + W + 5, ay = a.y + H / 2, bx = b.x - 5, by = b.y + H / 2, my = a.y + H + GY / 2;
    const d = ay === by ? `M${ax} ${ay}C${ax + 22} ${ay} ${bx - 22} ${by} ${bx} ${by}`
      : `M${ax} ${ay}C${ax + 34} ${ay} ${ax + 34} ${my} ${ax} ${my}L${bx} ${my}C${bx - 34} ${my} ${bx - 34} ${by} ${bx} ${by}`;
    out += `<path class="fwire" data-w="${i}" d="${d}"/>`;
  }
  const node = (p, it, i, cls) => {
    const note = it.kind === 'note';
    return `<g class="fnode${cls}" data-i="${i}" transform="translate(${p.x},${p.y})"><title>${esc(it.label)}</title>` +
      `<rect class="fbody" width="${W}" height="${H}" rx="5" fill="${FCOL[it.kind] || FCOL.stage}"${note ? ' stroke-dasharray="4 3"' : ''}/>` +
      (note ? '' : `<path d="M5 0H30V${H}H5A5 5 0 0 1 0 ${H - 5}V5A5 5 0 0 1 5 0Z" fill="rgba(0,0,0,.09)"/><path class="ficon" transform="translate(7 ${H / 2 - 8})" d="${FICON[it.icon || it.kind] || FICON.stage}"/>`) +
      `<text x="${note ? 10 : 38}" y="${it.sub ? H / 2 - 3 : H / 2 + 4.5}">${esc(cut(it.label, note ? 25 : top ? 21 : 19))}</text>` +
      (it.sub ? `<text class="fsub" x="38" y="${H / 2 + 13}">${esc(it.sub)}</text>` : '') +
      (it.noIn ? '' : `<rect class="fport" x="-5" y="${H / 2 - 5}" width="10" height="10" rx="3"/>`) +
      (it.noOut ? '' : `<rect class="fport" x="${W - 5}" y="${H / 2 - 5}" width="10" height="10" rx="3"/>`) + '</g>';
  };
  out += node(pos(0), {kind: 'start', label: top ? 'Start' : 'From the last stage', noIn: true}, 's', ' fend');
  items.forEach((it, i) => out += node(pos(i + 1), it, i, FLOW.sel === i ? ' sel' : ''));
  out += node(pos(slots - 1), {kind: 'start', icon: 'end', label: top ? 'Done' : 'To the next stage', noOut: true}, 'e', ' fend');
  svg.innerHTML = out;
  drawPanel();
  if (typeof st !== 'undefined') flowLive(st);
}

function drawPanel() {
  const P = $('flowPanel'), L = FLOW.L, ro = slot <= 3, top = FLOW.stage === null;
  P.replaceChildren();
  if (!L || FLOW.sel === null) {
    P.append(h('p', {class: 'fhint'}, top ? 'Tap a stage to see it. Tap it twice, or press Open steps, to see its steps.' :
      'Tap a step to see or change it.' + (ro ? '' : ' Drag steps to reorder them, or add new ones from the palette.')));
    return;
  }
  const i = FLOW.sel, last = top ? L.blocks.length - 1 : L.blocks[FLOW.stage].steps.length - 1;
  const tools = ro ? [] : [btn('Duplicate', 'Duplicate', () => flowDuplicate(i)), btn('Remove', 'Remove', () => flowRemove(i)),
    btn('← Earlier', 'Move earlier', () => flowMove(i, i - 1)), btn('Later →', 'Move later', () => flowMove(i, i + 2))];
  if (i === 0) tools[2] && (tools[2].disabled = true);
  if (i === last) tools[3] && (tools[3].disabled = true);
  if (top) {
    const k = L.blocks[i], used = [...new Set(k.steps.filter(s => ACTIONS[s.kind] && s.act !== 'stop').map(s => kindName(s.kind)))];
    P.append(h('h3', {}, pretty(k.name)), h('p', {}, timer(blockSecs(k)) + ' · ' + blockCount(k) + ' steps'), h('p', {class: 'fhint'}, 'Uses: ' + (used.join(', ') || 'nothing')));
    if (!ro) P.append(h('label', {}, 'Name', h('input', {value: pretty(k.name), onchange: e => {
      const l = lines(); if (k.mark) l[k.at] = markLine(e.target.value); else l.splice(k.at, 0, markLine(e.target.value)); setText(l);
    }})));
    P.append(h('div', {class: 'fbtns'}, h('button', {type: 'button', class: 'primary', onclick: () => openStage(i)}, 'Open steps'), ...tools));
    return;
  }
  const s = L.blocks[FLOW.stage].steps[i], kind = s.note !== null ? 'note' : s.kind;
  P.append(h('h3', {}, stepLabel(s)), h('p', {class: 'fhint'}, FNOTE[kind] || 'Stays this way until a later step changes it.' +
    (kind === 'water' ? ' The controller cuts the water after 2 minutes whatever the program says.' : kind === 'dryer' ? ' The controller cuts the dryer after 30 minutes whatever the program says.' : '')));
  if (kind === 'note') P.append(h('label', {}, 'Comment', h('input', {value: s.note, onchange: e => change(s.i, '// ' + e.target.value)})));
  else if (kind !== 'other') {
    const type = h('select', {onchange: e => { const v = e.target.value; change(s.i, writeStep({kind: v, secs: SECS[v], act: ACTIONS[v] && ACTIONS[v][0][0]})); }},
      KINDS.map(([v, t]) => h('option', {value: v}, t)));
    type.value = kind;
    P.append(h('label', {}, 'Step', type));
    if (ACTIONS[kind]) {
      const a = h('select', {onchange: e => change(s.i, writeStep({...s, act: e.target.value}))}, ACTIONS[kind].map(([v, t]) => h('option', {value: v}, t)));
      a.value = s.act; P.append(h('label', {}, 'Action', a));
    } else if (s.secs !== undefined) P.append(h('label', {}, kind === 'wait' ? 'Seconds' : 'Seconds at most',
      h('input', {type: 'number', min: '0.1', max: '3600', step: '0.1', value: s.secs, onchange: e => change(s.i, writeStep({...s, secs: e.target.value}))})));
  } else P.append(h('label', {}, 'Text', h('input', {value: lines()[s.i].trim(), onchange: e => change(s.i, e.target.value)})));
  if (ro) for (const c of P.querySelectorAll('select,input')) c.disabled = true;
  P.append(h('div', {class: 'fbtns'}, ...tools));
}

// Lights up the running stage or step while the shown program runs.
function flowLive(s) {
  const svg = $('flowSvg');
  if ($('flowView').hidden || !FLOW.L) return;
  for (const e of svg.querySelectorAll('.run')) e.classList.remove('run');
  if (!s || !s.state || s.stage || s.running !== slot || editing) return;
  let c = 0, hit = null;
  FLOW.L.blocks.forEach((k, n) => k.steps.forEach((x, m) => { if (x.note === null && ++c === s.step) hit = [n, m]; }));
  if (!hit) return;
  const i = FLOW.stage === null ? hit[0] : FLOW.stage === hit[0] ? hit[1] : null;
  if (i === null) return;
  svg.querySelector('.fnode[data-i="' + i + '"]')?.classList.add('run');
  svg.querySelector('.fwire[data-w="' + i + '"]')?.classList.add('run');
}

// ---------------------------------------------------------------- dragging

function svgPoint(e) {
  const svg = $('flowSvg'), r = svg.getBoundingClientRect(), vb = svg.viewBox.baseVal;
  return {x: (e.clientX - r.left) * vb.width / r.width, y: (e.clientY - r.top) * vb.height / r.height, z: r.width / vb.width};
}
function gapAt(e) {
  const g = FLOW.geo, p = svgPoint(e), slots = g.n + 2, rows = Math.ceil(slots / g.cols);
  const row = Math.max(0, Math.min(rows - 1, Math.floor((p.y - g.PAD + g.GY / 2) / (g.H + g.GY))));
  const c = Math.max(0, Math.min(g.cols, Math.round((p.x - g.PAD + g.GX / 2) / (g.W + g.GX))));
  const at = Math.max(1, Math.min(slots - 1, row * g.cols + c)), r2 = Math.floor(at / g.cols), c2 = at % g.cols;
  return {j: at - 1, x: g.PAD + (c2 || (r2 && c === g.cols ? g.cols : 0)) * (g.W + g.GX) - g.GX / 2, y: g.PAD + (c === g.cols && c2 === 0 ? r2 - 1 : r2) * (g.H + g.GY)};
}
const inCanvas = e => { const r = $('flowCanvas').getBoundingClientRect(); return e.clientX >= r.left && e.clientX <= r.right && e.clientY >= r.top && e.clientY <= r.bottom; };
function marker(e) {
  let m = $('fins');
  if (!e || !inCanvas(e)) { if (m) m.remove(); return; }
  if (!m) { m = document.createElementNS('http://www.w3.org/2000/svg', 'line'); m.id = 'fins'; $('flowSvg').append(m); }
  const g = gapAt(e);
  m.setAttribute('x1', g.x); m.setAttribute('x2', g.x); m.setAttribute('y1', g.y - 6); m.setAttribute('y2', g.y + FLOW.geo.H + 6);
}
$('flowSvg').addEventListener('pointerdown', e => {
  const g = e.target.closest('.fnode');
  if (!g || g.dataset.i === 's' || g.dataset.i === 'e' || e.button) return;
  e.preventDefault();
  const p = FLOW.geo.pos(+g.dataset.i + 1);
  FLOW.drag = {i: +g.dataset.i, g, x0: e.clientX, y0: e.clientY, px: p.x, py: p.y, moved: false};
});
$('flowPal').addEventListener('pointerdown', e => {
  const el = e.target.closest('.pal');
  if (!el || e.button) return;
  e.preventDefault();
  FLOW.drag = {kind: el.dataset.kind, el, x0: e.clientX, y0: e.clientY, moved: false};
});
addEventListener('pointermove', e => {
  const d = FLOW.drag;
  if (!d || (!d.moved && Math.hypot(e.clientX - d.x0, e.clientY - d.y0) < 6) || slot <= 3) return;
  d.moved = true;
  if (d.g) {
    const z = svgPoint(e).z;
    d.g.setAttribute('transform', 'translate(' + (d.px + (e.clientX - d.x0) / z) + ',' + (d.py + (e.clientY - d.y0) / z) + ')');
    d.g.classList.add('dragging'); d.g.parentNode.append(d.g);
  } else {
    if (!d.ghost) { d.ghost = d.el.cloneNode(true); d.ghost.classList.add('ghost'); document.body.append(d.ghost); }
    d.ghost.style.left = e.clientX - 20 + 'px'; d.ghost.style.top = e.clientY - 15 + 'px';
  }
  marker(e);
});
addEventListener('pointerup', e => {
  const d = FLOW.drag;
  if (!d) return;
  FLOW.drag = null; marker(null);
  if (d.ghost) d.ghost.remove();
  if (!d.moved) {
    if (!d.g) { if (slot > 3) flowInsert(FLOW.sel === null ? FLOW.geo.n : FLOW.sel + 1, d.kind); return; }
    const again = FLOW.sel === d.i && Date.now() - FLOW.tap < 450;
    FLOW.tap = Date.now();
    if (again && FLOW.stage === null) openStage(d.i); else { FLOW.sel = d.i; drawFlow(); }
    return;
  }
  if (!inCanvas(e)) { drawFlow(); return; }
  const {j} = gapAt(e);
  if (d.g) { if (!flowMove(d.i, j)) drawFlow(); } else flowInsert(j, d.kind);
});
addEventListener('pointercancel', () => { if (FLOW.drag) { if (FLOW.drag.ghost) FLOW.drag.ghost.remove(); FLOW.drag = null; marker(null); drawFlow(); } });

// ---------------------------------------------------------------- set up

function setView(v) {
  try { localStorage.cgView = v; } catch (e) {}
  $('chart').hidden = v === 'flow'; $('flowView').hidden = v !== 'flow';
  for (const b of all('#views button')) b.setAttribute('aria-pressed', b.dataset.view === v);
  drawFlow();
}
for (const b of all('#views button')) b.onclick = () => setView(b.dataset.view);
$('fSave').onclick = () => $('saveTask').click();
$('fUndo').onclick = () => { if (!undo.length) return; $('text').value = undo.pop(); $('vundo').disabled = !undo.length; edited(); };
$('fIn').onclick = () => { FLOW.zoom = Math.min(1.6, FLOW.zoom + .2); drawFlow(); };
$('fOut').onclick = () => { FLOW.zoom = Math.max(.6, FLOW.zoom - .2); drawFlow(); };
let flowResize;
addEventListener('resize', () => { clearTimeout(flowResize); flowResize = setTimeout(drawFlow, 150); });
setView((() => { try { return localStorage.cgView; } catch (e) { return ''; } })() === 'flow' ? 'flow' : 'chart');
