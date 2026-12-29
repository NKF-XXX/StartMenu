// The demo music is written here as notes and synthesised by the browser. No recordings are used.
window.Music = (function () {
  const tracks = [
    { title: 'Northern Lights', by: 'Aurora Drift', bpm: 84, bars: 44, seed: 7, c: ['#8a2f6b', '#f08a5d'], ch: [[50, 57, 60, 65], [46, 53, 58, 62], [53, 57, 60, 64], [48, 55, 60, 64]], sc: [62, 65, 67, 69, 72, 74, 77] },
    { title: 'Slow Harbour', by: 'Aurora Drift', bpm: 70, bars: 32, seed: 23, c: ['#30445e', '#e6d3b1'], ch: [[45, 52, 57, 60], [41, 48, 57, 60], [48, 52, 55, 60], [43, 50, 55, 59]], sc: [64, 67, 69, 72, 74, 76] },
    { title: 'Paper Trains', by: 'Aurora Drift', bpm: 104, bars: 48, seed: 91, c: ['#1d5f57', '#a6d98c'], ch: [[52, 55, 59, 62], [48, 55, 59, 64], [43, 50, 59, 62], [50, 54, 57, 62]], sc: [64, 67, 69, 71, 74, 76, 79] }
  ];
  let ctx, out, ear, wave, echo, noise, on = false, cur = 0, step = 0, next = 0, vol = .6, mute = false, timer, base = 0, baseStep = 0, silent = 0; // silent: the show on the first screen, plays without sound
  const subs = [], hz = m => 440 * Math.pow(2, (m - 69) / 12);
  const T = () => tracks[cur], sl = () => 60 / T().bpm / 4, total = () => T().bars * 16;
  const rnd = n => { const x = Math.sin((n + 1) * 12.9898 + T().seed * 78.233) * 43758.5453; return x - Math.floor(x); };
  function init() {
    ctx = new (window.AudioContext || window.webkitAudioContext)();
    out = ctx.createGain(); out.gain.value = 0;
    const comp = ctx.createDynamicsCompressor(); out.connect(comp).connect(ctx.destination);
    ear = ctx.createAnalyser(); ear.fftSize = 1024; comp.connect(ear); wave = new Float32Array(1024);
    echo = ctx.createDelay(1); echo.delayTime.value = .36;
    const fb = ctx.createGain(); fb.gain.value = .38; echo.connect(fb).connect(echo); echo.connect(out);
    noise = ctx.createBuffer(1, ctx.sampleRate / 10, ctx.sampleRate);
    const d = noise.getChannelData(0); for (let i = 0; i < d.length; i++) d[i] = Math.random() * 2 - 1;
  }
  let bus;
  function voice(type, f, t, a, len, g, cut, wet) {
    const o = ctx.createOscillator(), e = ctx.createGain(), l = ctx.createBiquadFilter();
    o.type = type; o.frequency.value = f; l.type = 'lowpass'; l.frequency.value = cut;
    e.gain.setValueAtTime(0, t); e.gain.linearRampToValueAtTime(g, t + a); e.gain.exponentialRampToValueAtTime(.0001, t + len);
    o.connect(l).connect(e).connect(bus); if (wet) e.connect(echo);
    o.start(t); o.stop(t + len + .05); return o;
  }
  function play(s, t) {
    const bar = Math.floor(s / 16), q = s % 16, ch = T().ch[bar % 4], len = sl() * 16;
    const quiet = bar < 4 || bar >= T().bars - 4;
    if (q === 0) ch.forEach((n, i) => { voice('triangle', hz(n), t, .5, len * 1.15, .07, 900); voice('sawtooth', hz(n) * 1.004, t, .7, len * 1.1, .018, 620 + i * 90); });
    if (!quiet && (q === 0 || q === 7 || q === 10)) voice('sine', hz(ch[0] - 12), t, .01, sl() * 4, .2, 400);
    if (rnd(s) > (quiet ? .72 : .52) && q % 2 === 0) { const n = T().sc[Math.floor(rnd(s * 3 + 1) * T().sc.length)]; voice('triangle', hz(n), t, .006, .55, .1, 2400, true); }
    if (!quiet && q % 8 === 0) { const k = voice('sine', 120, t, .003, .28, .3, 500); k.frequency.exponentialRampToValueAtTime(42, t + .16); }
    if (!quiet && q % 4 === 2) {
      const b = ctx.createBufferSource(), e = ctx.createGain(), f = ctx.createBiquadFilter();
      b.buffer = noise; f.type = 'highpass'; f.frequency.value = 7000; e.gain.setValueAtTime(.05, t); e.gain.exponentialRampToValueAtTime(.0001, t + .05);
      b.connect(f).connect(e).connect(bus); b.start(t);
    }
  }
  function pump() {
    while (next < ctx.currentTime + .25) {
      play(step, next); next += sl(); step++;
      if (step >= total()) { api.go(1); return; }
    }
  }
  function restart() { // seeking and pausing silence what is already scheduled
    if (bus) { bus.gain.setTargetAtTime(0, ctx.currentTime, .03); const old = bus; setTimeout(() => old.disconnect(), 300); }
    bus = ctx.createGain(); bus.connect(out);
    next = ctx.currentTime + .05; base = next; baseStep = step;
  }
  const say = () => subs.forEach(f => f());
  const level = () => { if (out) out.gain.setTargetAtTime(mute ? 0 : vol * vol, ctx.currentTime, .02); };
  const api = {
    tracks, get on() { return on || !!silent; }, get i() { return cur; }, get vol() { return vol; }, get mute() { return mute; },
    mime(v) { if (on || !v === !silent) return; if (!v) step = 0; silent = v ? performance.now() : 0; say(); },
    loud() { if (silent) { const t = performance.now() / 1000; return .22 + .14 * Math.sin(t * 8.8) * Math.sin(t * 2.1); } if (!on || !ear) return 0; ear.getFloatTimeDomainData(wave); let s = 0; for (const v of wave) s += v * v; return Math.min(1, Math.sqrt(s / wave.length) * 5); },
    length: () => total() * sl(),
    pos: () => silent ? step * sl() + (performance.now() - silent) / 1000 : on ? Math.max(0, Math.min(total(), baseStep + (ctx.currentTime - base) / sl())) * sl() : step * sl(),
    toggle() {
      silent = 0;
      if (on) { step = Math.floor(api.pos() / sl()); on = false; clearInterval(timer); restart(); }
      else { if (!ctx) init(); ctx.resume(); on = true; restart(); level(); pump(); timer = setInterval(pump, 80); }
      say();
    },
    go(d) { cur = (cur + d + tracks.length) % tracks.length; step = 0; if (on) restart(); say(); },
    seek(k) { step = Math.min(total() - 1, Math.floor(k * total())); if (on) restart(); say(); },
    setVol(v) { vol = Math.max(0, Math.min(1, v)); mute = false; level(); say(); },
    setMute(m) { mute = m; level(); say(); },
    listen: f => subs.push(f)
  };
  return api;
})();
