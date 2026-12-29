// The first screen shows itself: a drawn pointer plays with the same menu, widgets and bar until the visitor takes over,
// and goes on once the visitor has left the mouse alone. Everything it changed is put back. The music is only pretended.
(function () {
'use strict';
const D = document.documentElement, $ = (s, r) => (r || document).querySelector(s), $$ = (s, r) => [...(r || document).querySelectorAll(s)];
const { bar, menu, pop, isle, closePop, put, paint, saveTiles, setLook, setBar, spread, desk, S, L } = Demo;
const calm = matchMedia('(prefers-reduced-motion: reduce)'), btn = $('#show'), STOP = {}, IDLE = 4000;
const hand = document.createElement('div'), cap = document.createElement('div');
hand.className = 'hand'; hand.innerHTML = '<svg width="26" height="30" viewBox="0 0 26 30"><path d="M3 2v21l5.600-5 3.700 8.400 4.100-1.800-3.700-8.200H20z" fill="#fff" stroke="#14171b" stroke-width="1.600" stroke-linejoin="round"/></svg>';
cap.className = 'tourcap'; [hand, cap].forEach(e => e.setAttribute('aria-hidden', 'true')); document.body.append(hand, cap);

let run = 0, on = false, off = false, x = innerWidth / 2, y = innerHeight * .6, held = null, undo = [], idle = 0, next = 0;
// the model is on the screen, give or take a notch of the wheel, and its scenes have not begun
const film = $('#film'), top = () => { const y = film.getBoundingClientRect().top; return y > -40 && y < innerHeight * .2 && !D.classList.contains('scene'); };
const seen = e => { if (!e || !e.offsetWidth) return false; const r = e.getBoundingClientRect(); return r.left >= 0 && r.right <= innerWidth + 1 && r.top >= 0 && r.bottom <= innerHeight + 1; };
const mid = e => { const r = e.getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; };
const fire = (e, type) => e.dispatchEvent(new PointerEvent(type, { bubbles: true, cancelable: true, clientX: x, clientY: y, button: 0, pointerType: 'mouse' }));
const say = (en, ru, at) => { cap.style.left = at || ''; cap.textContent = L(en, ru); cap.classList.add('on'); };
const cool = () => $$('.hot, .down').forEach(e => e.classList.remove('hot', 'down'));
const drop = f => { const i = undo.lastIndexOf(f); if (i >= 0) undo.splice(i, 1); f(); };

function script(me, only) {
  const live = () => { if (me !== run) throw STOP; };
  const wait = ms => new Promise((ok, no) => setTimeout(() => me === run ? ok() : no(STOP), ms));
  const go = (to, ms) => new Promise((ok, no) => {
    const [ax, ay] = [x, y], [bx, by] = Array.isArray(to) ? to : mid(to), t0 = performance.now(), len = ms || Math.min(800, 320 + Math.hypot(bx - ax, by - ay) * .6);
    requestAnimationFrame(function step(t) {
      if (me !== run) return no(STOP);
      const k = Math.min(1, Math.max(0, (t - t0) / len)), e = k < .5 ? 4 * k ** 3 : 1 - (2 - 2 * k) ** 3 / 2;
      x = ax + (bx - ax) * e; y = ay + (by - ay) * e; hand.style.transform = `translate(${x - 3}px, ${y - 2}px)`;
      if (held === 'drag') fire(window, 'pointermove'); else if (held) held();
      k < 1 ? requestAnimationFrame(step) : ok();
    });
  });
  const over = async (e, to) => { await go(to || e); cool(); const h = e.closest('.isle, .t, .chip, .wid, .gb, .bigp button') || e; h.classList.add('hot'); if (h.matches('.wid')) $('header', h).classList.add('hot'); };
  const press = async (e, to) => { await over(e, to); await wait(140); hand.classList.add('press'); const t = e.closest('.t'); if (t) t.classList.add('down'); await wait(120); hand.classList.remove('press'); if (t) t.classList.remove('down'); if (!e.isConnected && e.dataset.act) e = $(`[data-act=${e.dataset.act}]`, bar); if (e) e.click(); };
  const carry = async (e, to, ms, grip) => {
    await over(e, grip); await wait(160); cool(); hand.classList.add('press'); fire(grip ? document.elementFromPoint(x, y) || e : e, 'pointerdown'); held = 'drag';
    for (const p of Array.isArray(to[0]) ? to : [to]) await go(p, ms);
    await wait(240); fire(window, 'pointerup'); held = null; hand.classList.remove('press');
  };
  const slide = async (e, ...vals) => { // moves a slider by its handle
    if (!seen(e)) return; const at = v => { const r = e.getBoundingClientRect(); return [r.left + 4 + (r.width - 8) * v / 100, r.top + r.height / 2]; };
    await go(at(+e.value)); cool(); e.classList.add('hot'); await wait(120); hand.classList.add('press');
    held = () => { const r = e.getBoundingClientRect(); desk.setSl(e.dataset.sl, (x - r.left - 4) / (r.width - 8) * 100); };
    for (const v of vals) await go(at(v), 650); held = null; hand.classList.remove('press'); await wait(200);
  };
  const wide = () => innerWidth > 760;
  // on a low window the headline steps aside so that the player and the widgets fit
  const room = async () => { if (D.classList.contains('deck') || !wide()) return; const back = () => { D.classList.remove('solo'); Demo.size(); }; undo.unshift(back); D.classList.add('solo'); Demo.size(); await wait(600); };

  const parts = {
    async player() {
      await room(); const p = $('#bigp'), b = a => $(`[data-p="${a}"]`, p); if (!seen(p)) return D.classList.contains('deck') ? 0 : parts.small();
      say('A big player over the menu, lit by the cover', 'Большой плеер над меню светится цветом обложки');
      await over(b(0)); await wait(120); Music.mime(true); await wait(1700); await press(b(1)); await wait(1300); await press(b(1)); await wait(1100);
      say('It folds into a small square and comes back', 'Сворачивается в квадратик и возвращается');
      await press(b('fold')); await wait(1000); if (desk.chip('player')) await press(desk.chip('player')); await wait(900);
    },
    async small() { const p = isle('player'), play = $('.play', p); if (!seen(p)) return; say('The player lights the menu with the cover', 'Плеер подсвечивает меню цветом обложки'); await over(seen(play) ? play : p); Music.mime(true); await wait(1700); await press($('[data-act=track]', p)); await wait(1400); closePop(); },
    async widgets() {
      await room(); const w = desk.wid('mixer'); if (!desk.wide() || !seen(w)) return;
      say('Widgets beside the menu: volume of every app', 'Виджеты рядом с меню: громкость каждой программы');
      await slide($('[data-sl=vol]', w), 25, 72); await slide($('[data-sl=web]', w), 85);
      const head = e => { const r = $('header', e).getBoundingClientRect(); return [r.left + r.width * .62, r.top + r.height / 2]; };
      say('A click on the title folds a widget', 'Щелчок по заголовку сворачивает виджет');
      await press($('header', w), head(w)); await wait(700);
      const c = desk.chip('monitor'); if (seen(c)) { await press(c); await wait(1300); }
      say('Drag widgets to the other side', 'Виджеты перетаскиваются на другую сторону');
      const m = desk.wid('monitor'); if (m) { const l = $('#wingl').getBoundingClientRect(), g = head(m); await carry($('header', m), [l.left + l.width * .62, l.top + 26], 1200, g); await wait(900); }
      const v = desk.chip('weather'); if (seen(v)) { await press(v); await wait(1000); }
      const n = desk.chip('mixer'); if (seen(n)) { await press(n); await wait(900); }
    },
    async sound() {
      const b = $('[data-act=vol]', isle('sound')); if (!seen(b)) return;
      say('A click on the taskbar opens the volume and a mixer', 'Щелчок по панели открывает громкость и микшер');
      await press(b); await wait(700); const s = k => $(`[data-sl=${k}]`, pop);
      await slide(s('vol'), 20, 65); await slide(s('music'), 95); if (seen(s('bright'))) await slide(s('bright'), 25, 80); await wait(300);
      const bt = $('[data-net=bt]', pop); if (seen(bt)) { await press(bt); await wait(500); await press($('[data-net=bt]', pop)); await wait(400); } closePop(); await wait(200);
    },
    async internet() {
      const n = $('[data-act=net]', isle('net')); if (!seen(n)) return;
      say('Internet speed, right on the taskbar', 'Скорость интернета прямо на панели');
      await over(n); for (const v of [[18, 2], [46, 5], [87, 9]]) { S.down = v[0] + Math.random(); S.up = v[1] + Math.random(); paint('net'); await wait(420); }
      const again = $('[data-act=net]', isle('net')); await press(again); await wait(2200); closePop(); await wait(200);
    },
    async calendar() {
      const c = $('[data-act=cal]', isle('clock')); if (!seen(c)) return;
      say('Clock, weather and a calendar with tasks', 'Часы, погода и календарь с делами'); await press(c); await wait(1300);
      const d = $('[data-day="1"]', pop) || $('[data-day="2"]', pop), k = d && d.dataset.day; if (seen(d)) { await press(d); await wait(300); const a = $('[data-add]', pop); if (seen(a)) { await press(a); await wait(350); await press($('[data-add]', pop)); await wait(900); } }
    },
    async timer() {
      if (!wide()) return; const had = !!isle('timer'), old = S.timer, back = () => { S.timer = old; if (!had) put('timer', false); paint('timer'); }; undo.push(back);
      if (pop.hidden) { const c = $('[data-act=cal]', isle('clock')); if (seen(c)) { await press(c); await wait(400); } }
      say('A timer lives on the taskbar', 'Таймер живёт прямо на панели', '36%');
      const t = $('[data-tm]', pop); if (seen(t)) await press(t); else { closePop(); put('timer', true); desk.runTimer(5); } await wait(900);
      const i = isle('timer'); if (!seen(i)) return drop(back);
      await press($('[data-act=timer]', i)); await wait(1200); S.timer.all = 300; for (const v of [240, 160, 80, 30]) { S.timer.left = v; await wait(280); } S.timer.left = 3; S.timer.at = performance.now(); await wait(3300);
      say('Time is up: it calls you', 'Время вышло: таймер зовёт', '36%'); await wait(1300); closePop(); await wait(1200); const j = isle('timer'); if (seen(j)) await press($('[data-act=timer]', j)); await wait(300); drop(back);
    },
    async islands() {
      const s = isle('sound') || isle('clock'), p = isle('player'); if (!seen(s) || !seen(p)) return;
      say('Drag anything on the taskbar, the rest makes room', 'На панели всё перетаскивается, соседи расступаются');
      const home = [s.parentNode, s.nextSibling], from = mid(s), back = () => home[0].insertBefore(s, home[1]); undo.push(back);
      const r = p.getBoundingClientRect(); await carry(s, [r.right - 14, from[1]], 1300); await wait(600); await carry(s, from, 1100); drop(back); await wait(250);
    },
    async search() {
      const q = $('#q'); if (!seen(q) || !wide()) return; say('Search finds apps and does sums', 'Поиск находит программы и считает');
      await over(q); await wait(200); undo.push(clear);
      for (const word of [L('cal', 'кал'), '12*7']) { for (let i = 1; i <= word.length; i++) { type(word.slice(0, i)); await wait(130); } await wait(1000); type(''); await wait(180); }
      drop(clear);
    },
    async tiles() {
      const all = $$('.g .t', menu).filter(seen); if (all.length < 3) return; say('Tiles move too, in any size', 'Плитки тоже двигаются и меняют размер');
      const t = $('.t[data-k=mail]', menu), to = $('.t[data-k=files]', menu); if (!seen(t) || !seen(to)) return;
      const home = [t.parentNode, t.nextSibling], from = mid(t), b = to.getBoundingClientRect(), back = () => { home[0].insertBefore(t, home[1]); saveTiles(); }; undo.push(back);
      await carry(t, [b.right - 12, b.top + b.height / 2], 1000); await wait(500); await carry(t, from, 800); drop(back); await wait(200);
    },
    async styles() {
      const pick = v => $(`#skins [data-v=${v}]`), was = D.dataset.skin, day = D.dataset.theme, back = () => { setLook(was); D.dataset.theme = day; }; undo.push(back);
      say('Five styles, light and dark', 'Пять стилей, светлая и тёмная тема');
      for (const v of ['bento', 'glass', 'fluent', 'classic'].filter(v => v !== was)) { if (seen(pick(v))) await press(pick(v)); else spread(() => setLook(v), x, y); await wait(1500); }
      const sun = $('[data-act=theme]', isle('theme')); if (seen(sun)) { await over(sun); spread(() => { D.dataset.theme = day === 'dark' ? 'light' : 'dark'; }, x, y); await wait(1700); }
      undo.splice(undo.lastIndexOf(back), 1); spread(back, x, y); await wait(1100);
    },
    async shape() {
      const pick = v => $(`#looks0 [data-v=${v}]`), was = D.dataset.look, back = () => setBar(was); undo.push(back);
      say('A solid taskbar, or islands if you prefer', 'Панель сплошная, а если хочется, островками');
      for (const v of [was === 'strip' ? 'islands' : 'strip', was]) { if (seen(pick(v))) await press(pick(v)); else spread(() => setBar(v), x, y); await wait(1400); }
      undo.splice(undo.lastIndexOf(back), 1);
    }
  };
  const deck = D.classList.contains('deck'), plan = only || (deck ? ['player', 'widgets', 'sound', 'internet', 'calendar', 'timer', 'islands', 'styles', 'shape', 'search', 'tiles'] : wide() ? ['small', 'sound', 'internet', 'calendar', 'timer', 'islands', 'styles', 'shape', 'player', 'widgets'] : ['small', 'tiles', 'calendar', 'styles']);
  return (async () => {
    for (let n = 0; n < (only ? 1 : 3) * plan.length; n++) {
      const name = plan[only ? n : next++ % plan.length]; live(); await parts[name](); cool(); live();
      if (!only && next % plan.length === 0) { tidy(); begin(); await wait(3000); }
    }
  })();
}
function type(s) { const q = $('#q'); if (!q) return; q.value = s; q.dispatchEvent(new Event('input', { bubbles: true })); }
function clear() { if ($('#q') && $('#q').value) type(''); }
let was = '', nets = '';
function begin() { was = desk.snap(); nets = JSON.stringify(desk.net); undo = []; const vol = Music.vol, i = Music.i; undo.push(() => { if (Math.abs(Music.vol - vol) > .001) Music.setVol(vol); if (Music.i !== i) Music.go(i - Music.i); }); }
function tidy() { while (undo.length) undo.pop()(); if (was && desk.snap() !== was) desk.back(was); if (nets) Object.assign(desk.net, JSON.parse(nets)); was = ''; Music.mime(false); cool(); cap.classList.remove('on'); }

function label() { btn.textContent = off ? L('Show it in action', 'Показать в деле') : L('Stop the show', 'Остановить показ'); }
function start(only) {
  if (on || !top() || document.hidden || menu.classList.contains('off') || document.querySelector('dialog[open]')) return;
  on = true; fresh = false; label(); D.classList.add('tour'); hand.style.transform = `translate(${x - 3}px, ${y - 2}px)`; begin();
  // things were moved by the show, not by the visitor: the hint about moving must stay
  let known = null; try { known = localStorage.getItem('moved'); } catch (e) {}
  const me = ++run;
  return script(me, only).catch(e => { if (e !== STOP) console.error(e); }).finally(() => {
    try { if (known === null) localStorage.removeItem('moved'); } catch (e) {}
    if (me === run) end();
  });
}
function end(later) { // later: a press is under way, the page must not change under the finger
  if (!on) return; run++; on = false; label(); D.classList.remove('tour');
  if (held === 'drag') dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape' })); held = null;
  hand.classList.remove('press'); cap.classList.remove('on'); clearTimeout(closing);
  if (later) closing = setTimeout(tidy, 450); else { closePop(); tidy(); }
}
let closing = 0;
btn.onclick = () => { off = !off; clearTimeout(idle); if (off) end(); else start(); label(); };

/* the visitor has the mouse: the show steps back, and goes on when nothing has happened for a while */
const busy = () => !pop.hidden || !top() || document.hidden || menu.classList.contains('float') || (document.activeElement && document.activeElement.matches('input[type=text]') && document.activeElement.value) || $('.ghost');
function rest(ms) { clearTimeout(idle); if (off || calm.matches || window.FILM) return; idle = setTimeout(() => busy() ? rest(ms) : start(), ms); }
let lx = -1, ly = -1, down = false;
addEventListener('pointermove', e => {
  if (!e.isTrusted) return; const far = lx < 0 ? 0 : Math.hypot(e.clientX - lx, e.clientY - ly); if (lx >= 0 && far < 3) return; const first = lx < 0;
  lx = e.clientX; ly = e.clientY; if (on && first) return; if (on) end(); [x, y] = [lx, ly]; rest(IDLE);
}, true);
addEventListener('pointerdown', e => {
  if (!e.isTrusted) return; down = true; lx = x = e.clientX; ly = y = e.clientY; if (btn.contains(e.target)) return;
  if (on) { if (e.target.closest('.tune')) undo = undo.filter(f => !/setLook|setBar/.test(f)); end(true); } // the visitor picks the look now
  rest(e.pointerType === 'touch' ? 2 * IDLE : IDLE);
}, true);
['pointerup', 'pointercancel', 'wheel'].forEach(n => addEventListener(n, e => { if (e.isTrusted) { down = false; if (!on) rest(e.pointerType === 'touch' ? 2 * IDLE : IDLE); } }, { capture: true, passive: true }));
addEventListener('keydown', e => { if (!e.isTrusted || btn.contains(e.target)) return; if (on) end(); rest(2 * IDLE); }, true);
// just scrolled to the model: the page settles on it and the pointer starts at once, not after the usual pause
let fresh = true, lastY = scrollY, settle = 0; const wheelish = matchMedia('(hover: hover)');
const again = () => { const y = film.getBoundingClientRect().top, near = y > -40 && y < innerHeight * .2; if (!top() || document.hidden) end(); if (!near) fresh = true; rest(fresh && near ? 900 : IDLE); };
addEventListener('scroll', () => {
  const dn = scrollY > lastY; lastY = scrollY; clearTimeout(settle); if (!dn || !wheelish.matches || down) return;
  settle = setTimeout(() => { const y = film.getBoundingClientRect().top; if (y > 2 && y < innerHeight * .5) scrollTo({ top: film.offsetTop, behavior: calm.matches ? 'auto' : 'smooth' }); }, 170);
}, { passive: true });
addEventListener('scroll', () => { if (on ? !top() : 1) again(); }, { passive: true }); document.addEventListener('visibilitychange', again); addEventListener('resize', () => { end(); rest(IDLE); });
new MutationObserver(() => { end(); label(); rest(1200); }).observe(D, { attributeFilter: ['lang'] });
Demo.show = names => start(names);
if (calm.matches) off = true; label(); btn.hidden = false; rest(1400);
})();
