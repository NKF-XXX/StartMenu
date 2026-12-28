/* Visit counter: GoatCounter, no cookies. Only this site, never the program. */
(() => {
  const code = 'startmenu';
  const s = document.createElement('script');
  s.async = true; s.src = 'https://gc.zgo.at/count.js'; s.dataset.goatcounter = `https://${code}.goatcounter.com/count`;
  document.head.append(s);
  const hit = e => {
    if (e.type === 'auxclick' && e.button !== 1) return;
    const a = e.target.closest && e.target.closest('a[href$="/StartMenu-Setup.exe"]');
    if (a && window.goatcounter && goatcounter.count) goatcounter.count({ path: 'download', title: 'Download', event: true });
  };
  addEventListener('click', hit, true); addEventListener('auxclick', hit, true);
})();
