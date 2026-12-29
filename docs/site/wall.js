// Wallpaper: poured paint, drawn here once per size and theme, so opacity and blur have something to show.
(function (cv) {
  const off = document.createElement('canvas'), gl = off.getContext('webgl', { preserveDrawingBuffer: true }), g = cv.getContext('2d'), D = document.documentElement;
  const vs = 'attribute vec2 p;void main(){gl_Position=vec4(p,0.,1.);}';
  const fs = `precision highp float;uniform vec2 r;uniform float day;
float h(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float n(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h(i),h(i+vec2(1,0)),f.x),mix(h(i+vec2(0,1)),h(i+1.),f.x),f.y);}
float F(vec2 p){float a=.5,s=0.;for(int i=0;i<6;i++){s+=a*n(p);p=mat2(1.6,1.2,-1.2,1.6)*p+3.1;a*=.5;}return s;}
void main(){
 vec2 u=gl_FragCoord.xy/r,p=(gl_FragCoord.xy-.5*r)/r.y;p=mat2(.82,.57,-.57,.82)*p*2.1+vec2(7.3,2.6);
 vec2 q=vec2(F(p),F(p+vec2(5.2,1.3))),w=vec2(F(p+3.4*q+vec2(1.7,9.2)),F(p+3.4*q+vec2(8.3,2.8)));
 float f=F(p+3.1*w),e=F(p*vec2(3.,14.)+9.*w),a=u.x+.42*(q.x-.5)+.3*(w.y-.5);
 vec3 teal=vec3(.13,.34,.36),fog=vec3(.62,.67,.68),cream=vec3(.95,.84,.66),org=vec3(.95,.42,.10),red=vec3(.78,.10,.07),plum=vec3(.27,.08,.24),blue=vec3(.30,.40,.66);
 vec3 c=mix(teal,fog,smoothstep(.3,.72,f+.25*(w.x-.5)));
 float m=smoothstep(.18,.42,a)*(1.-smoothstep(.74,.98,a));
 vec3 v=mix(plum,red,smoothstep(.26,.48,f));v=mix(v,org,smoothstep(.44,.62,f+.3*(w.x-.45)));v=mix(v,cream,smoothstep(.62,.8,f+.35*(q.y-.4)));
 c=mix(c,v,m);c=mix(c,blue,.55*smoothstep(.56,.74,w.y)*(1.-smoothstep(.5,.66,f)));
 c*=.72+.62*smoothstep(.2,.8,e);c+=.06*(e-.5);
 c=mix(c*.86,mix(vec3(dot(c,vec3(.3,.59,.11))),c,.62)*.42+.6,day);
 gl_FragColor=vec4(clamp(c,0.,1.),1.);}`;
  let ur, ud;
  if (gl) {
    const s = gl.createProgram(); [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]].forEach(([t, src]) => { const o = gl.createShader(t); gl.shaderSource(o, src); gl.compileShader(o); gl.attachShader(s, o); });
    gl.linkProgram(s); gl.useProgram(s); gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer()); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);
    gl.enableVertexAttribArray(0); gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0); ur = gl.getUniformLocation(s, 'r'); ud = gl.getUniformLocation(s, 'day');
  }
  let was = '';
  function draw() {
    const b = cv.getBoundingClientRect(), k = Math.min(devicePixelRatio || 1, 2560 / b.width), w = Math.max(1, Math.round(b.width * k)), h = Math.max(1, Math.round(b.height * k)), day = D.dataset.theme === 'light' ? 1 : 0, key = [w, h, day].join();
    if (key === was || !b.width) return; was = key; cv.width = w; cv.height = h;
    if (!gl) { const s = g.createLinearGradient(0, 0, w, h); (day ? ['#dfe7ea', '#f1d9c4', '#d9c3cf'] : ['#24494c', '#b4401c', '#43203f']).forEach((c, i) => s.addColorStop(i / 2, c)); g.fillStyle = s; g.fillRect(0, 0, w, h); return; }
    off.width = w; off.height = h; gl.viewport(0, 0, w, h); gl.uniform2f(ur, w, h); gl.uniform1f(ud, day); gl.drawArrays(gl.TRIANGLES, 0, 3); g.drawImage(off, 0, 0);
  }
  new ResizeObserver(draw).observe(cv);
  new MutationObserver(draw).observe(D, { attributeFilter: ['data-theme'] });
  draw();
})(document.getElementById('wall'));
