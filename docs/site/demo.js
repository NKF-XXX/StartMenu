(function () {
'use strict';
const D = document.documentElement, $ = (s, r) => (r || document).querySelector(s), $$ = (s, r) => [...(r || document).querySelectorAll(s)];
const ru = () => D.lang === 'ru', L = (en, r) => ru() ? r : en;
const loc = () => ru() ? 'ru-RU' : 'en-GB';
const esc = s => String(s).replace(/[&<>"']/g, c => '&#' + c.charCodeAt(0) + ';');
const keep = (k, v) => { try { localStorage.setItem(k, v); } catch (e) {} };
const tell = s => { $('#live').textContent = ''; setTimeout(() => $('#live').textContent = s, 30); };

/* ---------- icons ---------- */
const I = {
  start: '<path d="M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM13 13h7v7h-7z" fill="currentColor" stroke="none"/>',
  grid: '<path d="M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h6v6h-6z"/>', rows: '<path d="M4 6h3M4 12h3M4 18h3M11 6h9M11 12h9M11 18h9"/>',
  clip: '<path d="M8 5H6v15h12V5h-2M9 3h6v4H9zM9 12h6M9 16h4"/>', find: '<circle cx="11" cy="11" r="6"/><path d="m16 16 4 4"/>',
  say: '<path d="M4 5h16v11H11l-5 4v-4H4z"/>', moon: '<path d="M19 14.5A8 8 0 0 1 9.500 5 8 8 0 1 0 19 14.500z"/>',
  sun: '<circle cx="12" cy="12" r="4"/><path d="M12 3v2M12 19v2M3 12h2M19 12h2M5.600 5.600 7 7M17 17l1.400 1.400M5.600 18.400 7 17M17 7l1.400-1.400"/>',
  power: '<path d="M12 4v8M7.500 6.500a7 7 0 1 0 9 0"/>', vol: '<path d="M4 10v4h3l5 4V6L7 10zM15.500 9.500a4 4 0 0 1 0 5M18 7a8 8 0 0 1 0 10"/>',
  mute: '<path d="M4 10v4h3l5 4V6L7 10zM16 10l4 4M20 10l-4 4"/>', play: '<path d="M8 5.500v13l10.500-6.500z" fill="currentColor"/>',
  pause: '<path d="M8 6v12M16 6v12" stroke-width="3"/>', next: '<path d="M6 6v12l9-6zM18 6v12"/>', prev: '<path d="M18 6v12l-9-6zM6 6v12"/>',
  globe: '<circle cx="12" cy="12" r="8"/><path d="M4 12h16M12 4c5 5 5 11 0 16M12 4c-5 5-5 11 0 16"/>', mail: '<path d="M4 6h16v12H4zM4 7l8 6 8-6"/>',
  cal: '<path d="M5 6h14v14H5zM5 10h14M9 3v4M15 3v4"/>', note: '<path d="M6 4h12v16H6zM9 9h6M9 13h6"/>', dir: '<path d="M3 7h6l2 2h10v10H3z"/>',
  pen: '<path d="m5 19 1-5L16 4l4 4L10 18zM14 6l4 4"/>', photo: '<path d="M4 5h16v14H4zM5 17l5-5 4 4 2-2 4 4"/><circle cx="15" cy="9" r="1.200"/>',
  code: '<path d="m9 7-5 5 5 5M15 7l5 5-5 5"/>', tune: '<path d="M9 18V6l10-2v12"/><circle cx="6.500" cy="18" r="2.500"/><circle cx="16.500" cy="16" r="2.500"/>',
  pad: '<path d="M7 8h10c3 0 4 4 4 8 0 2-3 2-4-1H7c-1 3-4 3-4 1 0-4 1-8 4-8zM8 10v4M6 12h4M16 12h.01"/>', chat: '<path d="M4 5h16v11H12l-5 4v-4H4z"/>',
  timer: '<circle cx="12" cy="13" r="7"/><path d="M12 9v4l2.500 2M10 3h4"/>', chip: '<path d="M7 7h10v10H7zM10 4v3M14 4v3M10 17v3M14 17v3M4 10h3M4 14h3M17 10h3M17 14h3"/>',
  net: '<path d="M8 4v14M4.500 14.500 8 18l3.500-3.500M16 20V6M12.500 9.500 16 6l3.500 3.500"/>', shelf: '<path d="M4 14h4l2 3h4l2-3h4v6H4zM12 3v8M9 8.500l3 3 3-3"/>',
  batt: '<path d="M3 8h16v8H3zM21 11v2M6 11v2M9 11v2M12 11v2"/>', gauge: '<path d="M4 17a8 8 0 1 1 16 0M12 17l4-6"/>', bolt: '<path d="m13 3-8 11h6l-1 7 9-12h-6z"/>',
  clock: '<circle cx="12" cy="12" r="8"/><path d="M12 7v5l3 2"/>', set: '<path d="M4 8h9M19 8h1M4 16h1M11 16h9"/><circle cx="16" cy="8" r="2.500"/><circle cx="8" cy="16" r="2.500"/>'
};
$('#icons').innerHTML = Object.entries(I).map(([k, v]) => `<symbol id="i-${k}" viewBox="0 0 24 24">${v}</symbol>`).join('');
const ic = n => `<svg class="i" aria-hidden="true"><use href="#i-${n}"/></svg>`;
const app = (n, k) => `<i class="a" style="--k:${k}">${ic(n)}</i>`;
/* own icons: two of them turn, like a GIF in the program */
const P = {
  planet: ['Planet', 'Планета', '<path fill="#1d2b4f" d="M0 0h24v24H0z"/><path fill="#fff" d="M4 4h1v1H4zM19 6h1v1h-1zM18 19h1v1h-1zM5 18h1v1H5z"/><circle cx="12" cy="12" r="8.500" fill="none" stroke="#fff" stroke-opacity=".3" stroke-width=".7"/>', '<circle cx="12" cy="12" r="5.500" fill="#62b6c8"/><path fill="#2f7f97" d="M6.900 10h10.200a5.500 5.500 0 0 1 .4 2.200H6.500a5.500 5.500 0 0 1 .4-2.200zM8 15.700h8a5.500 5.500 0 0 1-8 0z"/><circle cx="12" cy="3.500" r="2" fill="#f4ecd8"/>'],
  disc: ['Record', 'Пластинка', '<path fill="#e6dfd0" d="M0 0h24v24H0z"/><circle cx="12" cy="12" r="9.500" fill="#22252c"/>', '<path fill="#5a606d" d="M12 12 8.500 3.200a9.500 9.500 0 0 1 5-.6zM12 12l3.500 8.800a9.500 9.500 0 0 1-5 .6z"/><circle cx="12" cy="12" r="6.800" fill="none" stroke="#22252c" stroke-width=".8"/><circle cx="12" cy="12" r="3.600" fill="#3f7fd6"/><path fill="#fff" d="M12 9.200h1.600v1.600H12z"/><circle cx="12" cy="12" r=".8" fill="#22252c"/>'],
  cat: ['Cat', 'Кот', '<path fill="#e9b9c3" d="M0 0h24v24H0z"/><path fill="#3a3d47" d="M5 5l4 2.500h6L19 5v9a7 6.500 0 0 1-14 0z"/><circle cx="9" cy="12.500" r="1.500" fill="#f6e27a"/><circle cx="15" cy="12.500" r="1.500" fill="#f6e27a"/><path fill="#e9b9c3" d="M11 15.500h2l-1 1.200z"/>'],
  peak: ['Mountains', 'Горы', '<path fill="#bcdde8" d="M0 0h24v24H0z"/><circle cx="17.500" cy="6.500" r="2.500" fill="#fff6d8"/><path fill="#6d9aa6" d="m9 7 11 17H-2z"/><path fill="#fff" d="m9 7 3 4.700-1.700-.6L9 12.600l-1.300-1.500-1.700.6z"/><path fill="#2f6b57" d="m17 13 9 11H8z"/>']
};
const own = { browser: 'planet' };
const pict = n => `<i class="a pic">${P[n].slice(2).map((s, i) => `<svg viewBox="0 0 24 24" aria-hidden="true"${i ? ` class="turn ${n}"` : ''}>${s}</svg>`).join('')}</i>`;
const icon = k => own[k] ? pict(own[k]) : app(A[k][2], A[k][3]);

/* ---------- popup ---------- */
const pop = $('#pop'); let popFor = null, popDraw = null;
function closePop(focus) { if (pop.hidden) return; pop.hidden = true; const f = popFor; popFor = popDraw = null; if (f) { f.setAttribute('aria-expanded', 'false'); if (focus) f.focus(); } }
function place(x, top) {
  const r = pop.getBoundingClientRect();
  pop.style.left = Math.max(8, Math.min(D.clientWidth - r.width - 8, x - r.width / 2)) + 'px';
  pop.style.top = Math.max(8, top - r.height) + 'px';
}
function openPop(from, draw) {
  if (popFor === from) return closePop(true);
  closePop(); popFor = from; popDraw = draw; pop.hidden = false; pop.innerHTML = ''; draw(pop);
  const r = from.getBoundingClientRect(); place(r.left + r.width / 2, r.top - 12); from.setAttribute('aria-expanded', 'true');
}
function menuAt(x, y, items) {
  closePop(); pop.hidden = false; pop.innerHTML = items.map((m, i) => `<button class="row" data-n="${i}">${m[2] || ''}${esc(m[0])}</button>`).join('');
  place(x, y - 4); if (y < 200) pop.style.top = y + 6 + 'px';
  $$('.row', pop).forEach(b => b.onclick = () => { closePop(); items[b.dataset.n][1](); });
  $('.row', pop).focus({ preventScroll: true });
}
addEventListener('pointerdown', e => { if (!pop.contains(e.target) && !(popFor && popFor.contains(e.target))) closePop(); }, true);
addEventListener('keydown', e => { if (e.key === 'Escape' && !pop.hidden) { closePop(true); e.stopPropagation(); } });

/* ---------- dragging, shared by tiles and islands ---------- */
let justDragged = false;
function drag(root, item, find, done) {
  root.addEventListener('dragstart', e => e.preventDefault());
  root.addEventListener('click', e => { if (justDragged) { e.preventDefault(); e.stopPropagation(); } }, true);
  root.addEventListener('pointerdown', e => {
    const el = e.target.closest(item);
    if (!el || e.button || e.target.closest('input')) return;
    const x0 = e.clientX, y0 = e.clientY, touch = e.pointerType === 'touch', home = [el.parentNode, el.nextSibling];
    let ghost = null, dx, dy, lx = x0, ly = y0, armed = !touch, hold;
    if (touch) hold = setTimeout(() => { armed = true; begin(); }, 350);
    function begin() {
      const r = el.getBoundingClientRect(); closePop();
      ghost = el.cloneNode(true); ghost.classList.add('ghost'); ghost.removeAttribute('id');
      Object.assign(ghost.style, { width: r.width + 'px', height: r.height + 'px', left: r.left + 'px', top: r.top + 'px' });
      root.append(ghost); dx = x0 - r.left; dy = y0 - r.top; el.classList.add('ph');
      // backdrop-filter makes its box the frame for fixed children: measure and correct
      const g = ghost.getBoundingClientRect(); dx += g.left - r.left; dy += g.top - r.top;
    }
    function move(ev) {
      if (!ghost) {
        if (Math.hypot(ev.clientX - x0, ev.clientY - y0) < 6) return;
        if (!armed) return end();
        begin();
      }
      ghost.style.left = ev.clientX - dx + 'px'; ghost.style.top = ev.clientY - dy + 'px';
      if (Math.hypot(ev.clientX - lx, ev.clientY - ly) < 7) return;
      lx = ev.clientX; ly = ev.clientY;
      const to = find(ev.clientX, ev.clientY, el);
      if (!to || (to[1] === el) || (to[0] === el.parentNode && to[1] === el.nextElementSibling)) return;
      const all = $$(item, root).filter(n => n !== ghost), was = new Map(all.map(n => [n, n.getBoundingClientRect()]));
      to[0].insertBefore(el, to[1]);
      all.forEach(n => { const a = was.get(n), b = n.getBoundingClientRect(); if (a.left !== b.left || a.top !== b.top) n.animate([{ transform: `translate(${a.left - b.left}px,${a.top - b.top}px)` }, { transform: 'none' }], { duration: matchMedia('(prefers-reduced-motion: reduce)').matches ? 0 : 160, easing: 'ease-out' }); });
    }
    const block = ev => { if (ghost) ev.preventDefault(); };
    const key = ev => { if (ev.key === 'Escape' && ghost) { home[0].insertBefore(el, home[1]); end(); } };
    function end() {
      clearTimeout(hold);
      removeEventListener('pointermove', move); removeEventListener('pointerup', end); removeEventListener('pointercancel', end);
      removeEventListener('keydown', key); root.removeEventListener('touchmove', block);
      if (ghost) { ghost.remove(); el.classList.remove('ph'); justDragged = true; setTimeout(() => justDragged = false, 0); done && done(); }
    }
    addEventListener('pointermove', move); addEventListener('pointerup', end); addEventListener('pointercancel', end);
    addEventListener('keydown', key); root.addEventListener('touchmove', block, { passive: false });
  });
}

/* ---------- menu ---------- */
const A = {
  browser: ['Browser', 'Браузер', 'globe', '#2f74e0'], mail: ['Mail', 'Почта', 'mail', '#0b8fce'], cal: ['Calendar', 'Календарь', 'cal', '#d8453f'],
  notes: ['Notes', 'Заметки', 'note', '#c98207'], files: ['Files', 'Файлы', 'dir', '#b18a06'], design: ['Design', 'Дизайн', 'pen', '#d23c86'],
  photo: ['Photos', 'Фото', 'photo', '#0e9468'], video: ['Video', 'Видео', 'play', '#dc6312'], code: ['Code', 'Код', 'code', '#7a4fdc'],
  music: ['Music', 'Музыка', 'tune', '#1a9e4c'], games: ['Games', 'Игры', 'pad', '#5558d8'], chat: ['Chat', 'Чат', 'chat', '#0590ab'],
  calc: ['Calculator', 'Калькулятор', 'grid', '#0590ab'], radio: ['Radio', 'Радио', 'vol', '#dc6312'],
  wiki: ['Encyclopedia', 'Энциклопедия', 'globe', '#5d6b80'], docs: ['Documentation', 'Документация', 'note', '#2a62c9'], news: ['News', 'Новости', 'rows', '#b93434']
};
const nm = k => A[k][ru() ? 1 : 0];
const layers = [
  [[{ id: 'work', w: 8, n: ['Work', 'Работа'], t: [['browser', 4], ['mail', 2], ['cal', 2], ['notes', 2], ['files', 2], ['calc', 1], ['music', 1], ['photo', 1], ['code', 1]] }],
   [{ id: 'make', w: 8, n: ['Creative', 'Творчество'], t: [['design', 4], ['photo', 2], ['video', 2], ['code', 2], ['music', 2]] }],
   [{ id: 'play', w: 6, n: ['Games', 'Игры'], t: [['games', 2], ['chat', 2], ['radio', 2]] }, { id: 'links', list: 1, n: ['Links', 'Ссылки'], t: [['wiki'], ['docs'], ['news']] }]],
  [[{ id: 'play', w: 8, n: ['Evening', 'Вечер'], t: [['games', 8], ['video', 4], ['music', 2], ['chat', 2]] }], [{ id: 'links', w: 8, n: ['Reading', 'Почитать'], t: [['news', 4], ['wiki', 4], ['docs', 2]] }]]
];
let layer = 0, view = 'tiles', query = '', sel = 0;
const menu = $('#menu'), slot = $('#slot');
function tile(k, s) { return `<button class="t" data-k="${k}" data-s="${s}" style="--k:${A[k][3]}" aria-label="${esc(nm(k))}">${icon(k)}<span>${esc(nm(k))}</span></button>`; }
function line(k, extra) { return `<button class="row" data-k="${k}">${icon(k)}${esc(nm(k))}${extra ? `<small>${extra}</small>` : ''}</button>`; }
function drawMenu() {
  const b = (v, i, en, r) => `<button data-view="${v}" aria-pressed="${view === v}" title="${L(en, r)}" aria-label="${L(en, r)}">${ic(i)}</button>`;
  menu.setAttribute('aria-label', L('Start menu', 'Меню «Пуск»'));
  menu.innerHTML = `<div class="side">${b('tiles', 'grid', 'Tiles', 'Плитки')}${b('all', 'rows', 'All apps', 'Все программы')}${b('clip', 'clip', 'Clipboard', 'Буфер обмена')}<span class="gap"></span>
    <button data-do="sound" title="${L('Sound', 'Звук')}" aria-label="${L('Sound', 'Звук')}">${ic('vol')}</button><button data-do="theme" title="${L('Theme', 'Тема')}" aria-label="${L('Theme', 'Тема')}">${ic(D.dataset.theme === 'dark' ? 'moon' : 'sun')}</button><button data-do="power" title="${L('Power', 'Питание')}" aria-label="${L('Power', 'Питание')}">${ic('power')}</button></div>
  <div class="body"><div class="top"><label class="find">${ic('find')}<input type="text" id="q" autocomplete="off" spellcheck="false" placeholder="${innerWidth > 760 ? L('Search apps, or type 12*7', 'Найти программу или 12*7') : L('Search', 'Поиск')}" aria-label="${L('Search', 'Поиск')}"></label>
    <div class="lay" role="tablist">${[L('Main', 'Основное'), L('Evening', 'Вечер')].map((n, i) => `<button role="tab" data-layer="${i}" aria-selected="${layer === i}">${n}</button>`).join('')}</div>
    <button class="all" data-view="all">${L('All apps', 'Все программы')}</button></div>
    <div class="groups" id="groups"></div><div class="stat"><span id="hint"></span><span>${L('demo', 'демонстрация')}</span></div></div>`;
  $('#q').value = query; drawGroups(); hint();
}
function drawGroups() {
  const box = $('#groups');
  if (query) {
    const hits = search(query); sel = Math.min(sel, Math.max(0, hits.length - 1));
    box.innerHTML = `<div class="list found">${hits.map((h, i) => h.replace('class="row"', `class="row${i === sel ? ' sel' : ''}"`)).join('') || `<p>${L('Nothing found. Try “music” or 12*7.', 'Ничего не нашлось. Попробуйте «музыка» или 12*7.')}</p>`}</div>`;
  } else if (view === 'all') {
    box.innerHTML = `<div class="list found" style="grid-template-columns:repeat(auto-fill,minmax(210px,1fr))">${Object.keys(A).sort((a, b) => nm(a).localeCompare(nm(b))).map(k => line(k)).join('')}</div>`;
  } else if (view === 'clip') {
    box.innerHTML = `<div class="list found">${[L('Meeting at 15:00, new layout', 'Встреча в 15:00, новый макет'), 'https://example.com/start-menu', '#4C8DFF', L('Invoice no. 204', 'Счёт № 204')].map(s => `<button class="row" data-copy="${esc(s)}">${ic('clip')}${esc(s)}<small>${L('copy', 'скопировать')}</small></button>`).join('')}</div>`;
  } else {
    let n = 0;
    box.innerHTML = layers[layer].map(c => `<div class="col">${c.map(g => `<section class="g" data-g="${g.id}"><h3><i>${String(++n).padStart(2, '0')}</i>${g.n[ru() ? 1 : 0]}<i>${String(g.t.length).padStart(2, '0')}</i></h3>${g.list ? `<div class="list">${g.t.map(t => line(t[0])).join('')}</div>` : `<div class="tiles" style="--w:${g.w}">${g.t.map(t => tile(...t)).join('')}</div>`}</section>`).join('')}</div>`).join('');
    $$('.tiles', box).forEach((el, i) => el._g = layers[layer].flat().filter(g => !g.list)[i]);
  }
}
const swapEn = "qwertyuiop[]asdfghjkl;'zxcvbnm,.", swapRu = 'йцукенгшщзхъфывапролджэячсмитьбю';
const flip = s => [...s].map(c => { let i = swapEn.indexOf(c); if (i >= 0) return swapRu[i]; i = swapRu.indexOf(c); return i >= 0 ? swapEn[i] : c; }).join('');
function sum(s) { // small arithmetic parser: + - * / and brackets
  const t = s.replace(/,/g, '.').replace(/[×x]/g, '*').match(/\d+(?:\.\d+)?|[-+*/()]/g);
  if (!t || !/\d\s*[-+*/×x]/.test(s) || !/^[\d\s.,+\-*/×x()]+$/.test(s)) return null;
  let i = 0;
  const atom = () => { if (t[i] === '-') { i++; return -atom(); } if (t[i] === '(') { i++; const v = add(); if (t[i++] !== ')') throw 0; return v; } const v = parseFloat(t[i++]); if (isNaN(v)) throw 0; return v; };
  const mul = () => { let v = atom(); while (t[i] === '*' || t[i] === '/') v = t[i++] === '*' ? v * atom() : v / atom(); return v; };
  const add = () => { let v = mul(); while (t[i] === '+' || t[i] === '-') v = t[i++] === '+' ? v + mul() : v - mul(); return v; };
  try { const v = add(); return i === t.length && isFinite(v) ? v : null; } catch (e) { return null; }
}
function search(q) {
  const s = q.trim().toLowerCase(), f = flip(s), out = [], v = sum(s);
  if (v !== null) { const r = String(+v.toFixed(8)).replace('.', L('.', ',')); out.push(`<button class="row" data-copy="${r}">${ic('set')}${esc(q.trim())} = <b>${r}</b><small>${L('copy', 'скопировать')}</small></button>`); }
  Object.keys(A).filter(k => [A[k][0], A[k][1]].some(n => { n = n.toLowerCase(); return n.includes(s) || n.includes(f); })).forEach(k => out.push(line(k, L('app', 'программа'))));
  return out;
}
function hint(s) { const h = $('#hint'); if (h) h.textContent = s || matchMedia('(pointer: coarse)').matches ? L('Drag the tiles.', 'Плитки можно двигать.') : L('Drag tiles. Right-click changes the size and icon.', 'Плитки можно двигать. Правый щелчок меняет размер и значок.'); }
function launch(k) {
  if (k === 'music') { Music.toggle(); return; }
  const s = L(`In the program this opens “${nm(k)}”.`, `В программе здесь откроется «${nm(k)}».`); hint(s); tell(s);
}
menu.addEventListener('click', e => {
  const b = e.target.closest('button'); if (!b) return;
  const d = b.dataset;
  if (d.view) { view = d.view; query = ''; drawMenu(); }
  else if (d.layer) { layer = +d.layer; view = 'tiles'; query = ''; drawMenu(); }
  else if (d.copy) navigator.clipboard && navigator.clipboard.writeText(d.copy).then(() => { hint(L('Copied', 'Скопировано')); tell(L('Copied', 'Скопировано')); }, () => {});
  else if (d.k) launch(d.k);
  else if (d.do === 'theme') setTheme();
  else if (d.do === 'sound') openPop(b, volPop);
  else if (d.do === 'power') hint(L('Sleep, restart and shut down live here.', 'Здесь сон, перезагрузка и выключение.'));
});
menu.addEventListener('input', e => { if (e.target.id === 'q') { query = e.target.value; sel = 0; drawGroups(); } });
menu.addEventListener('keydown', e => {
  if (e.target.id !== 'q') return;
  const rows = $$('#groups .row');
  if (query && (e.key === 'ArrowDown' || e.key === 'ArrowUp')) { e.preventDefault(); sel = Math.max(0, Math.min(rows.length - 1, sel + (e.key === 'ArrowDown' ? 1 : -1))); rows.forEach((r, i) => r.classList.toggle('sel', i === sel)); }
  else if (query && e.key === 'Enter' && rows[sel]) rows[sel].click();
  else if (e.key === 'Escape' && query) { query = e.target.value = ''; drawGroups(); e.stopPropagation(); }
});
menu.addEventListener('pointerover', e => { const t = e.target.closest('[data-k]'); if (t && !justDragged) hint(nm(t.dataset.k)); });
menu.addEventListener('pointerleave', () => hint());
function sizeMenu(t, x, y) {
  menuAt(x, y, [[1, 'Small', 'Маленькая'], [2, 'Medium', 'Средняя'], [4, 'Wide', 'Широкая'], [8, 'Large', 'Большая']].map(s => [L(s[1], s[2]), () => { t.dataset.s = s[0]; saveTiles(); }]).concat(iconItem(t.dataset.k, x, y)));
}
/* one icon for the menu and the bar, as in the program */
function setIcon(k, p) {
  if (p) own[k] = p; else delete own[k];
  $$(`[data-k=${k}]`).forEach(b => { const a = $('.a', b), n = document.createElement('div'); n.innerHTML = icon(k); a && a.replaceWith(n.firstChild); });
  if (k === 'browser') drawMine();
  tell(L('The icon has changed', 'Значок сменился'));
}
const iconItem = (k, x, y) => [[L('Change icon…', 'Сменить значок…'), () => menuAt(x, y, Object.keys(P).map(p => [P[p][ru() ? 1 : 0], () => setIcon(k, p), pict(p)]).concat(own[k] ? [[L('Restore the usual icon', 'Вернуть обычный значок'), () => setIcon(k)]] : []))]];
function drawMine() {
  const c = own.browser;
  $('#mineold').innerHTML = app(A.browser[2], A.browser[3]); $('#minenew').innerHTML = icon('browser');
  $('#mine').innerHTML = Object.keys(P).map(p => `<button type="button" data-p="${p}" aria-pressed="${c === p}" aria-label="${P[p][ru() ? 1 : 0]}" title="${P[p][ru() ? 1 : 0]}">${pict(p)}</button>`).join('') + `<button type="button" class="btn" data-p="" ${c ? '' : 'disabled'}>${L('Restore the usual icon', 'Вернуть обычный значок')}</button>`;
}
$('#mine').onclick = e => { const b = e.target.closest('[data-p]'); if (!b) return; const p = b.dataset.p; setIcon('browser', p); ($(`#mine [data-p="${p}"]:not(:disabled)`) || $('#mine button')).focus({ preventScroll: true }); };
menu.addEventListener('contextmenu', e => { const t = e.target.closest('.t'); if (!t) return; e.preventDefault(); const r = t.getBoundingClientRect(); sizeMenu(t, e.clientX || r.left + r.width / 2, e.clientY || r.top); });
function saveTiles() { $$('.tiles', menu).forEach(b => b._g.t = $$('.t', b).map(t => [t.dataset.k, +t.dataset.s])); $$('.g h3 i:last-child', menu).forEach(i => i.textContent = String($$('[data-k]', i.closest('.g')).length).padStart(2, '0')); }
drag(menu, '.t', (x, y, el) => {
  const under = document.elementFromPoint(x, y), t = under && under.closest('.t');
  if (t && t !== el) { const r = t.getBoundingClientRect(); return [t.parentNode, x > r.left + r.width / 2 ? t.nextElementSibling : t]; }
  const g = under && under.closest('.g'), box = g && $('.tiles', g);
  return box && !t && box !== el.parentNode ? [box, null] : null;
}, saveTiles);

/* Start button: the same menu opens in place, or above the bar once the first screen is gone */
const atTop = () => slot.getBoundingClientRect().bottom > 160;
function startKey(btn) {
  const floating = menu.classList.contains('float');
  if (floating) return dock();
  if (atTop()) menu.classList.toggle('off');
  else { menu.classList.remove('off'); menu.classList.add('float'); document.body.append(menu); }
  const open = !menu.classList.contains('off'); btn.setAttribute('aria-expanded', open);
  if (open) $('#q').focus({ preventScroll: true });
}
function dock() { if (!menu.classList.contains('float')) return; menu.classList.remove('float'); slot.append(menu); $$('[data-act=start]').forEach(b => b.setAttribute('aria-expanded', atTop())); }
addEventListener('pointerdown', e => { if (menu.classList.contains('float') && !menu.contains(e.target) && !e.target.closest('[data-act=start]') && !pop.contains(e.target)) dock(); });
addEventListener('keydown', e => { if (e.key === 'Escape') dock(); });

/* ---------- look ---------- */
const skins = [['studio', 'Studio', 'Studio', 70, 'Strict, with thin lines. The most polished one.', 'Строгий, с тонкими линиями. Самый проработанный.'], ['classic', 'Classic', 'Классический', 72, 'Plain tiles in quiet groups.', 'Простые плитки в спокойных группах.'], ['bento', 'Bento', 'Bento', 80, 'Rounded blocks in colour.', 'Скруглённые цветные блоки.'], ['fluent', 'Fluent', 'Fluent', 62, 'Light, close to Windows 11 itself.', 'Лёгкий, ближе к самой Windows 11.'], ['glass', 'Glass', 'Стекло', 14, 'Almost clear, with a bright rim.', 'Почти прозрачный, со светлой кромкой.']];
function segs(box, list, get, set) {
  box.innerHTML = list.map(s => `<button type="button" role="radio" aria-checked="${s[0] === get()}" tabindex="${s[0] === get() ? 0 : -1}" data-v="${s[0]}">${box.id === 'skins' ? `<i class="mini" data-mini="${s[0]}" aria-hidden="true"><b><s></s><u></u>${[["#2f6fde", "#0a93d1", "#d5434a"], ["#d13c8c", "#0e9f6e", "#e0670f"]].map(g => `<em>${g.map(k => `<q style="--k:${k}"></q>`).join("")}</em>`).join("")}</b></i>` : ''}${L(s[1], s[2])}</button>`).join('');
  box.onclick = e => { const b = e.target.closest('button'); if (b) { set(b.dataset.v); segs(box, list, get, set); } };
  box.onkeydown = e => {
    const d = { ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1 }[e.key]; if (!d) return; e.preventDefault();
    set(list[(list.findIndex(s => s[0] === get()) + d + list.length) % list.length][0]); segs(box, list, get, set); $('[aria-checked=true]', box).focus();
  };
}
const op = $('#op');
function setOp(v) { op.value = v; D.style.setProperty('--op', v / 100); $('#opv').textContent = v + ' %'; }
function skinNote() {
  const n = $('#skinnote'), s = D.dataset.skin;
  const d = skins.find(k => k[0] === s);
  n.innerHTML = L(d[4], d[5]) + (s === 'studio' ? '' : ' ' + L('May have rough edges.', 'Возможны огрехи.') + ` <button class="link" type="button" data-feedback>${L('Report', 'Сообщить')}</button>`);
}
function setSkin(v) { D.dataset.skin = v; setOp(skins.find(s => s[0] === v)[3]); skinNote(); }
op.oninput = () => { setOp(op.value); if (thinned) { thinned = false; blurSay(); } };
/* blur is only seen through a clear background, so the switch makes room for it */
let thinned = false;
function blurSay() { $('#blursay').textContent = thinned ? L('Made the background clearer so you can see it', 'Фон сделали прозрачнее, чтобы было видно') : L('Wallpaper under the menu turns to frosted glass', 'Обои под меню как за матовым стеклом'); }
$('#blur').onchange = e => {
  D.style.setProperty('--blur', e.target.checked ? '22px' : '0px'); if (+op.value <= 45) return;
  thinned = true; blurSay(); const from = +op.value, t0 = performance.now(), calm = matchMedia('(prefers-reduced-motion: reduce)').matches;
  (function go(t) { const k = calm ? 1 : Math.min(1, Math.max(0, (t - t0) / 350)); setOp(Math.round(from + (35 - from) * k)); if (k < 1) requestAnimationFrame(go); })(t0);
};
$('#names').onchange = e => D.classList.toggle('nonames', !e.target.checked);
function setTheme() { D.dataset.theme = D.dataset.theme === 'dark' ? 'light' : 'dark'; keep('theme', D.dataset.theme); drawMenu(); paint('theme'); }

/* ---------- islands ---------- */
const act = (a, html, label, more) => `<button type="button" data-act="${a}" ${label ? `aria-label="${esc(label)}" title="${esc(label)}"` : ''} ${more || ''}>${html}</button>`;
const mmss = s => { s = Math.max(0, Math.round(s)); return Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0'); };
const cover = i => { const t = Music.tracks[i]; return `<svg class="cover" viewBox="0 0 40 40" aria-hidden="true"><path fill="${t.c[0]}" d="M0 0h40v40H0z"/>${i === 0 ? `<path d="M0 26C10 12 20 34 40 14v26H0z" fill="${t.c[1]}"/>` : i === 1 ? `<circle cx="20" cy="22" r="10" fill="${t.c[1]}"/><path d="M0 24h40v16H0z" fill="${t.c[0]}" opacity=".7"/>` : `<path d="M0 30 14 10l9 13 6-7 11 14v10H0z" fill="${t.c[1]}"/>`}</svg>`; };
const S = { timer: null, notes: [[0, 'Send the estimate', 'Отправить смету'], [0, 'Buy coffee', 'Купить кофе'], [1, 'Call the studio', 'Позвонить в студию']], shelf: [], own: 0, cpu: .32, ram: .54, down: 4.2, up: .6, batt: null, zone: 0 };
const zones = [['America/New_York', 'New York', 'Нью-Йорк'], ['Asia/Tokyo', 'Tokyo', 'Токио'], ['Europe/Lisbon', 'Lisbon', 'Лиссабон'], ['Australia/Sydney', 'Sydney', 'Сидней']];
const hm = z => new Date().toLocaleTimeString(loc(), { hour: '2-digit', minute: '2-digit', timeZone: z });
const example = () => L('example numbers', 'числа для примера');
const isles = {
  start: { fixed: 1, html: () => act('start', ic('start'), L('Start', 'Пуск'), `aria-expanded="${!menu.classList.contains('off')}"`) },
  nav: { fixed: 1, cls: 'nav', html: () => [['inside', 'Features', 'Что умеет'], ['panel', 'Taskbar', 'Панель'], ['fit', 'Is it for you?', 'Подойдёт ли'], ['facts', 'Before you install', 'Прежде чем ставить'], ['install', 'How to install', 'Как поставить']].map(n => `<a href="#${n[0]}" draggable="false">${L(n[1], n[2])}</a>`).join('') + `<a class="get" href="https://github.com/NKF-XXX/StartMenu/releases/latest/download/StartMenu-Setup.exe" draggable="false">${L('Download', 'Скачать')}</a>` },
  apps: { fixed: 1, cls: 'apps', html: () => ['browser', 'files'].map(k => act('app', icon(k), nm(k), `data-k="${k}"`)).join('') },
  fb: { fixed: 1, cls: 'fb', html: () => `<button type="button" data-feedback>${ic('say')}${L('Feedback', 'Отзыв')}</button>` },
  get: { fixed: 1, cls: 'getm', html: () => `<a href="https://github.com/NKF-XXX/StartMenu/releases/latest/download/StartMenu-Setup.exe" draggable="false">${L('Download', 'Скачать')}</a>` },
  more: { fixed: 1, cls: 'more', html: () => act('more', ic('rows'), L('Sections', 'Разделы')) },
  lang: { fixed: 1, html: () => act('lang', `<b>${ru() ? 'RU' : 'EN'}</b>`, L('Switch to Russian', 'Switch to English')) },
  theme: { fixed: 1, cls: 'theme', html: () => act('theme', ic(D.dataset.theme === 'dark' ? 'moon' : 'sun'), L('Light or dark', 'Светлая или тёмная тема')) },
  player: { i: 'tune', n: ['Player', 'Плеер'], d: ['Whatever is playing in Windows. Here, three tunes made by the browser.', 'Что сейчас играет в Windows. Здесь — три мелодии, которые сочиняет браузер.'], cls: 'player',
    html: () => { const t = Music.tracks[Music.i]; return act('track', `${cover(Music.i)}<span class="ttl"><b>${t.title}</b><small>${t.by}</small></span>`, '', `aria-label="${esc(t.title)}"`) + `<button type="button" class="play" data-act="play" aria-label="${Music.on ? L('Pause', 'Пауза') : L('Play', 'Играть')}">${ic(Music.on ? 'pause' : 'play')}</button>` + act('next', ic('next'), L('Next', 'Дальше'), 'class="skipb"') + '<span class="line"><i></i></span>'; } },
  clock: { i: 'clock', n: ['Clock and date', 'Часы и дата'], d: ['Your real time. A click opens the calendar.', 'Настоящее время. Щелчок открывает календарь.'],
    html: () => act('cal', `<span class="num"><b>${hm()}</b><small>${new Date().toLocaleDateString(loc(), { day: 'numeric', month: 'short' })}</small></span>`) },
  cities: { i: 'globe', n: ['Cities', 'Города'], d: ['Time in other cities. A click shows the next pair.', 'Время в других городах. Щелчок показывает следующую пару.'],
    html: () => act('zone', [0, 1].map(k => { const z = zones[(S.zone + k) % 4]; return `<span class="num"><b>${hm(z[0])}</b><small>${L(z[1], z[2])}</small></span>`; }).join('')) },
  timer: { i: 'timer', n: ['Timer', 'Таймер'], d: ['It counts for real. A click pauses, the wheel adds minutes.', 'Считает по-настоящему. Щелчок ставит паузу, колесо добавляет минуты.'],
    html: () => { const t = S.timer; return act('timer', ic('timer') + (t ? `<b class="num">${t.done ? L('Done', 'Готово') : mmss(t.left)}</b>` : ''), t ? '' : L('Start a timer', 'Запустить таймер')) + (t ? `<span class="line"><i style="transform:scaleX(${t.left / t.all})"></i></span>` : ''); } },
  sound: { i: 'vol', n: ['Sound', 'Звук'], d: ['Volume of the music here. Try the wheel over it.', 'Громкость музыки на странице. Покрутите над ним колесо.'],
    html: () => act('vol', ic(Music.mute || !Music.vol ? 'mute' : 'vol') + `<span class="num">${Music.mute ? 0 : Math.round(Music.vol * 100)}</span>`, '', `aria-label="${L('Volume', 'Громкость')}"`) },
  notes: { i: 'note', n: ['Notes', 'Заметки'], d: ['A short to-do list, always at hand.', 'Короткий список дел под рукой.'],
    html: () => act('notes', ic('note') + `<b class="num">${S.notes.filter(n => !n[0]).length}</b>`, L('To-do', 'Дела')) },
  shelf: { i: 'shelf', n: ['Shelf', 'Полка'], d: ['Drop a file on it. Here it only shows the name, nothing is uploaded.', 'Бросьте на неё файл. Здесь покажется только имя, файл никуда не уходит.'],
    html: () => act('shelf', ic('shelf') + (S.shelf.length ? `<b class="num">${S.shelf.length}</b>` : ''), L('Shelf', 'Полка')) },
  monitor: { i: 'chip', n: ['Monitor', 'Монитор'], d: ['Processor, memory, graphics, disk. The numbers here are examples.', 'Процессор, память, видеокарта, диск. Здесь числа для примера.'],
    html: () => `<span class="mtr num" title="${example()}">${[['CPU', 'ЦП', S.cpu], ['RAM', 'ОЗУ', S.ram]].map(m => `<span>${L(m[0], m[1])}</span><u><i style="transform:scaleX(${m[2]})"></i></u><span>${Math.round(m[2] * 100)}%</span>`).join('')}</span>` },
  net: { i: 'net', n: ['Internet speed', 'Скорость интернета'], d: ['Down and up, right now. Examples here.', 'Приём и отдача прямо сейчас. Здесь для примера.'],
    html: () => `<span class="num" style="font-size:.75rem" title="${example()}">↓ ${S.down.toFixed(1)} ${L('Mbps', 'Мбит/с')}<br>↑ ${S.up.toFixed(1)} ${L('Mbps', 'Мбит/с')}</span>` },
  battery: { i: 'batt', n: ['Battery', 'Батарея'], d: ['Charge of your laptop, if the browser reports it.', 'Заряд ноутбука, если браузер его сообщает.'],
    html: () => `<span style="display:flex;gap:7px;align-items:center" class="num" title="${S.batt === null ? example() : ''}">${ic('batt')}${S.batt === null ? 80 : S.batt} %</span>` },
  ai: { i: 'gauge', n: ['AI limits', 'Лимиты ИИ'], d: ['How much of your Claude or ChatGPT plan is used. Examples here.', 'Сколько израсходовано из подписки Claude или ChatGPT. Здесь для примера.'],
    html: () => `<span class="mtr num" title="${example()}">${[[L('5 h', '5 ч'), .47], [L('Week', 'Нед.'), .63]].map(m => `<span>${m[0]}</span><u><i style="transform:scaleX(${m[1]})"></i></u><span>${m[1] * 100}%</span>`).join('')}</span>` },
  own: { i: 'bolt', n: ['Your own island', 'Свой островок'], d: ['Does what you write. This one counts clicks.', 'Делает то, что вы напишете. Этот считает нажатия.'],
    html: () => act('own', ic('bolt') + `<b class="num">${S.own}</b>`, L('Click me', 'Нажмите')) }
};
const first = { l: ['player', 'get'], c: ['start', 'apps', 'nav', 'more'], r: ['fb', 'sound', 'lang', 'theme', 'clock'].filter(k => k !== 'sound' || innerWidth > 760) };
const bar = $('#bar'), zoneEl = z => $(`[data-zone=${z}]`, bar), isle = id => $(`.isle[data-id=${id}]`, bar);
function make(id, fresh) { const d = document.createElement('div'); d.className = 'isle ' + (isles[id].cls || '') + (fresh ? ' new' : ''); d.dataset.id = id; d.innerHTML = isles[id].html(); return d; }
function paint(...ids) {
  ids.forEach(id => {
    const el = isle(id); if (!el) return;
    const a = document.activeElement, i = el.contains(a) ? $$('button,a', el).indexOf(a) : -1, open = popFor && el.contains(popFor) ? $$('button', el).indexOf(popFor) : -1;
    const h = isles[id].html(); if (el._h === h) return; el._h = h; el.innerHTML = h;
    if (i >= 0) { const n = $$('button,a', el)[i]; n && n.focus({ preventScroll: true }); }
    if (open >= 0) { popFor = $$('button', el)[open] || null; }
  });
  if (ids.includes('player')) progress();
}
function layBar(map) { bar.setAttribute('aria-label', L('Taskbar', 'Панель')); Object.keys(map).forEach(z => { zoneEl(z).replaceChildren(...map[z].map(id => make(id))); }); fit(); progress(); mark(); }
const now = () => Object.fromEntries(['l', 'c', 'r'].map(z => [z, $$('.isle', zoneEl(z)).map(e => e.dataset.id)]));
function put(id, on) {
  const el = isle(id);
  if (on && !el) { const e = make(id, true), r = zoneEl('r'); r.insertBefore(e, r.firstChild); }
  if (!on && el) { closePop(); el.remove(); if (id === 'player' && Music.on) Music.toggle(); }
  const c = $(`#cat input[value=${id}]`); if (c) c.checked = !!isle(id);
  fit(); progress();
}
drag(bar, '.isle', (x, y, el) => {
  const all = $$('.isle:not(.ghost)', bar).filter(n => n !== el);
  let best = null, dist = 1e9;
  all.forEach(n => { const r = n.getBoundingClientRect(), d = x < r.left ? r.left - x : x > r.right ? x - r.right : 0; if (d < dist) { dist = d; best = n; } });
  if (dist > 70) { const z = zoneEl(x < innerWidth / 3 ? 'l' : x < innerWidth * 2 / 3 ? 'c' : 'r'); const f = $$('.isle:not(.ghost)', z).filter(n => n !== el)[0]; return z === el.parentNode ? null : [z, f && x < f.getBoundingClientRect().left ? f : null]; }
  if (!best) return null;
  const r = best.getBoundingClientRect(); return [best.parentNode, x > r.left + r.width / 2 ? best.nextElementSibling : best];
}, moved);
function moved() { keep('moved', 1); D.classList.remove('hint'); }
function nudge(el, d) {
  const all = $$('.isle', bar), i = all.indexOf(el), to = d < 0 ? el.previousElementSibling : el.nextElementSibling;
  if (to) d < 0 ? to.before(el) : to.after(el);
  else { const z = d < 0 ? el.parentNode.previousElementSibling : el.parentNode.nextElementSibling; if (z) d < 0 ? z.append(el) : z.prepend(el); }
  if (all[i] !== $$('.isle', bar)[i]) { tell(L('Moved', 'Передвинуто')); moved(); }
}
bar.addEventListener('keydown', e => {
  const el = e.target.closest('.isle');
  if (el && e.ctrlKey && (e.key === 'ArrowLeft' || e.key === 'ArrowRight')) { e.preventDefault(); const a = document.activeElement; nudge(el, e.key === 'ArrowLeft' ? -1 : 1); a.focus(); }
});
bar.addEventListener('contextmenu', e => {
  const el = e.target.closest('.isle'); if (!el) return; e.preventDefault(); const r = el.getBoundingClientRect(), id = el.dataset.id;
  const m = [[L('Move left', 'Левее'), () => nudge(el, -1)], [L('Move right', 'Правее'), () => nudge(el, 1)]];
  const ap = e.target.closest('[data-k]'); if (ap) m.unshift(...iconItem(ap.dataset.k, r.left + r.width / 2, r.top - 8));
  if (!isles[id].fixed) m.push([L('Remove from the bar', 'Убрать с панели'), () => put(id, false)]);
  menuAt(r.left + r.width / 2, r.top - 8, m);
});

/* no room: links and the feedback button step aside first, the wheel scrolls the rest */
function fit() { const over = () => bar.scrollWidth > bar.clientWidth + 1; bar.classList.remove('slim', 'tight'); if (over()) bar.classList.add('slim'); if (over()) bar.classList.add('tight'); }
new ResizeObserver(fit).observe(D);

/* popups of the islands */
function volPop(p) {
  p.innerHTML = `<h4>${L('Volume of the music here', 'Громкость музыки на странице')}</h4><input type="range" min="0" max="100" value="${Music.vol * 100}" aria-label="${L('Volume', 'Громкость')}"><button class="row">${ic(Music.mute ? 'vol' : 'mute')}${Music.mute ? L('Unmute', 'Включить звук') : L('Mute', 'Выключить звук')}</button>`;
  $('input', p).oninput = e => Music.setVol(e.target.value / 100); $('.row', p).onclick = () => { Music.setMute(!Music.mute); volPop(p); };
}
function trackPop(p) {
  const t = Music.tracks[Music.i];
  p.innerHTML = `<div class="big">${cover(Music.i)}<div><b>${t.title}</b><br>${t.by}</div></div><input type="range" id="seek" min="0" max="1000" aria-label="${L('Position', 'Место в мелодии')}"><div class="tm num"><span id="tp"></span><span>${mmss(Music.length())}</span></div><div class="ctl"><button data-m="-1" aria-label="${L('Previous', 'Назад')}">${ic('prev')}</button><button data-m="0" aria-label="${L('Play or pause', 'Играть или пауза')}">${ic(Music.on ? 'pause' : 'play')}</button><button data-m="1" aria-label="${L('Next', 'Дальше')}">${ic('next')}</button></div>`;
  $('#seek', p).oninput = e => Music.seek(e.target.value / 1000);
  $$('.ctl button', p).forEach(b => b.onclick = () => +b.dataset.m ? Music.go(+b.dataset.m) : Music.toggle()); progress();
}
function calPop(p) {
  const d = new Date(), y = d.getFullYear(), m = d.getMonth(), n = new Date(y, m + 1, 0).getDate(), sh = (new Date(y, m, 1).getDay() + 6) % 7;
  p.innerHTML = `<h4>${d.toLocaleDateString(loc(), { month: 'long', year: 'numeric' })}</h4><div class="cal num">${(ru() ? 'пн вт ср чт пт сб вс' : 'Mo Tu We Th Fr Sa Su').split(' ').map(s => `<b>${s}</b>`).join('')}${'<i></i>'.repeat(sh)}${Array.from({ length: n }, (_, i) => `<span class="${i + 1 === d.getDate() ? 'now' : ''}">${i + 1}</span>`).join('')}</div>`;
}
function timerPop(p) {
  p.innerHTML = `<h4>${L('Start a timer', 'Запустить таймер')}</h4>` + [1, 5, 25].map(m => `<button class="row" data-m="${m}">${m} ${L('min', 'мин')}</button>`).join('');
  $$('.row', p).forEach(b => b.onclick = () => { S.timer = { left: b.dataset.m * 60, all: b.dataset.m * 60, run: true, at: performance.now() }; closePop(); paint('timer'); });
}
function notesPop(p) {
  p.innerHTML = `<h4>${L('To-do', 'Дела')}</h4>` + S.notes.map((n, i) => `<label class="todo"><input type="checkbox" data-i="${i}" ${n[0] ? 'checked' : ''}>${esc(L(n[1], n[2]))}</label>`).join('') + `<input type="text" maxlength="60" placeholder="${L('New task, Enter', 'Новое дело, Enter')}" aria-label="${L('New task', 'Новое дело')}">`;
  $$('[data-i]', p).forEach(c => c.onchange = () => { S.notes[c.dataset.i][0] = c.checked; paint('notes'); });
  $('[type=text]', p).onkeydown = e => { const v = e.target.value.trim(); if (e.key === 'Enter' && v) { S.notes.push([0, v, v]); paint('notes'); notesPop(p); $('[type=text]', p).focus(); } };
}
function morePop(p) {
  p.innerHTML = $$('.nav a[href^="#"]', bar).map(a => `<a class="row" href="${a.hash}">${a.textContent}</a>`).join('') + `<button class="row" data-feedback>${L('Feedback', 'Отзыв')}</button><button class="row" data-th>${L('Light or dark', 'Светлая или тёмная тема')}</button>`;
  $$('.row', p).forEach(r => r.addEventListener('click', () => { if ('th' in r.dataset) setTheme(); setTimeout(closePop, 0); }));
}
/* widgets beside the menu on very wide screens */
function drawWings() {
  const box = (w, draws) => { w.innerHTML = `<p>${L('Widgets beside the menu', 'Виджеты рядом с меню')}</p>`; draws.forEach(f => { const d = document.createElement('div'); w.append(d); f(d); }); };
  box($('#wingl'), [notesPop, volPop]);
  box($('#wingr'), [calPop, p => { p.innerHTML = `<h4>${L('Time in other cities', 'Время в других городах')}</h4>` + zones.map(z => `<div class="town"><span>${L(z[1], z[2])}</span><b>${hm(z[0])}</b></div>`).join(''); }]);
}
function shelfPop(p) { p.innerHTML = `<h4>${L('Shelf', 'Полка')}</h4>` + (S.shelf.map(f => `<div class="row">${ic('note')}${esc(f)}</div>`).join('') || `<p>${L('Drop a file on the island.', 'Бросьте файл на островок.')}</p>`); }
bar.addEventListener('click', e => {
  const b = e.target.closest('[data-act]'); if (!b) return;
  const t = S.timer;
  ({ start: () => startKey(b), app: () => { const s = L(`In the program this opens “${nm(b.dataset.k)}”.`, `В программе здесь откроется «${nm(b.dataset.k)}».`); tell(s); openPop(b, p => p.innerHTML = `<p>${s}</p>`); }, lang: () => setLang(ru() ? 'en' : 'ru'), theme: setTheme, play: () => Music.toggle(), next: () => Music.go(1), track: () => openPop(b, trackPop), cal: () => openPop(b, calPop), vol: () => openPop(b, volPop), notes: () => openPop(b, notesPop), more: () => openPop(b, morePop), shelf: () => openPop(b, shelfPop),
    zone: () => { S.zone = (S.zone + 2) % 4; paint('cities'); }, own: () => { S.own++; paint('own'); },
    timer: () => { if (!t) openPop(b, timerPop); else if (t.done) { S.timer = null; paint('timer'); } else { t.run = !t.run; t.at = performance.now(); } } })[b.dataset.act]();
});
bar.addEventListener('wheel', e => {
  const el = e.target.closest('.isle'), id = el && el.dataset.id, d = e.deltaY < 0 ? 1 : -1;
  if (id === 'sound' || id === 'player') { e.preventDefault(); Music.setVol(Math.round((Music.vol + d * .05) * 100) / 100); }
  else if (id === 'timer' && S.timer && !S.timer.done) { e.preventDefault(); S.timer.left = Math.max(1, S.timer.left + d * 60); S.timer.all = Math.max(S.timer.all, S.timer.left); paint('timer'); }
  else if (bar.scrollWidth > bar.clientWidth) { e.preventDefault(); bar.scrollLeft += e.deltaY; }
}, { passive: false });
bar.addEventListener('dragover', e => { const el = e.target.closest('.isle[data-id=shelf]'); $$('.over', bar).forEach(n => n !== el && n.classList.remove('over')); if (el) { e.preventDefault(); el.classList.add('over'); } });
bar.addEventListener('dragleave', e => { const el = e.target.closest('.over'); if (el && !el.contains(e.relatedTarget)) el.classList.remove('over'); });
bar.addEventListener('drop', e => { const el = e.target.closest('.isle[data-id=shelf]'); if (!el) return; e.preventDefault(); el.classList.remove('over'); S.shelf.push(...[...e.dataTransfer.files].map(f => f.name)); S.shelf = S.shelf.slice(-6); paint('shelf'); });

function progress() {
  const k = Music.pos() / Music.length(), i = $('.isle.player .line i'); if (i) i.style.transform = `scaleX(${k})`;
  const s = $('#seek'); if (s) { if (document.activeElement !== s || !s.matches(':active')) s.value = k * 1000; $('#tp').textContent = mmss(Music.pos()); }
}
Music.listen(() => { const v = $('#wingl input[type=range]'); if (v && !v.matches(':active')) v.value = Music.vol * 100; paint('player', 'sound'); if (popDraw === trackPop) trackPop(pop); progress(); });
setInterval(() => { if (Music.on) progress(); }, 250);
setInterval(() => {
  const t = S.timer, n = performance.now();
  if (t && t.run && !t.done) { t.left -= (n - t.at) / 1000; t.at = n; if (t.left <= 0) { t.left = 0; t.done = true; tell(L('Timer done', 'Таймер закончился')); } paint('timer'); }
  paint('clock', 'cities');
}, 500);
setInterval(() => {
  if (document.hidden) return;
  const j = (v, a, lo, hi) => Math.max(lo, Math.min(hi, v + (Math.random() - .5) * a));
  S.cpu = j(S.cpu, .16, .06, .7); S.ram = j(S.ram, .02, .45, .62); S.down = j(S.down, 6, .2, 48); S.up = j(S.up, 1, .1, 6); paint('monitor', 'net');
}, 1600);
if (navigator.getBattery) navigator.getBattery().then(b => { const f = () => { S.batt = Math.round(b.level * 100); paint('battery'); }; f(); b.onlevelchange = f; }, () => {});

/* list of islands */
function drawCat() {
  $('#cat').innerHTML = Object.keys(isles).filter(k => !isles[k].fixed).map(k => { const o = isles[k], r = ru() ? 1 : 0; return `<label>${ic(o.i)}<b>${o.n[r]}</b><input type="checkbox" role="switch" value="${k}" ${isle(k) ? 'checked' : ''}></label>`; }).join('');
}
const about = e => { const l = e.target.closest('#cat label'); if (l) $('#catnote').textContent = isles[$('input', l).value].d[ru() ? 1 : 0]; };
['pointerover', 'focusin', 'change'].forEach(n => $('#cat').addEventListener(n, about));
$('#cat').onchange = e => put(e.target.value, e.target.checked);
$('#resetbar').onclick = () => { layBar(first); D.dataset.look = 'islands'; drawLooks(); drawCat(); };
const looks = [['islands', 'Islands', 'Островки'], ['strip', 'Strip', 'Полоса'], ['plate', 'One plate', 'Одна плашка']];
const drawLooks = () => ['#looks0', '#looks'].forEach(q => segs($(q), looks, () => D.dataset.look, v => { D.dataset.look = v; fit(); drawLooks(); }));

/* current section in the bar */
function mark() {
  D.classList.toggle('scrolled', $('#film').getBoundingClientRect().bottom < innerHeight - 1);
  const id = ['install', 'facts', 'fit', 'panel', 'inside'].find(s => $('#' + s).getBoundingClientRect().top < innerHeight * .4);
  $$('.nav a', bar).forEach(a => a.hash === '#' + id ? a.setAttribute('aria-current', 'true') : a.removeAttribute('aria-current'));
}
addEventListener('scroll', mark, { passive: true });

/* ---------- feedback ---------- */
/* форма открывается в окошке поверх страницы; русская страница — русская форма, английская — на языке браузера (русский браузер, но выбрали EN — английская) */
const fb = $('#fb'); let fbLang = '';
document.addEventListener('click', e => {
  if (!e.target.closest('[data-feedback]')) return;
  const own = formLang(''), l = D.lang === 'ru' ? 'ru' : own === 'ru' ? 'en' : own, info = 'site, ' + D.dataset.skin;
  /* закрыли и открыли снова — набранный текст остаётся */
  if (l !== fbLang) {
    fbLang = l;
    const f = document.createElement('iframe'); f.title = $('#fbt').textContent; f.src = formEmbed(l, info);
    $('.frame', fb).replaceChildren(f); $('a', fb).href = formUrl(l, info);
  }
  closePop(); fb.showModal();
});
$('button', fb).onclick = () => fb.close();
fb.onclick = e => { if (e.target === fb) fb.close(); };
/* отправили — в следующий раз форма будет чистой */
addEventListener('message', e => { if (e.origin === 'https://tally.so' && String(e.data).includes('Tally.FormSubmitted')) fbLang = ''; });

/* ---------- language ---------- */
$$('[data-ru]').forEach(e => e._en = e.innerHTML);
function setLang(l, silent) {
  D.lang = l; if (!silent) keep('lang', l);
  $$('[data-ru]').forEach(e => e.innerHTML = l === 'ru' ? e.dataset.ru : e._en);
  document.title = L('StartMenu: a tile Start menu and taskbar for Windows 11', 'StartMenu: меню «Пуск» с плитками и панель для Windows 11');
  $('.tune').setAttribute('aria-label', L('Look', 'Вид')); $('#skins').setAttribute('aria-label', L('Style', 'Стиль'));
  closePop(); segs($('#skins'), skins, () => D.dataset.skin, setSkin); skinNote(); blurSay(); drawWings(); drawLooks();
  drawMenu(); drawMine(); layBar(silent ? first : now()); drawCat(); drawTries(); drawPics();
  $('#catnote').textContent = L('Point at an island to read what it does.', 'Наведите на островок, и здесь появится, что он делает.');
  $('#ownrun').innerHTML = ic('bolt') + '<b>Work</b>'; $('#ownsay').textContent = L('This is what the file on the left gives. Press it.', 'Вот что даёт этот файл. Нажмите.');
}
/* pictures of the real program, one set per language */
let pic = 'desk';
function drawPics() {
  const views = [['desk', 'A real desktop', 'Настоящий рабочий стол'], ['menu', 'Light theme', 'Светлая тема'], ['clear', '0 % and blur', '0 % и размытие'], ['nolab', 'No names', 'Без названий'], ['strip', 'Strip', 'Полоса']];
  const put = () => {
    const v = views.find(x => x[0] === pic), img = $('#view'); img.dataset.pic = pic; $('#viewnote').hidden = pic !== 'desk'; img.alt = L('StartMenu, view: ', 'StartMenu, вид: ') + L(v[1], v[2]);
    $$('[data-pic]').forEach(i => { const u = `images/2.0/${i.dataset.pic}${i.dataset.pic === 'desk' ? '_near' : '_' + D.lang}.webp`; if (i.getAttribute('src') !== u) i.src = u; });
  };
  segs($('#views'), views, () => pic, v => { pic = v; put(); }); put();
}
/* any picture opens full size; a press inside moves around it */
const zoom = $('#zoom');
$$('.real img, .wideshot img, .skinshots img, .setshot img').forEach(i => {
  i.tabIndex = 0; i.setAttribute('role', 'button');
  const go = () => { const z = $('img', zoom); z.src = i.src.replace('_near', ''); z.alt = i.alt; zoom.showModal(); z.decode().catch(() => {}).then(() => zoom.scrollTo((zoom.scrollWidth - zoom.clientWidth) / 2, 0)); };
  i.onclick = go; i.onkeydown = e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); go(); } };
});
zoom.onclick = () => zoom.close();
/* examples for the search: the menu opens with the words typed in */
function drawTries() { $('#tries').innerHTML = ['12*7', L('ьгышс', 'vepsrf'), L('calen', 'кален')].map(q => `<button class="btn" type="button" data-q="${q}">${q}</button>`).join(''); }
$('#tries').onclick = e => { const b = e.target.closest('[data-q]'); if (!b) return; if (!menu.classList.contains('float')) startKey($('[data-act=start]', bar)); view = 'tiles'; query = b.dataset.q; sel = 0; drawMenu(); $('#q').focus({ preventScroll: true }); };
let ownT = [];
$('#ownrun').onclick = () => { ownT.forEach(clearTimeout); ownT = [[L('Opens Blender', 'Открывает Blender'), 0], [L('Waits for its window', 'Ждёт его окно'), 900], [L('Opens the page', 'Открывает страницу'), 2100]].map(v => setTimeout(() => $('#ownsay').textContent = v[0], v[1])); };
setOp(skins.find(s => s[0] === D.dataset.skin)[3]); setLang(D.lang, true);
$('#reopen').onclick = () => { menu.classList.remove('off'); $$('[data-act=start]').forEach(b => b.setAttribute('aria-expanded', 'true')); $('#q').focus({ preventScroll: true }); };
window.Demo = { moved, bar, menu, slot, pop, isle, closePop, ic, cover, L, base: () => [+op.value, $('#blur').checked ? 22 : 0], docked: () => !menu.classList.contains('float'), open: () => menu.classList.remove('off') };

})();
