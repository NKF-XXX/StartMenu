// The film on the first screen: plays only while it is seen, its colours light the page around it.
(function () {
'use strict';
const D = document.documentElement, v = document.getElementById('reel'), b = document.getElementById('reelstop'), aura = document.getElementById('aura').getContext('2d'), film = document.getElementById('film');
const calm = matchMedia('(prefers-reduced-motion: reduce)'), save = navigator.connection && navigator.connection.saveData; let off = calm.matches || !!save, seen = false, last = 0;
const L = (e, r) => D.lang === 'ru' ? r : e;
function source() { const s = `images/2.0/hero_${D.lang === 'ru' ? 'ru' : 'en'}.mp4`; if (v.getAttribute('src') === s) return; const t = v.currentTime; v.src = s; if (t) v.currentTime = t; label(); go(); }
function label() { const p = off; lang.textContent = L('Русский', 'English'); lang.lang = L('ru', 'en'); b.innerHTML = `<svg viewBox="0 0 24 24" fill="currentColor" aria-hidden="true"><path d="${p ? 'M7 4.500v15l12-7.500z' : 'M7 5h3.500v14H7zM13.500 5H17v14h-3.500z'}"/></svg>`; b.setAttribute('aria-label', p ? L('Play the film', 'Включить ролик') : L('Pause the film', 'Остановить ролик')); b.parentNode.classList.toggle('off', p);
  v.setAttribute('aria-label', L('A short film: the logo turns into the menu, then tiles, shortcuts, icons, pictures on tiles, widgets, islands, sound and Bluetooth, headphone charge, internet, song lyrics, short-lived islands, weather, graphs, dimming and styles', 'Короткий ролик: логотип превращается в меню, затем плитки, ярлыки, значки, картинки на плитках, виджеты, островки, звук и Bluetooth, заряд наушников, интернет, текст песни, временные островки, погода, графики, затемнение и стили')); }
const lang = document.getElementById('flang'); lang.onclick = () => document.querySelector('#bar [data-act=lang]').click();
function go() { if (seen && !off && !document.hidden) v.play().catch(() => {}); else v.pause(); }
b.onclick = () => { off = !off; label(); go(); };
new IntersectionObserver(e => { seen = e[e.length - 1].isIntersecting; go(); }, { threshold: .15 }).observe(v);
document.addEventListener('visibilitychange', go);
const paint = () => { try { aura.drawImage(v, 0, 0, 32, 16); } catch (e) {} };
requestAnimationFrame(function f(t) { requestAnimationFrame(f); if (v.paused || t - last < 80 || v.readyState < 2) return; last = t; aura.globalAlpha = .35; paint(); });
v.addEventListener('loadeddata', () => { aura.globalAlpha = 1; paint(); });
const bar = () => D.classList.toggle('oncover', film.getBoundingClientRect().top > innerHeight * .45);
addEventListener('scroll', bar, { passive: true }); addEventListener('resize', bar); bar();
new MutationObserver(source).observe(D, { attributeFilter: ['lang'] }); source();
})();
