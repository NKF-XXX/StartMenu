// Wallpaper: slow folded sheets, drawn here, so opacity and blur have something to show.
(function (cv) {
  const g = cv.getContext('2d');
  const still = matchMedia('(prefers-reduced-motion: reduce)');
  const themes = {
    dark: { sky: ['#0b1118', '#13212e'], top: [104, 160, 204], low: [13, 32, 54], rim: 'rgba(190,222,244,.5)' },
    light: { sky: ['#e9eff2', '#cfdde5'], top: [226, 238, 244], low: [104, 148, 182], rim: 'rgba(255,255,255,.9)' }
  };
  let w = 0, h = 0, seen = true, last = 0, t = 40;
  function size() {
    const r = cv.getBoundingClientRect(), k = Math.min(1, 1800 / r.width);
    w = cv.width = Math.max(1, Math.round(r.width * k)); h = cv.height = Math.max(1, Math.round(r.height * k));
    draw();
  }
  const mix = (a, b, k) => a.map((v, i) => Math.round(v + (b[i] - v) * k));
  const css = c => 'rgb(' + c.join(',') + ')';
  function draw() {
    if (!w || !h) return;
    const c = themes[document.documentElement.dataset.theme] || themes.dark;
    let s = g.createLinearGradient(0, 0, 0, h);
    s.addColorStop(0, c.sky[0]); s.addColorStop(1, c.sky[1]);
    g.fillStyle = s; g.fillRect(0, 0, w, h);
    const N = 9;
    for (let i = 0; i < N; i++) {
      const p = i / (N - 1), pts = [];
      for (let x = -20; x <= w + 20; x += 14) {
        const u = x / w;
        const y = h * (.34 + p * .6)
          + h * .16 * Math.sin(u * (2.1 + p * 1.3) + i * .62 + t * .05)
          + h * .055 * Math.sin(u * 6.2 - i * .9 - t * .08)
          - h * .3 * (u - .35) * (1 - p * .7);
        pts.push([x, y]);
      }
      const path = new Path2D();
      pts.forEach((q, n) => n ? path.lineTo(q[0], q[1]) : path.moveTo(q[0], q[1]));
      const fill = new Path2D(path); fill.lineTo(w + 20, h + 20); fill.lineTo(-20, h + 20); fill.closePath();
      const y0 = Math.min(...pts.map(q => q[1])), f = g.createLinearGradient(w * .3, y0, w * .46, y0 + h * .62);
      const top = mix(c.low, c.top, .62 + .38 * Math.sin(i * 1.7 + 1));
      f.addColorStop(0, css(top)); f.addColorStop(.3, css(mix(top, c.low, .38))); f.addColorStop(.62, css(mix(top, c.low, .8))); f.addColorStop(1, css(c.low));
      g.fillStyle = f; g.fill(fill);
      g.strokeStyle = c.rim; g.lineWidth = 1; g.globalAlpha = .3 + .3 * p; g.stroke(path);
      g.globalAlpha = .1 + .08 * p; for (let n = 1; n < 6; n++) { g.translate(0, h * .013); g.stroke(path); } g.setTransform(1, 0, 0, 1, 0, 0); g.globalAlpha = 1;
    }
  }
  function tick(now) {
    if (seen && !still.matches && !document.hidden && now - last > 40) { t += Math.min(.1, (now - last) / 1000) * 3; last = now; draw(); }
    requestAnimationFrame(tick);
  }
  new IntersectionObserver(e => { seen = e[0].isIntersecting; }).observe(cv);
  new ResizeObserver(size).observe(cv);
  new MutationObserver(draw).observe(document.documentElement, { attributeFilter: ['data-theme'] });
  requestAnimationFrame(tick);
})(document.getElementById('wall'));
