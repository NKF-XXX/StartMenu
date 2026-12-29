// The desk around the menu, as in the program: the big player, widgets beside the menu that fold into small squares,
// and the windows of the bar (volume with a mixer, network, calendar with weather, timer). All data here is made up.
(function () {
'use strict';
const D = document.documentElement, $ = (s, r) => (r || document).querySelector(s), $$ = (s, r) => [...(r || document).querySelectorAll(s)];
const { L, S, ic, cover, esc, mmss, loc, isle, put, paint, openPop, closePop, drag, icon, pops, pop, menu } = Demo;
const desk = $('#top'), wings = { l: $('#wingl'), r: $('#wingr') }, bigp = $('#bigp'), calm = matchMedia('(prefers-reduced-motion: reduce)');
const chips = document.createElement('div'); chips.className = 'chips'; chips.innerHTML = '<div data-side="l"></div><div data-side="r"></div>'; bigp.before(chips);
const X = { right: '<path d="m9 6 6 6-6 6"/>', fold: '<rect x="4" y="4" width="16" height="16" rx="3"/><rect x="13" y="7" width="4" height="4" fill="currentColor"/>', close: '<path d="m6 6 12 12M18 6 6 18"/>', down: '<path d="m6 9 6 6 6-6"/>', wifi: '<path d="M3 9.500a13 13 0 0 1 18 0M6 13a8.500 8.500 0 0 1 12 0M9 16.200a4.300 4.300 0 0 1 6 0"/><circle cx="12" cy="19" r="1" fill="currentColor"/>', bt: '<path d="m7 7.500 10 9L12 21V3l5 4.500-10 9"/>', plane: '<path d="M12 3c1 0 1.500 1.500 1.500 3v3.500L21 14v2l-7.500-2.300V18l2 1.500V21L12 20l-3.500 1v-1.500l2-1.500v-4.300L3 16v-2l7.500-4.500V6c0-1.500.500-3 1.500-3z" fill="currentColor" stroke="none"/>', bell: '<path d="M6 17V11a6 6 0 0 1 12 0v6l1.500 1.500h-15zM10 20.500h4"/>', lock: '<path d="M6 11h12v9H6zM8.500 11V8a3.500 3.500 0 0 1 7 0v3"/>', plus: '<path d="M12 5v14M5 12h14"/>', bars: '<path d="M6 20v-7M12 20V5M18 20v-10" stroke-width="2.600"/>', up: '<path d="m6 15 6-6 6 6"/>' };
$('#icons').insertAdjacentHTML('beforeend', Object.entries(X).map(([k, v]) => `<symbol id="i-${k}" viewBox="0 0 24 24">${v}</symbol>`).join(''));

/* ---------- weather: coloured pictures ---------- */
const CL = (c, y = 0) => `<path transform="translate(0 ${y})" d="M9 23a5 5 0 0 1-.6-9.960A7.200 7.200 0 0 1 22.300 12 5.600 5.600 0 0 1 23 23z" fill="${c}"/>`, SUN = (x, y, r) => `<g stroke="#ffbf2e" stroke-width="2" stroke-linecap="round">${[0, 45, 90, 135, 180, 225, 270, 315].map(a => `<path transform="rotate(${a} ${x} ${y})" d="M${x} ${y - r - 2.600}v-2"/>`).join('')}</g><circle cx="${x}" cy="${y}" r="${r}" fill="#ffbf2e"/>`;
const sky = { part: SUN(11, 10.500, 4.500) + CL('#cdd5e4', 3), sun: SUN(16, 16, 6), cloud: CL('#cdd5e4', 1), rain: CL('#9aa5ba', -2) + '<path d="m11 24-1.500 4M16 24l-1.500 4M21 24l-1.500 4" stroke="#4aa0ff" stroke-width="2" stroke-linecap="round"/>', snow: CL('#cdd5e4', -2) + '<g fill="#8fc6ff"><circle cx="11" cy="25.500" r="1.300"/><circle cx="16" cy="28" r="1.300"/><circle cx="21" cy="25.500" r="1.300"/></g>', storm: CL('#8a94aa', -2) + '<path d="m16.500 21-4 5h3l-1.500 4.500 5-6h-3l2-3.500z" fill="#ffbf2e"/>' };
const wx = (k, s) => `<svg class="wx" viewBox="0 0 32 32" style="width:${s}rem;height:${s}rem" aria-hidden="true">${sky[k]}</svg>`;
const week = [['part', 18, 11], ['rain', 12, 5], ['cloud', 15, 8], ['sun', 21, 12], ['storm', 23, 15]];
const dayName = n => n ? new Date(Date.now() + n * 864e5).toLocaleDateString(loc(), { weekday: 'short' }) : L('Today', 'Сегодня');
const forecast = () => `<div class="fc">${week.map((d, i) => `<span><small>${dayName(i)}</small>${wx(d[0], 1.5)}<b>${d[1]}°</b><small>${d[2]}°</small></span>`).join('')}</div>`;
Demo.wx = () => wx('part', .9375);

/* ---------- sliders: one value, many places ---------- */
const V = { bright: 70, sys: 100, music: 70, web: 40, call: 55 };
const get = k => k === 'vol' ? (Music.mute ? 0 : Math.round(Music.vol * 100)) : V[k];
const slider = (k, name) => `<input type="range" class="sl" data-sl="${k}" min="0" max="100" value="${get(k)}" style="--v:${get(k)}%" aria-label="${esc(name)}">`;
const num = k => `<output class="num" data-out="${k}">${get(k)}</output>`;
function show(k) { const v = get(k); $$(`[data-sl=${k}]`).forEach(e => { if (+e.value !== v) e.value = v; e.style.setProperty('--v', v + '%'); }); $$(`[data-out=${k}]`).forEach(e => e.textContent = v); if (k === 'bright') $('#wall').style.filter = v < 70 ? `brightness(${.45 + v / 127})` : ''; }
function setSl(k, v) { v = Math.round(Math.max(0, Math.min(100, v))); if (k === 'vol') Music.setVol(v / 100); else V[k] = v; show(k); }
addEventListener('input', e => { const k = e.target.dataset && e.target.dataset.sl; if (k) setSl(k, +e.target.value); });
const progs = () => [['sys', ic('vol'), L('System sounds', 'Системные звуки')], ['web', icon('browser'), L('Browser', 'Браузер')], ['music', icon('music'), L('Music', 'Музыка')], ['call', icon('chat'), L('Call', 'Звонок')]];
let out = 0; const outs = () => [L('Speakers (Realtek Audio)', 'Динамики (Realtek Audio)'), L('Headphones (USB)', 'Наушники (USB)')];
const progRows = n => progs().slice(0, n).map(p => `<div class="prog">${p[1]}<span>${p[2]}</span>${slider(p[0], p[2])}${num(p[0])}</div>`).join('');

/* ---------- windows of the bar ---------- */
const net = { wifi: true, bt: true, air: false };
function quick(p, sec) {
  p.classList.add('quick'); const low = innerHeight < 820;
  const tl = (k, i, n, a, more) => `<button class="qt${net[k] ? ' on' : ''}" data-net="${k}" aria-pressed="${!!net[k]}">${ic(i)}<span><b>${n}</b><small>${a}</small></span>${more ? `<i>${ic(more)}</i>` : ''}</button>`;
  const on = v => v ? L('On', 'Вкл') : L('Off', 'Выкл');
  p.innerHTML = `<div class="qts">${tl('wifi', 'wifi', 'Wi-Fi', net.wifi ? 'Studio-5G' : on(0), sec === 'net' ? 'up' : 'down')}${tl('bt', 'bt', 'Bluetooth', on(net.bt), 'right')}${tl('air', 'plane', L('Flight mode', 'Режим полёта'), on(net.air))}<button class="qt">${ic('batt')}<span><b>${L('Battery saver', 'Экономия заряда')}</b><small>${L('Settings', 'Параметры')}</small></span></button>${low ? '' : `<button class="qt wide">${ic('bell')}<span><b>${L('Notifications', 'Уведомления')}</b><small>${L('Focus and “do not disturb”', 'Фокус и «не беспокоить»')}</small></span></button>`}</div>${sec === 'net' ? netBlock() : ''}
    <div class="qs">${ic('sun')}${slider('bright', L('Brightness', 'Яркость'))}${num('bright')}</div>
    ${sec === 'net' ? `<div class="qs">${ic('vol')}${slider('vol', L('Volume', 'Громкость'))}${num('vol')}</div>` : `<div class="mix"><div class="qs">${ic('vol')}${slider('vol', L('Volume', 'Громкость'))}${num('vol')}</div><h5>${L('Apps', 'Программы')}</h5>${progRows(low ? 3 : 4)}<h5>${L('Output', 'Вывод')}</h5>${outs().map((o, i) => `<button class="outd" data-o="${i}">${o}${i === out ? '<em>✓</em>' : ''}</button>`).join('')}</div>`}
    <footer><span><b class="num">76%</b> · ${L('On battery', 'От батареи')}</span><span>${L('All settings', 'Все параметры')}</span></footer>`;
  p.onclick = e => {
    const n = e.target.closest('[data-net]'), o = e.target.closest('[data-o]');
    if (n) { const k = n.dataset.net; net[k] = !net[k]; if (k === 'air' && net.air) net.wifi = net.bt = false; else if (k !== 'air' && net[k]) net.air = false; quick(p, sec); }
    else if (o) { out = +o.dataset.o; quick(p, sec); drawWid('mixer'); }
  };
}
const spark = (a, h, max) => { const m = max || Math.max(...a) * 1.15 || 1, pt = a.map((v, i) => `${(i / (a.length - 1) * 300).toFixed(1)} ${(h - 2 - Math.min(1, v / m) * (h - 6)).toFixed(1)}`); return `<svg class="spark" viewBox="0 0 300 ${h}" preserveAspectRatio="none" aria-hidden="true"><path class="f" d="M0 ${h}L${pt.join('L')}L300 ${h}z"/><path class="s" d="M${pt.join('L')}" vector-effect="non-scaling-stroke"/></svg>`; };
const fmt = v => v.toFixed(1).replace('.', L('.', ','));
const netBlock = () => `<div class="nets"><div class="speed" data-live="net">${speed()}</div><div class="nl"><h5>${L('Wi-Fi networks', 'Сети Wi-Fi')}</h5>${[['Studio-5G', L('Connected', 'Подключено')], ['Kitchen', L('Saved', 'Сохранена')], ['Guest', L('Open network', 'Открытая сеть')]].map((n, i) => `<div class="${i || !net.wifi ? '' : 'on'}">${ic('wifi')}<span><b>${n[0]}</b><small>${i || net.wifi ? n[1] : L('Saved', 'Сохранена')}</small></span></div>`).join('')}</div></div>`;
const speed = () => `<p><span><small>↓</small> <b class="num">${fmt(S.down)}</b> <small>${L('Mbps', 'Мбит/с')}</small></span><span><small>↑</small> <b class="num">${fmt(S.up)}</b> <small>${L('Mbps', 'Мбит/с')}</small></span></p>${spark(hist.net, 54)}<small class="cap">${L('the last minute', 'последняя минута')}</small>`;
pops.vol = p => quick(p, 'sound'); pops.net = p => quick(p, 'net');

let picked = 0, off = 0; const tasks = { 0: 3, 3: 2, 7: 1, 9: 3, 12: 1, '-6': 1, '-4': 2 };
pops.cal = p => {
  p.classList.add('calw'); const d = new Date(), first = new Date(d.getFullYear(), d.getMonth() + off, 1), start = new Date(first); start.setDate(1 - (first.getDay() + 6) % 7);
  const cap = s => s[0].toUpperCase() + s.slice(1), day0 = x => Math.round((new Date(x.getFullYear(), x.getMonth(), x.getDate()) - new Date(d.getFullYear(), d.getMonth(), d.getDate())) / 864e5);
  p.innerHTML = `<div class="ch"><div><time class="num" data-live="clock">${clock()}</time><b>${cap(d.toLocaleDateString(loc(), { weekday: 'long', day: 'numeric', month: 'long' }))}</b></div><div class="cw"><span>${wx('part', 2.125)}<b class="num">17°</b></span><b>${L('Partly cloudy', 'Малооблачно')}</b><small>${L('Feels like 15°', 'Ощущается 15°')}</small></div></div>${forecast()}
    <div class="cm"><b>${cap(first.toLocaleDateString(loc(), { month: 'long', year: 'numeric' }))}</b><button data-mo="-1" aria-label="${L('Previous month', 'Прошлый месяц')}">${ic('up')}</button><button data-mo="1" aria-label="${L('Next month', 'Следующий месяц')}">${ic('down')}</button></div>
    <div class="cg num">${(L('MO TU WE TH FR SA SU', 'ПН ВТ СР ЧТ ПТ СБ ВС')).split(' ').map(s => `<small>${s}</small>`).join('')}${Array.from({ length: 42 }, (_, i) => { const x = new Date(start); x.setDate(start.getDate() + i); const k = day0(x); return `<button data-day="${k}" class="${x.getMonth() !== first.getMonth() ? 'dim ' : ''}${k === 0 ? 'now' : ''}${k === picked && k ? ' sel' : ''}">${x.getDate()}<i>${'<s></s>'.repeat(tasks[k] || 0)}</i></button>`; }).join('')}</div>
    <div class="cb"><button class="gb" data-add>${ic('plus')}${L('Task', 'Дело')}</button><button class="gb" data-tm>${ic('timer')}${L('Timer', 'Таймер')}</button></div>
    <footer><span>${tasks[picked] ? L(`Tasks: ${tasks[picked]} · next at 15:30`, `Дел: ${tasks[picked]} · ближайшее 15:30`) : L('No tasks on this day', 'В этот день дел нет')}</span><span>${L('Settings', 'Параметры')}</span></footer>`;
  p.onclick = e => {
    const b = e.target.closest('button'); if (!b) return;
    if (b.dataset.mo) off += +b.dataset.mo; else if (b.dataset.day) picked = +b.dataset.day; else if ('add' in b.dataset) tasks[picked] = Math.min(3, (tasks[picked] || 0) + 1);
    else if ('tm' in b.dataset) { closePop(); put('timer', true); runTimer(5); return; }
    pops.cal(p);
  };
};
const clock = () => { const d = new Date(), t = d.toLocaleTimeString(loc(), { hour: '2-digit', minute: '2-digit' }); return `${t}<small>:${String(d.getSeconds()).padStart(2, '0')}</small>`; };

/* ---------- timer: the same one on the bar, in its window and in the widget ---------- */
function runTimer(min) { S.timer = { left: min * 60, all: min * 60, run: true, at: performance.now() }; paint('timer'); drawWid('timer'); chipText(); }
const ring = () => { const t = S.timer, k = t ? (t.done ? 1 : t.left / t.all) : 1, len = 2 * Math.PI * 44; return `<svg viewBox="0 0 100 100" aria-hidden="true"><circle cx="50" cy="50" r="44"/><circle class="v" cx="50" cy="50" r="44" stroke-dasharray="${(k * len).toFixed(1)} ${len.toFixed(1)}"/></svg><span><b class="num">${t ? mmss(t.left) : '25:00'}</b><small>${t ? t.done ? L('Time is up', 'Время вышло') : t.run ? L('Focus', 'Работа') : L('Paused', 'Пауза') : L('Ready', 'Готов')}</small></span>`; };
function timerBody(p) {
  const t = S.timer;
  p.innerHTML = `<div class="ring${t && t.done ? ' done' : ''}">${ring()}</div><div class="tb">${t ? `<button class="gb main" data-t="p">${t.done ? L('Dismiss', 'Убрать') : t.run ? L('Pause', 'Пауза') : L('Go on', 'Дальше')}</button><button class="gb" data-t="x">${L('Reset', 'Сброс')}</button>` : `<button class="gb main" data-m="25">${L('Start', 'Старт')}</button><button class="gb" data-m="5">5 ${L('min', 'мин')}</button>`}</div>`;
  p.onclick = e => { const b = e.target.closest('button'); if (!b) return; if (b.dataset.m) runTimer(+b.dataset.m); else if (b.dataset.t === 'x' || S.timer.done) S.timer = null; else { S.timer.run = !S.timer.run; S.timer.at = performance.now(); } paint('timer'); drawWid('timer'); chipText(); if (p.closest('.pop')) timerWin(pop); };
}
const timerWin = p => { p.classList.add('tim'); p.innerHTML = `<h4>${L('Timer', 'Таймер')}</h4><div></div>`; timerBody(p.lastElementChild); };
pops.timer = timerWin;

/* ---------- widgets ---------- */
const hist = { cpu: [], ram: [], gpu: [], net: [] }; for (let i = 0; i < 40; i++) { hist.cpu.push(.3 + .12 * Math.sin(i / 3) + .05 * Math.sin(i * 1.7)); hist.ram.push(.53 + .01 * Math.sin(i / 7)); hist.gpu.push(.2 + .1 * Math.sin(i / 5 + 2)); hist.net.push(14 + 11 * Math.sin(i / 3.300) + 4 * Math.sin(i * 1.300)); }
const watts = [2, 2, 2, 2, 2, 2, 2, 3, 9, 14, 17, 16, 12, 38, 46, 44, 30, 18, 15, 13, 17, 12, 0, 0];
const meters = () => [[L('CPU', 'ЦП'), 'cpu', Math.round(S.cpu * 100) + '%', 1], [L('Memory', 'ОЗУ') + L(' · 17.3 / 32 ', ' · 17,3 / 32 ') + L('GB', 'ГБ'), 'ram', Math.round(S.ram * 100) + '%', 1], [L('Graphics', 'ГП'), 'gpu', Math.round(hist.gpu.at(-1) * 100) + '%', 1], [L('Network', 'Сеть') + ` · ↑ ${fmt(S.up)}`, 'net', '↓ ' + fmt(S.down), 0]].map(m => `<div class="mt"><p><small>${m[0]}</small><b class="num">${m[2]}</b></p>${spark(hist[m[1]], 30, m[3])}</div>`).join('');
const W = {
  mixer: { side: 'l', n: ['Sound', 'Звук'], chip: () => [ic('vol'), get('vol') + '%'], body: () => `<div class="qs">${ic('vol')}${slider('vol', L('Volume', 'Громкость'))}${num('vol')}</div><h5>${L('Apps', 'Программы')}</h5>${progRows(4)}<h5>${L('Output', 'Вывод')}</h5>${outs().map((o, i) => `<button class="outr${i === out ? ' on' : ''}" data-o="${i}"><i></i>${o}</button>`).join('')}` },
  weather: { side: 'r', n: ['Weather', 'Погода'], sub: ['Riverside', 'Приморск'], chip: () => [wx('part', 1.375), '17°'], body: () => `<div class="wn">${wx('part', 3)}<b class="num">17°</b><p>${L('Feels like 15°<br>Wind 12 km/h<br>Humidity 64%', 'Ощущается 15°<br>Ветер 12 км/ч<br>Влажность 64%')}</p></div><p class="rain">${L('Rain from 02:00, 70%', 'Дождь с 02:00, 70%')}</p>${forecast()}<svg class="curve" viewBox="0 0 280 56" aria-hidden="true"><path d="M4 28C35 14 55 8 75 8s45 10 70 20 25 22 58 22 48-6 73-18"/><g><circle cx="4" cy="28" r="2.500"/><circle cx="75" cy="8" r="2.500"/><circle cx="145" cy="28" r="2.500"/><circle cx="205" cy="50" r="2.500"/></g></svg><div class="hrs num"><span>23:00 14°</span><span>05:00 11°</span><span>11:00 18°</span><span>17:00 16°</span></div>` },
  energy: { side: 'l', n: ['Electricity', 'Электричество'], sub: ['now 45 W', 'сейчас 45 Вт'], chip: () => [ic('bolt'), L('45 W', '45 Вт')], body: () => `<b class="kwh num">1${L('.', ',')}16 ${L('kWh', 'кВт·ч')}</b><div class="wb">${watts.map(w => `<i style="--a:${Math.min(w, 14) / 46};--b:${Math.max(0, w - 14) / 46}"></i>`).join('')}</div><div class="hrs num"><span>00</span><span>06</span><span>12</span><span>18</span><span>24</span></div><p class="lg"><span>${L('Processor 32 W', 'Процессор 32 Вт')}</span><span>${L('Graphics 13 W', 'Видеокарта 13 Вт')}</span></p>` },
  monitor: { side: 'r', n: ['Monitor', 'Монитор'], chip: () => [ic('bars'), Math.round(S.cpu * 100) + '%'], body: meters, live: true },
  timer: { side: 'r', n: ['Timer', 'Таймер'], chip: () => [ic('timer'), S.timer ? S.timer.done ? L('Done', 'Готово') : mmss(S.timer.left) : '25:00'], fill: timerBody },
  notes: { side: 'l', n: ['Notes and list', 'Заметки и список'], chip: () => [ic('note'), S.notes.filter(n => !n[0]).length], fill: p => pops.notes(p) }
};
const cols = { l: ['mixer'], r: ['weather'] }, folded = ['energy', 'notes', 'monitor', 'timer']; let player = 'open';
const wide = () => D.classList.contains('deck') && innerWidth > 1160;
const wid = id => $(`.wid[data-w=${id}]`), chip = id => $(`.chip[data-w=${id}]`, chips);
function fillWid(el, id) { const w = W[id], b = $('.wb0', el); if (w.fill) w.fill(b); else { b.innerHTML = w.body(); b.onclick = e => { const o = e.target.closest('[data-o]'); if (o) { out = +o.dataset.o; drawWid('mixer'); } }; } }
function drawWid(id) { const e = wid(id); if (e) fillWid(e, id); }
function makeWid(id) {
  const w = W[id], e = document.createElement('section'); e.className = 'wid'; e.dataset.w = id;
  e.innerHTML = `<header><h4>${L(...w.n)}</h4>${w.sub ? `<small>${L(...w.sub)}</small>` : ''}<button class="fold" data-fold title="${L('Fold', 'Свернуть')}" aria-label="${L('Fold', 'Свернуть')}">${ic('fold')}</button><button data-shut title="${L('Close', 'Закрыть')}" aria-label="${L('Close', 'Закрыть')}">${ic('close')}</button></header><div class="wb0"></div>`;
  fillWid(e, id); return e;
}
function drawDesk() { for (const s of 'lr') wings[s].replaceChildren(...cols[s].map(makeWid)); drawChips(); drawPlayer(); }
function drawChips() {
  for (const s of 'lr') {
    const ids = folded.filter(i => W[i].side === s); if (s === 'l' && player === 'chip') ids.push('player');
    $(`[data-side=${s}]`, chips).innerHTML = ids.map(i => i === 'player' ? `<button class="chip pic" data-w="player" aria-label="${L('Player', 'Плеер')}">${cover(Music.i)}</button>` : `<button class="chip" data-w="${i}" title="${L(...W[i].n)}" aria-label="${L(...W[i].n)}">${face(i)}</button>`).join('') + (s === 'r' && closed().length ? `<button class="chip add" data-add title="${L('Add a widget', 'Добавить виджет')}" aria-label="${L('Add a widget', 'Добавить виджет')}">${ic('plus')}</button>` : '');
  }
}
const face = i => { const c = W[i].chip(); return `${c[0]}<span class="num">${c[1]}</span>`; };
const closed = () => Object.keys(W).filter(i => !folded.includes(i) && !cols.l.includes(i) && !cols.r.includes(i)).concat(player === 'shut' ? ['player'] : []);
function chipText() { folded.forEach(i => { const e = chip(i), t = $('span', e || document.createElement('i')), v = String(W[i].chip()[1]); if (t && t.textContent !== v) t.textContent = v; if (e && i === 'timer') e.classList.toggle('done', !!(S.timer && S.timer.done)); }); }

/* flight between a widget and its square: a plate that changes its size, 260 ms as in the program */
const box = e => { const r = e.getBoundingClientRect(); return { left: r.left + 'px', top: r.top + 'px', width: r.width + 'px', height: r.height + 'px' }; };
function fly(a, src, b, dst, end) {
  if (calm.matches || !a || !b) return end && end();
  const g = document.createElement('div'); g.className = 'fly'; const c1 = src.cloneNode(true), c2 = dst.cloneNode(true); [c1, c2].forEach(c => { c.removeAttribute('data-w'); g.append(c); }); c1.style.cssText = `width:${a.width};height:${a.height}`; c2.style.cssText = `width:${b.width};height:${b.height}`; document.body.append(g);
  const o = { duration: 280, easing: 'cubic-bezier(.3, .7, .2, 1)', fill: 'both' };
  c1.animate([{ opacity: 1 }, { opacity: 0, offset: .5 }, { opacity: 0 }], o); c2.animate([{ opacity: 0 }, { opacity: 0, offset: .4 }, { opacity: 1 }], o);
  g.animate([a, b], o).onfinish = () => { g.remove(); end && end(); };
}
function slide(list, work) { // neighbours glide to their new places
  const was = list().map(n => [n, n.getBoundingClientRect()]); work(); if (calm.matches) return;
  was.forEach(([n, a]) => { if (!n.isConnected) return; const b = n.getBoundingClientRect(); if (a.top !== b.top || a.left !== b.left) n.animate([{ transform: `translate(${a.left - b.left}px, ${a.top - b.top}px)` }, { transform: 'none' }], { duration: 260, easing: 'cubic-bezier(.3, .7, .2, 1)' }); });
}
const all = () => $$('.wid', desk), full = w => { const e = $$('.wid:not(.ghost)', w).at(-1); return e.offsetTop + e.offsetHeight > w.clientHeight + 1; };
function fold(id) {
  const e = wid(id); if (!e) return; const a = box(e), src = e; closePop();
  slide(all, () => { e.remove(); for (const s of 'lr') cols[s] = cols[s].filter(i => i !== id); folded.push(id); drawChips(); });
  const c = chip(id); if (!c || !c.offsetWidth) return; c.style.visibility = 'hidden'; fly(a, src, box(c), c, () => { const n = chip(id); if (n) n.style.visibility = ''; });
}
function unfold(id) {
  const c = chip(id); if (!wide()) { if (c) openPop(c, p => { p.classList.add('wpop'); p.innerHTML = `<h4>${L(...W[id].n)}</h4><div class="wb0"></div>`; fillWid(p, id); }); return; }
  const a = c && box(c), src = c && c.cloneNode(true), s = W[id].side; const e = makeWid(id);
  folded.splice(folded.indexOf(id), folded.includes(id) ? 1 : 0); drawChips();
  slide(all, () => { wings[s].prepend(e); cols[s].unshift(id); });
  while (cols[s].length > 1 && full(wings[s])) fold(cols[s].at(-1)); // no room for both
  e.style.visibility = 'hidden'; if (a) fly(a, src, box(e), e, () => e.style.visibility = ''); else e.style.visibility = '';
}
function shut(id) { const e = wid(id); if (!e) return; const done = () => slide(all, () => { e.remove(); for (const s of 'lr') cols[s] = cols[s].filter(i => i !== id); drawChips(); }); if (calm.matches) done(); else e.animate([{ opacity: 1, scale: 1 }, { opacity: 0, scale: .96 }], { duration: 160, fill: 'forwards' }).onfinish = done; }
desk.addEventListener('click', e => {
  const w = e.target.closest('.wid'), c = e.target.closest('.chip');
  if (w) { if (e.target.closest('[data-shut]')) shut(w.dataset.w); else if (e.target.closest('header')) fold(w.dataset.w); }
  else if (c && 'add' in c.dataset) openPop(c, p => { p.innerHTML = closed().map(i => `<button class="row" data-new="${i}">${i === 'player' ? ic('tune') + L('Player', 'Плеер') : W[i].chip()[0] + L(...W[i].n)}</button>`).join(''); $$('.row', p).forEach(b => b.onclick = () => { closePop(); b.dataset.new === 'player' ? setPlayer('open') : (folded.push(b.dataset.new), drawChips(), unfold(b.dataset.new)); }); });
  else if (c) c.dataset.w === 'player' ? setPlayer('open') : unfold(c.dataset.w);
});
drag(desk, '.wid', (x, y, el) => {
  const w = wings[x < innerWidth / 2 ? 'l' : 'r'], o = $$('.wid:not(.ghost)', w).find(n => n !== el && y < n.getBoundingClientRect().bottom - n.offsetHeight / 2);
  if (el.parentNode !== w || o) return [w, o || null];
  const last = $$('.wid:not(.ghost)', w).at(-1); return last === el ? null : [w, null];
}, () => { for (const s of 'lr') { cols[s] = $$('.wid:not(.ghost)', wings[s]).map(e => e.dataset.w); cols[s].forEach(i => W[i].side = s); while (cols[s].length > 1 && full(wings[s])) fold(cols[s].at(-1)); } });

/* ---------- the big player above the menu ---------- */
function drawPlayer() {
  const t = Music.tracks[Music.i], b = (a, i, n) => `<button type="button" data-p="${a}" aria-label="${n}" title="${n}">${ic(i)}</button>`;
  bigp.setAttribute('aria-label', L('Player', 'Плеер'));
  bigp.innerHTML = `<div class="art">${cover(Music.i)}</div><div class="who"><b>${t.title}</b><small>${t.by}</small></div><div class="ctl">${b('-1', 'prev', L('Previous', 'Назад'))}${b('0', Music.on ? 'pause' : 'play', Music.on ? L('Pause', 'Пауза') : L('Play', 'Играть'))}${b('1', 'next', L('Next', 'Дальше'))}</div><div class="end">${b('fold', 'down', L('Fold', 'Свернуть'))}${b('shut', 'close', L('Close', 'Закрыть'))}</div><div class="len num"><span></span><div class="way${Music.on ? ' go' : ''}"><i></i><u></u><s></s></div><span>${mmss(Music.length())}</span></div>`; way();
  const c = chip('player'); if (c) c.innerHTML = cover(Music.i);
}
function way() { const k = Music.pos() / Music.length(), w = $('.way', bigp); if (!w) return; w.style.setProperty('--k', (k * 100).toFixed(2) + '%'); const t = mmss(Music.pos()), s = $('.len span', bigp); if (s.textContent !== t) s.textContent = t; }
function setPlayer(v) {
  if (v === player) return; const a = player === 'open' ? box(bigp) : null, src = bigp.cloneNode(true), c0 = chip('player'), from = c0 && box(c0), c1 = c0 && c0.cloneNode(true); src.removeAttribute('id');
  const y0 = chips.getBoundingClientRect().top; player = v; D.classList.toggle('noplay', v !== 'open'); D.classList.add('still'); drawChips(); document.dispatchEvent(new Event('desk')); // sizes are read at once, without the glide
  const c = chip('player'), to = v === 'chip' && c ? box(c) : v === 'open' ? box(bigp) : null, dy = y0 - chips.getBoundingClientRect().top; D.offsetWidth; D.classList.remove('still');
  if (dy && !calm.matches) chips.animate([{ transform: `translateY(${dy}px)` }, { transform: 'none' }], { duration: 280, easing: 'cubic-bezier(.3, .7, .2, 1)' });
  if (v === 'chip' && c) { c.style.visibility = 'hidden'; fly(a, src, to, c, () => { const n = chip('player'); if (n) n.style.visibility = ''; }); }
  else if (v === 'open' && from) { bigp.style.transition = 'none'; bigp.style.visibility = 'hidden'; fly(from, c1, to, bigp, () => { bigp.style.visibility = ''; requestAnimationFrame(() => bigp.style.transition = ''); }); }
}
bigp.addEventListener('click', e => {
  const b = e.target.closest('[data-p]'), w = e.target.closest('.way');
  if (w) { const r = w.getBoundingClientRect(); Music.seek((e.clientX - r.left) / r.width); return; }
  if (!b) return; const p = b.dataset.p; if (p === 'fold') setPlayer('chip'); else if (p === 'shut') setPlayer('shut'); else +p ? Music.go(+p) : Music.toggle();
});
Music.listen(() => { drawPlayer(); show('vol'); chipText(); });
requestAnimationFrame(function go() { requestAnimationFrame(go); if (!document.hidden && Music.on && bigp.offsetWidth) way(); });
setInterval(() => { // live numbers
  if (document.hidden) return;
  const t = S.timer, e = $('[data-live=clock]'); if (e) e.innerHTML = clock();
  if (t) $$('.ring').forEach(r => { r.classList.toggle('done', !!t.done); if (t.run) { const n = ring(); if (r._h !== n) { r._h = n; r.innerHTML = n; if (t.done && !r._d) { r._d = 1; timerBody(r.parentNode); } } } });
  chipText();
}, 250);
setInterval(() => {
  if (document.hidden) return; const push = (k, v) => { hist[k].push(v); hist[k].shift(); };
  push('cpu', S.cpu); push('ram', S.ram); push('gpu', Math.max(.05, Math.min(.8, hist.gpu.at(-1) + (Math.random() - .5) * .12))); push('net', S.down);
  if (wid('monitor')) drawWid('monitor'); const n = $('[data-live=net]'); if (n) n.innerHTML = speed();
}, 1600);
new MutationObserver(drawDesk).observe(D, { attributeFilter: ['lang'] });
drawDesk();
Object.assign(Demo, { desk: { fold, unfold, shut, wid, chip, setPlayer, runTimer, setSl, wide, net, snap: () => JSON.stringify([cols, folded, player, Object.fromEntries(Object.keys(W).map(i => [i, W[i].side])), V, out]), back: s => { const [c, f, p, sd, v, o] = JSON.parse(s); cols.l = c.l; cols.r = c.r; folded.splice(0, 99, ...f); for (const i in sd) W[i].side = sd[i]; Object.assign(V, v); out = o; if (p !== player) { player = p; D.classList.toggle('noplay', p !== 'open'); document.dispatchEvent(new Event('desk')); } Object.keys(v).forEach(show); drawDesk(); } } });
})();
