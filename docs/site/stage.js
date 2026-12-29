// The first screen stays in place while the page scrolls, and shows what the program does on the same menu and bar.
// Scrolling only chooses the scene; the sliders move by hand.
(function () {
'use strict';
const D = document.documentElement, $ = (s, r) => (r || document).querySelector(s), $$ = (s, r) => [...(r || document).querySelectorAll(s)];
const { bar, menu, slot, isle, closePop, ic, cover, L, base, docked } = Demo;
const still = matchMedia('(prefers-reduced-motion: reduce)'), film = $('#film'), tell = $('#tell'), bigp = $('#bigp');
const light = () => D.dataset.theme === 'light', STEPS = 6.8;
let U = 1; // size of the page: 1 on a usual screen, more on a big one
const unit = () => (film.offsetHeight - film.firstElementChild.offsetHeight) / STEPS || 1;

/* ---------- light of the player, shaped like in the program ---------- */
function lift(hex, min) { // dark cover colours are raised, hue kept
  const [r, g, b] = [1, 3, 5].map(i => parseInt(hex.substr(i, 2), 16) / 255), M = Math.max(r, g, b), m = Math.min(r, g, b), l = (M + m) / 2, d = M - m;
  const s = d ? d / (1 - Math.abs(2 * l - 1)) : 0, h = !d ? 0 : M === r ? ((g - b) / d + 6) % 6 : M === g ? (b - r) / d + 2 : (r - g) / d + 4;
  return `${(h * 60).toFixed(0)} ${(s * 100).toFixed(0)}% ${Math.max(l, min) * 100}%`;
}
const falloff = c => Array.from({ length: 8 }, (_, k) => { const u = 1 - k / 7; return `hsl(${c} / ${(.75 * u * u * (3 - 2 * u)).toFixed(3)}) ${(k / 7 * 100).toFixed(0)}%`; }).join(',');
const colours = () => Music.tracks[Music.i].c.map(c => lift(c, light() ? .5 : .6));
function shine(el, H, x, w, above) {
  const rx = Math.max(.42 * w, 440 * U), ry = above ? Math.min(320 * U, Math.max(140 * U, .62 * H)) : Math.min(260 * U, Math.max(120 * U, .46 * H)), [a, b] = colours(), y = above ? '0%' : '100%';
  const css = `radial-gradient(${rx}px ${ry}px at ${Math.round(x + .28 * w)}px ${y}, ${falloff(a)}), radial-gradient(${rx}px ${ry}px at ${Math.round(x + .72 * w)}px ${y}, ${falloff(b)})`;
  if (el._css !== css) { el._css = css; el.style.background = css; el.style.height = ry + 'px'; el.style.top = above ? 0 : 'auto'; el.style.bottom = above ? 'auto' : 0; }
}
const lamps = [0, 1].map(() => { const e = document.createElement('i'); e.className = 'lamp'; return e; });
let beat = 0, vis = [0, 0];
function frame(now) {
  requestAnimationFrame(frame); if (document.hidden) return; look(now);
  const wide = bigp.offsetWidth > 0, isl = isle('player'), to = Music.on ? Math.min(1, Music.loud() * 2.8) : 0;
  beat += (to - beat) * (to > beat ? .4 : .1); if (beat < .003) beat = 0;
  const [a, b] = colours();
  [isl, bigp].forEach(e => { if (!e) return; e.style.setProperty('--beat', beat.toFixed(3)); if (e._c !== a) { e._c = a; e.style.setProperty('--la', `hsl(${a})`); e.style.setProperty('--lb', `hsl(${b})`); } });
  const want = [wide && !D.matches('.noplay, .shut') && (scene === 0 || Music.on) ? 1 : 0, isl && (Music.on || scene === 0) ? 1 : 0];
  vis = vis.map((v, i) => still.matches ? want[i] : Math.abs(want[i] - v) < .004 ? want[i] : v + (want[i] - v) * .07);
  if (lamps[0].parentNode !== menu) menu.append(...lamps);
  const power = (light() ? .26 : .42) * (still.matches ? 1 : .86 + .14 * Math.sin(now / 1100));
  if (vis[0] || vis[1]) {
    const m = menu.getBoundingClientRect(), r = isl && isl.getBoundingClientRect();
    if (vis[0]) shine(lamps[0], m.height, 0, m.width, true);
    if (vis[1] && r) { shine(lamps[1], m.height, r.left - m.left, r.width, false); lamps[1].style.opacity = vis[1] * power * Math.exp(-Math.max(0, r.top - m.bottom) / (180 * U)); }
    lamps[0].style.opacity = vis[0] * power;
  }
  if (!vis[0]) lamps[0].style.opacity = 0; if (!vis[1]) lamps[1].style.opacity = 0;
}

/* ---------- scenes ---------- */
let scene = -1, own = {}, run = 0, user = false, flat = false;
const texts = [
  ['light', 'Light from the player', 'Свет от плеера', 'The colours of the cover fall on the menu and slowly breathe. The foot of the player glows to the beat. You set the strength or turn it off.', 'Цвета обложки ложатся на меню и медленно дышат, а низ плеера светится в такт. Силу задаёте вы, свет можно выключить.'],
  ['op', 'Opacity', 'Непрозрачность', 'From solid to nothing at all. Drag the slider.', 'От сплошного фона до полного его отсутствия. Двигайте ползунок.'],
  ['blur', 'Blur', 'Размытие', 'Turn it off and the lines of the wallpaper show through. Turn it on and the menu is frosted glass.', 'Выключите, и сквозь меню видны линии обоев. Включите, и меню станет матовым стеклом.'],
  ['hover', 'Response', 'Отклик', 'An island lights up whole. A tile gives way when pressed, and its neighbours make room when you carry it. Try it yourself.', 'Островок светлеет целиком. Плитка поддаётся нажатию, а соседи расступаются, когда её несут. Попробуйте сами.'],
  ['win', 'Island windows', 'Окошки островков', 'A click opens the island’s own window: a calendar, the volume, the player.', 'По щелчку у островка открывается своё окно: календарь, громкость, плеер.']
];
function write() {
  tell.innerHTML = texts.map((t, i) => `<article class="step" data-i="${i}"><h2><button type="button"><i>${String(i + 1).padStart(2, '0')}</i>${L(t[1], t[2])}</button></h2><div class="in"><p>${L(t[3], t[4])}</p>${
    t[0] === 'light' ? `<p class="acts"><button class="btn" type="button" data-play></button><button class="btn" type="button" data-next>${L('Next cover', 'Другая обложка')}</button></p>`
    : t[0] === 'op' || t[0] === 'blur' ? `${t[0] === 'blur' ? `<label class="set"><svg class="i"><use href="#i-grid"/></svg><b>${L('Blur', 'Размытие')}</b><input class="sw" type="checkbox" role="switch" data-off></label>` : ''}<label class="range"><span>${t[0] === 'blur' ? L('Strength', 'Сила') : L(t[1], t[2])}</span><output></output><input type="range" min="0" max="${t[0] === 'op' ? 100 : 40}" data-set="${t[0]}"></label>` : ''}</div></article>`).join('');
  $$('h2 button', tell).forEach((b, i) => b.onclick = () => { if (!flat) scrollTo({ top: film.offsetTop + (i + 1.5) * unit() }); });
  $('[data-play]', tell).onclick = () => Music.toggle(); $('[data-next]', tell).onclick = () => Music.go(1);
  $$('[data-set]', tell).forEach(r => r.oninput = () => { own[r.dataset.set] = +r.value; if (r.dataset.set === 'blur') own.off = false; apply(); });
  const sw = $('[data-off]', tell); sw.onchange = () => { own.off = !sw.checked; apply(); };
  music(); $$('.step', tell).forEach((e, i) => e.classList.toggle('on', i === Math.max(scene, 0))); apply();
}
function music() {
  const p = $('[data-play]', tell); if (!p) return;
    p.innerHTML = ic(Music.on ? 'pause' : 'play') + (Music.on ? L('Pause', 'Пауза') : L('Play music', 'Включить музыку'));
}
let now = [], glide = 0;
function apply(soft) { // soft: a new scene, the values slide to their place
  cancelAnimationFrame(glide); const from = now, to = goal(), t0 = performance.now();
  if (!soft || !from.length || still.matches) return set(to);
  (function go(t) { const k = Math.min(1, Math.max(0, (t - t0) / 750)), e = k < .5 ? 4 * k ** 3 : 1 - (2 - 2 * k) ** 3 / 2; set(to.map((v, i) => Math.round(from[i] + (v - from[i]) * e))); if (k < 1) glide = requestAnimationFrame(go); })(t0);
}
function goal() {
  let [op, bl] = base();
  if (scene === 1) op = own.op ?? 35; else if (flat && own.op != null) op = own.op;
  if (scene === 2) { op = Math.min(op, 25); bl = own.off ? 0 : own.blur ?? 22; } else if (flat && own.blur != null) bl = own.blur;
  return [op, bl];
}
function set([op, bl]) {
  now = [op, bl]; const sw = $('[data-off]', tell); if (sw) sw.checked = !own.off;
  D.style.setProperty('--op', op / 100); D.style.setProperty('--blur', bl + 'px');
  $$('[data-set]', tell).forEach(r => { const v = r.dataset.set === 'op' ? op : bl; r.value = v; r.previousElementSibling.textContent = v + (r.dataset.set === 'op' ? ' %' : ' px'); });
}
function size(inner) { // room for the menu: what the headline leaves free, or the middle of the scene
  U = parseFloat(getComputedStyle(D).fontSize) / 16; const H = innerHeight, floor = H - 86 * U, hero = $('#hero'), solo = D.classList.contains('solo') || !hero.offsetHeight, top = solo ? 18 * U : hero.offsetTop + hero.offsetHeight + 16 * U;
  const f = floor - top < 210 * U; if (f !== flat) { flat = f; D.classList.toggle('flat', f); }
  // the player and the row of folded widgets stand above the menu if there is room
  const up = (D.classList.contains('noplay') ? 56 : 146) * U, deck = !flat && innerWidth > 760 && floor - top - up > 216 * U; D.classList.toggle('deck', deck); D.classList.toggle('tight', !deck);
  let mh = Math.min(460 * U, floor - top - (deck ? up : 0)), y = floor - mh;
  if (scene >= 0) {
    if (innerWidth > 1160) { mh = Math.min(400 * U, H - 194 * U); y = (H - mh - 154 * U) / 2 + 94 * U; }
    else { const p = innerWidth > 760 && H > 860 ? 94 : 0; bigp.style.display = p ? '' : 'none'; mh = Math.min(390, H * .44); y = 20 + p; }
  }
  if (innerWidth > 1160) bigp.style.display = '';
  D.classList.toggle('tall', deck && scene < 0 && mh > 390 * U);
  D.style.setProperty('--mh', Math.round(mh) + 'px'); D.style.setProperty('--top', Math.round(y) + 'px');
  if (inner !== true) { ends = null; if (stage === 1) between(ease(Math.min(1, q))); }
}
/* the way from the first screen to the scene follows the wheel: both places are measured, the menu stands between them */
let q = 0, at = 0, ends = null, stage = 0; // q: smoothed scroll, 1 is the start of the first scene; stage: 0 first screen, 1 on the way, 2 scene
const ease = k => k * k * k * (k * (k * 6 - 15) + 10), mix = (a, b, k) => a + (b - a) * k;
const cell = () => { const e = $('.tiles', menu); return e ? parseFloat(getComputedStyle(e).gridTemplateColumns) || 0 : 0; };
const place = () => [slot, bigp].map(e => ({ l: e.offsetLeft, t: e.offsetTop, w: e.offsetWidth, h: e.offsetHeight, o: +getComputedStyle(e).opacity })).concat(cell());
function free() { [slot, bigp].forEach(e => ['left', 'top', 'width', 'height', 'opacity', 'visibility'].forEach(k => e.style[k] = '')); menu.style.removeProperty('--c'); }
function measure() {
  const was = scene; free(); D.classList.add('still');
  D.classList.remove('scene'); scene = -1; size(true); const a = place(); D.classList.add('scene'); scene = 0; size(true); const b = place();
  D.classList.toggle('scene', stage === 2); scene = was; size(true); D.classList.remove('still'); ends = [a, b];
}
function between(k) {
  if (!ends) measure(); const [a, b] = ends;
  [slot, bigp].forEach((e, i) => { const s = e.style, m = n => mix(a[i][n], b[i][n], k) + 'px'; if (!b[i].w || (i && !a[i].w)) return; s.left = m('l'); s.top = m('t'); s.width = m('w'); s.height = m('h'); if (i) { const o = mix(a[1].o, b[1].o, k); s.opacity = o; s.visibility = o > .01 ? 'visible' : 'hidden'; } });
  if (docked() && a[2] && b[2]) menu.style.setProperty('--c', mix(a[2], b[2], k) + 'px');
}
function look(now = performance.now()) {
  const box = film.getBoundingClientRect(), want = flat ? 0 : Math.max(0, Math.min(STEPS + 1, -box.top / unit())), dt = Math.min(64, now - at); at = now;
  q = still.matches || Math.abs(want - q) < .0008 ? want : q + (want - q) * (1 - Math.exp(-dt / 110));
  if (q === look.q && look.f === flat) return; look.q = q; look.f = flat;
  const k = ease(Math.min(1, q)), to = q >= 1 ? 2 : q > .002 ? 1 : 0, was = scene, gone = box.bottom < innerHeight * .4;
  D.style.setProperty('--k', k.toFixed(4)); D.style.setProperty('--drift', (Math.min(1, q / STEPS) * -9).toFixed(3) + '%');
  if (to !== stage) {
    if (stage === 0) { if (docked()) Demo.open(); closePop(); }
    stage = to; D.classList.toggle('mid', to === 1); D.classList.toggle('scene', to === 2);
    if (to !== 1) free();
  }
  scene = stage < 2 ? -1 : gone ? 5 : Math.min(4, Math.floor(q - 1));
  if (look.s !== stage) { look.s = stage; size(true); } // the sizes belong to the place we are in
  if (stage === 1) between(k);
  if (was === 4 && box.bottom < innerHeight - 8) { stop(); closePop(); }
  if (scene === was) return;
  if (scene === 5) { stop(); if (was === 4) closePop(); apply(); showHint(); return; }
  stop(); user = false; if (was === 4) closePop();
  $$('.step', tell).forEach((e, i) => e.classList.toggle('on', i === Math.max(scene, 0))); apply(true); act(); showHint();
}

/* the player goes away together with the menu */
new MutationObserver(() => D.classList.toggle('shut', menu.classList.contains('off'))).observe(menu, { attributeFilter: ['class'] });

/* a hint over the bar until the visitor moves an island */
const hint = document.createElement('div'); hint.className = 'hintbox'; film.after(hint);
let hinted = false; try { hinted = !!localStorage.getItem('moved'); } catch (e) {}
function drawHint() {
  const t = matchMedia('(pointer: coarse)').matches ? L('Hold an item on the bar and move it', 'Задержите палец на элементе панели и ведите') : L('The taskbar is yours to arrange: drag anything on it', 'Панель собираете вы: перетащите на ней что угодно');
  hint.innerHTML = `<span>${t}</span><button type="button" aria-label="${L('Hide the hint', 'Убрать подсказку')}">×</button>`;
  $('button', hint).onclick = () => { hinted = true; Demo.moved(); };
}
function showHint() {
  const on = !hinted && scene >= 0 && scene < 4; if (D.classList.contains('hint') === on) return;
  D.classList.toggle('hint', on); if (on) setTimeout(() => { hinted = true; showHint(); }, 6000); const e = isle('start');
  if (on && e && !still.matches) e.animate([{ translate: '0 0' }, { translate: '0 -7px', offset: .25 }, { translate: '16px -7px', offset: .5 }, { translate: '0 -7px', offset: .75 }, { translate: '0 0' }], { duration: 1300, delay: 500, iterations: 2, easing: 'ease-in-out' });
}
bar.addEventListener('pointerup', () => setTimeout(() => { try { hinted = hinted || !!localStorage.getItem('moved'); } catch (e) {} }));

/* what the pointer would do; stops at the first touch of the visitor */
const wait = ms => new Promise(r => setTimeout(r, ms));
function stop() { run++; $$('.hot, .down, .held').forEach(e => { e.classList.remove('hot', 'down', 'held'); e.style.translate = e.style.transition = ''; }); }
async function act() {
  const me = ++run, ok = () => me === run && !user && !document.hidden; if (scene < 3) return;
  await wait(400); if (!ok()) return;
  const seen = e => e && e.offsetWidth;
  if (scene === 4) {
    for (const [id, a] of [['clock', 'cal'], ['sound', 'vol'], ['player', 'track']]) {
      const b = $(`[data-act=${a}]`, isle(id) || document.createElement('i')); if (!seen(b)) continue;
      b.click(); if (still.matches) return; await wait(2600); if (!ok()) return; closePop(); await wait(250); if (!ok()) return;
    }
    const c = $('[data-act=cal]', bar); if (seen(c)) c.click(); return;
  }
  if (still.matches) return;
  for (let n = 0; n < 2 && ok(); n++) {
    for (const e of [...$$('.isle:not(.nav)', bar), ...$$('.t', menu).slice(0, 5)].filter(seen)) {
      e.classList.add('hot'); const tile = e.matches('.t');
      await wait(200); if (tile && me === run) { e.classList.add('down'); await wait(110); e.classList.remove('down'); }
      await wait(110); e.classList.remove('hot'); if (!ok()) return;
    }
    const [, x, y] = $$('.t', menu); if (!seen(y)) return; const w = y.offsetLeft - x.offsetLeft; if (w <= 0 || y.offsetTop !== x.offsetTop) return;
    x.classList.add('held', 'hot'); x.style.transition = y.style.transition = 'translate .45s cubic-bezier(.4, 0, .2, 1), background .12s';
    x.style.translate = `${w}px 5px`; await wait(200); if (!ok()) return; y.style.translate = `${-w}px 0`; await wait(1000); if (!ok()) return;
    x.style.translate = y.style.translate = '0 0'; await wait(600); if (!ok()) return; stop(); run = me; await wait(500);
  }
}
const mine = e => { if (scene >= 3 && e.isTrusted && !user) { user = true; stop(); } };
[bar, menu].forEach(e => { e.addEventListener('pointermove', mine); e.addEventListener('pointerdown', mine, true); }); Demo.pop.addEventListener('pointermove', mine);

Music.listen(music); drawHint(); write(); size(); look();
addEventListener('resize', () => { size(); look.q = -1; });
new MutationObserver(() => { drawHint(); write(); size(); }).observe(D, { attributeFilter: ['lang'] });
new MutationObserver(() => { if (scene < 0) return; apply(); }).observe(D, { attributeFilter: ['data-skin'] });
if (document.fonts) document.fonts.ready.then(() => size());
requestAnimationFrame(frame);
document.addEventListener('desk', () => size()); Demo.size = () => size();
})();
