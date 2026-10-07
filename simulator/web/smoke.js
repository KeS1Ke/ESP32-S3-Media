/* sim.html 冒烟测试（无浏览器）。
 *
 * 用最小 DOM 桩在 Node 里真跑一遍页面里的脚本，验证五件事：
 *   1) 脚本加载不抛错，静态上确实是单文件、无外部资源、有 image-rendering: pixelated；
 *   2) 给一帧（240×320 竖屏，序列不写死）能算出正确的 Uint32Array 像素，且换姿态后
 *      画布尺寸跟着帧头变（320×240）——证明 320×240 没写死在代码里；
 *   3) 指针事件会发出 'down x y' / 'move x y' / 'up' 形式的 POST /event 请求，
 *      并夹到设备范围内；
 *   4) 请求失败只写状态行、不弹窗、不停止轮询；上一请求未返回时不会再发下一个；
 *   5) 轮询按屏幕原生帧率（60 Hz，16ms）走，并带上一次拿到的 ETag 作 If-None-Match，
 *      服务端回 304 时不重画、不报错。
 *
 * 用法：node smoke.js [sim.html 路径]
 */
'use strict';
const fs = require('fs');
const vm = require('vm');
const path = require('path');

const htmlPath = process.argv[2] || path.join(__dirname, 'sim.html');
const html = fs.readFileSync(htmlPath, 'utf8');

let failures = 0;
function ok(cond, label, extra) {
  if (cond) { console.log('  PASS  ' + label + (extra ? '   [' + extra + ']' : '')); }
  else { failures++; console.log('  FAIL  ' + label + (extra ? '   [' + extra + ']' : '')); }
}
/* 异步里漏出来的错误必须变成显式失败，而不是悄悄过去 */
process.on('unhandledRejection', r => { failures++; console.log('  FAIL  未处理的 promise 拒绝: ' + r); });
process.on('uncaughtException', e => { failures++; console.log('  FAIL  未捕获异常: ' + (e && e.stack || e)); });

/* ============================ 1. 静态检查 ============================ */
console.log('# 静态检查  ' + htmlPath);
const blocks = [...html.matchAll(/<script\b([^>]*)>([\s\S]*?)<\/script>/gi)];
ok(blocks.length === 1, '只有一个内联 <script>', 'count=' + blocks.length);
ok(blocks.every(m => !/\bsrc\s*=/i.test(m[1])), 'script 标签没有 src');
ok(!/<link\b/i.test(html), '没有 <link>（不引外部 CSS/字体）');
ok(!/@import/i.test(html), '没有 CSS @import');
const urls = [...html.matchAll(/\b(?:src|href)\s*=\s*["']([^"']*)["']/gi)].map(m => m[1]);
const ext = urls.filter(u => /^(?:[a-z][a-z0-9+.-]*:)?\/\//i.test(u));
ok(ext.length === 0, '没有外部 URL 引用', urls.join(' ') || '(无)');
ok(/image-rendering\s*:\s*pixelated/.test(html), 'CSS 有 image-rendering: pixelated');
ok(!/\balert\s*\(/.test(html), '页面里没有 alert（错误只写状态行）');

const src = blocks[0][2];
ok(/cache:\s*'no-store'/.test(src), "轮询带 cache: 'no-store'");
ok(!/\/state/.test(src), '页面不轮询 /state');

/* ============================ 2. 最小 DOM ============================ */
function mkClassList() {
  const set = new Set();
  return {
    add: (...c) => c.forEach(x => set.add(x)),
    remove: (...c) => c.forEach(x => set.delete(x)),
    contains: c => set.has(c),
    toggle(c, f) { const on = f === undefined ? !set.has(c) : !!f; on ? set.add(c) : set.delete(c); return on; },
  };
}
const putCalls = [];
function mkCtx(el) {
  return {
    canvas: el,
    imageSmoothingEnabled: true,
    createImageData(w, h) { return { width: w, height: h, data: new Uint8ClampedArray(w * h * 4) }; },
    putImageData(img, x, y) { putCalls.push({ img, x, y, canvasW: el.width, canvasH: el.height }); },
    drawImage() {}, fillRect() {}, clearRect() {},
  };
}
function mkEl(tag, id) {
  const el = {
    tagName: String(tag || 'div').toUpperCase(), id: id || '',
    attrs: Object.create(null), style: {}, dataset: {}, children: [],
    listeners: Object.create(null), textContent: '',
    clientWidth: 420, clientHeight: 700, width: 320, height: 240, _rect: null,
    addEventListener(t, fn) { (this.listeners[t] || (this.listeners[t] = [])).push(fn); },
    removeEventListener() {},
    dispatch(t, ev) { (this.listeners[t] || []).slice().forEach(fn => fn(ev)); },
    setAttribute(k, v) { this.attrs[k] = String(v); },
    getAttribute(k) { return Object.prototype.hasOwnProperty.call(this.attrs, k) ? this.attrs[k] : null; },
    appendChild(c) { this.children.push(c); return c; },
    append(...cs) { cs.forEach(c => this.children.push(c)); },
    setPointerCapture() {}, releasePointerCapture() {},
    getBoundingClientRect() {
      return this._rect || { left: 0, top: 0, width: this.clientWidth, height: this.clientHeight };
    },
  };
  el.classList = mkClassList();
  if (String(tag).toLowerCase() === 'canvas') { el._ctx = mkCtx(el); el.getContext = () => el._ctx; }
  return el;
}

const byId = Object.create(null);
const canvasEl = mkEl('canvas', 'screen');
byId.screen = canvasEl;
const orientBtns = [0, 1, 2, 3].map(i => {
  const b = mkEl('button');
  b.attrs['data-orient'] = String(i);
  return b;
});
const documentStub = {
  body: mkEl('body'),
  getElementById(id) { return byId[id] || (byId[id] = mkEl('div', id)); },
  createElement(tag) { return mkEl(tag); },
  querySelectorAll(sel) { return /data-orient/.test(sel) ? orientBtns : []; },
  addEventListener() {},
};

/* ---------------- fetch 桩：GET 发帧，POST 记账 ---------------- */
const posts = [];
const gets = [];                 // { url, headers }：headers 用来验条件请求
const intervals = [];
const winListeners = Object.create(null);
let frameQueue = [];
let mode = 'serve';              // serve | reject | stall | 304
let etagValue = '';              // 200 响应里带的 ETag（空字符串 = 不带）
let pendingResolve = null;
let clock = 1000;

const ab = bytes => { const a = new ArrayBuffer(bytes.length); new Uint8Array(a).set(bytes); return a; };
const etagHeader = () => ({ get: k => (String(k).toLowerCase() === 'etag' && etagValue ? etagValue : null) });
function fetchStub(url, opts) {
  opts = opts || {};
  if (String(opts.method || 'GET').toUpperCase() === 'POST') {
    posts.push({ url, body: String(opts.body), headers: opts.headers || {} });
    return Promise.resolve({ ok: true, status: 204, arrayBuffer: () => Promise.resolve(new ArrayBuffer(0)) });
  }
  gets.push({ url, headers: opts.headers || null });
  if (mode === 'reject') { return Promise.reject(new Error('stub: 连接被拒绝')); }
  if (mode === '304') {
    return Promise.resolve({ ok: true, status: 304, headers: etagHeader(), arrayBuffer: () => Promise.resolve(new ArrayBuffer(0)) });
  }
  if (mode === 'stall') {
    return new Promise(res => {
      pendingResolve = () => res({ ok: false, status: 404, arrayBuffer: () => Promise.resolve(new ArrayBuffer(0)) });
    });
  }
  const frame = frameQueue.length ? frameQueue.shift() : null;
  if (!frame) {
    return Promise.resolve({ ok: false, status: 404, statusText: 'Not Found', arrayBuffer: () => Promise.resolve(new ArrayBuffer(0)) });
  }
  return Promise.resolve({ ok: true, status: 200, headers: etagHeader(), arrayBuffer: () => Promise.resolve(frame) });
}

const sandbox = {
  console,
  document: documentStub,
  fetch: fetchStub,
  performance: { now: () => clock },
  setTimeout: (fn) => { fn(); return 0; },
  clearTimeout() {},
  setInterval(fn, ms) { intervals.push({ fn, ms }); return intervals.length; },
  clearInterval() {},
  requestAnimationFrame(cb) { return 1; },
  cancelAnimationFrame() {},
  addEventListener(t, fn) { (winListeners[t] || (winListeners[t] = [])).push(fn); },
  removeEventListener() {},
  innerWidth: 420, innerHeight: 820, devicePixelRatio: 1,
  location: { href: 'http://127.0.0.1:8731/' },
  navigator: { userAgent: 'smoke-stub' },
};
sandbox.window = sandbox;
const state = () => ({ status: byId.status ? byId.status.textContent : '' });
const tick = () => intervals.forEach(iv => iv.fn());
const flush = async (n = 10) => { for (let i = 0; i < n; i++) { await new Promise(r => setImmediate(r)); } };

/* ============================ 3. 造帧 ============================ */
const KNOWN = [
  [0xF800, 0xff0000ff, '红'], [0x07E0, 0xff00ff00, '绿'], [0x001F, 0xffff0000, '蓝'],
  [0xFFFF, 0xffffffff, '白'], [0x0000, 0xff000000, '黑'],
];
function expectPixel(v) {                       // 与 spike_main.c 同口径的独立复算
  const r = (v >>> 11) & 0x1f, g = (v >>> 5) & 0x3f, b = v & 0x1f;
  return (0xff000000 | (((b << 3) | (b >>> 2)) << 16) | (((g << 2) | (g >>> 4)) << 8) | ((r << 3) | (r >>> 2))) >>> 0;
}
const pack565 = (r5, g6, b5) => ((r5 & 31) << 11) | ((g6 & 63) << 5) | (b5 & 31);
function buildFrame(w, h, seq, page, orient, flags, mode, pixel) {
  const buf = Buffer.alloc(32 + w * h * 2);
  buf.write('BX3F', 0, 'latin1');
  buf.writeUInt32LE(w, 4); buf.writeUInt32LE(h, 8); buf.writeUInt32LE(seq, 12);
  buf.writeUInt32LE(page, 16); buf.writeUInt32LE(orient, 20);
  buf.writeUInt32LE(flags, 24); buf.writeUInt32LE(mode, 28);
  for (let i = 0; i < w * h; i++) { buf.writeUInt16LE(pixel(i) & 0xffff, 32 + i * 2); }
  return ab(buf);
}
const WA = 240, HA = 320;                       // 竖屏（故意不是 320×240）
const pixelA = i => (i < KNOWN.length) ? KNOWN[i][0]
  : pack565((i * 11) % 32, (i * 3) % 64, (i * 7) % 32);
const WB = 320, HB = 240;                       // 横屏
const pixelB = i => pack565((i * 17) % 32, (i * 13) % 64, (i * 5) % 32);

/* ============================ 4. 加载脚本 ============================ */
console.log('# 跑页面脚本（最小 DOM 桩）');
frameQueue.push(buildFrame(WA, HA, 7, 1 /*home*/, 1 /*portrait*/, 3, 2 /*text*/, pixelA));
try {
  vm.runInNewContext(src, sandbox, { filename: 'sim.html<script>' });
  ok(true, '脚本加载且首帧同步流程无异常');
} catch (e) {
  ok(false, '脚本加载抛错', e && e.stack);
}

(async () => {
  await flush(12);

  /* ---- 第一帧：竖屏 240×320 ---- */
  console.log('# 帧解析 / 像素 / 画布');
  ok(putCalls.length === 1, '第一帧画了一次', 'putImageData×' + putCalls.length);
  const put = putCalls[0];
  ok(put && put.canvasW === WA && put.canvasH === HA,
    'canvas 后备缓冲 = 帧头尺寸 240×320（没写死 320×240）',
    put ? put.canvasW + '×' + put.canvasH : 'n/a');

  const cssW = parseFloat(canvasEl.style.width), cssH = parseFloat(canvasEl.style.height);
  ok(cssW > WA && cssW <= 2 * WA && Math.abs(cssW / cssH - WA / HA) < 0.01,
    'CSS 等比放大且 ≤2×', cssW + 'px × ' + cssH + 'px');

  const dst = new Uint32Array(put.img.data.buffer);
  let mism = 0, firstBad = -1;
  for (let i = 0; i < WA * HA; i++) {
    if (dst[i] !== expectPixel(pixelA(i))) { mism++; if (firstBad < 0) firstBad = i; }
  }
  ok(mism === 0, '全部 ' + (WA * HA) + ' 个像素 RGB565→ABGR 正确',
    mism ? mism + ' 处不符，首个 #' + firstBad : '逐像素复算一致');
  KNOWN.forEach(([v, exp, name], i) => {
    ok(dst[i] === exp, '已知色 #' + i + ' ' + name + ' 0x' + v.toString(16) + ' → 0x' + exp.toString(16),
      '得到 0x' + dst[i].toString(16).padStart(8, '0'));
  });

  const st = state().status;
  ok(/seq 7/.test(st) && /页面 home/.test(st) && /图库 text/.test(st) && /fps/.test(st),
    '状态行含 seq / 页面 / 图库 / FPS', st);

  /* ---- 指针事件 → down / move / up ---- */
  console.log('# 指针事件 → POST /event');
  // 指针坐标按 canvas 的 CSS 矩形等比换算。这里给一个整数 2× 的矩形，
  // 免得 floor() 在 .5 边界上受浮点噪声影响（页面行为本身与矩形取值无关）。
  canvasEl._rect = { left: 10, top: 20, width: WA * 2, height: HA * 2 };
  const at = (dx, dy) => ({ clientX: 10 + dx * 2, clientY: 20 + dy * 2, pointerId: 1, preventDefault() {} });

  const n0 = posts.length;
  canvasEl.dispatch('pointerdown', at(120, 80));
  await flush(3);
  ok(posts.length === n0 + 1 && posts[n0].url === '/event' && posts[n0].body === 'down 120 80',
    'pointerdown → POST /event "down 120 80"', JSON.stringify(posts[n0] && posts[n0].body));

  canvasEl.dispatch('pointermove', at(121, 81));
  await flush(3);
  ok(posts[n0 + 1] && posts[n0 + 1].body === 'move 121 81', 'pointermove → "move 121 81"',
    JSON.stringify(posts[n0 + 1] && posts[n0 + 1].body));

  canvasEl.dispatch('pointermove', { clientX: 99999, clientY: -99999, pointerId: 1, preventDefault() {} });
  await flush(3);
  ok(posts[n0 + 2] && posts[n0 + 2].body === 'move 239 0', '越界坐标夹到 [0,w-1]×[0,h-1] → "move 239 0"',
    JSON.stringify(posts[n0 + 2] && posts[n0 + 2].body));

  const nBefore = posts.length;
  (winListeners.pointerup || []).forEach(fn => fn({ pointerId: 1 }));
  await flush(3);
  ok(posts.length === nBefore + 1 && posts[nBefore].body === 'up', 'pointerup（window）→ "up"',
    JSON.stringify(posts[nBefore] && posts[nBefore].body));

  canvasEl.dispatch('pointermove', at(50, 50));      // 没按下时的移动不该发命令
  await flush(3);
  ok(posts.length === nBefore + 1, '未按下时的 pointermove 不发命令');

  /* ---- 工具条 ---- */
  console.log('# 工具条');
  orientBtns[3].dispatch('click', {});
  await flush(3);
  const lastPost = posts[posts.length - 1];
  ok(lastPost.url === '/event' && lastPost.body === 'orient 3', '姿态按钮 → "orient 3"', JSON.stringify(lastPost.body));
  byId.restart.dispatch('click', {});
  await flush(3);
  ok(posts.some(p => p.url === '/restart'), '重启按钮 → POST /restart');
  ok(intervals.length === 1 && intervals[0].ms <= 20 && intervals[0].ms >= 10,
    '轮询间隔按屏幕 60 Hz 设成 16ms（10~20ms）', 'ms=' + (intervals[0] && intervals[0].ms));

  /* ---- 失败路径：不弹窗、不停轮询 ---- */
  console.log('# 失败路径 / 不堆积');
  mode = 'reject';
  let before = gets.length;
  tick();
  await flush(4);
  ok(gets.length === before + 1, '请求失败后仍在继续轮询', 'GET +' + (gets.length - before));
  ok(/帧请求失败/.test(state().status), '错误显示在状态行', JSON.stringify(state().status));

  mode = 'stall';
  before = gets.length;
  tick(); tick(); tick();
  await flush(3);
  ok(gets.length === before + 1, '上一请求未返回时不再发下一个', 'GET +' + (gets.length - before));
  if (pendingResolve) { pendingResolve(); }
  await flush(4);

  /* ---- 换姿态：320×240，画布跟着变 ---- */
  console.log('# 姿态切换 320×240');
  mode = 'serve';
  frameQueue.push(buildFrame(WB, HB, 8, 2 /*gallery*/, 0 /*landscape*/, 3, 1 /*video*/, pixelB));
  const puts0 = putCalls.length;
  tick();
  await flush(8);
  const put2 = putCalls[putCalls.length - 1];
  ok(putCalls.length === puts0 + 1 && put2.canvasW === WB && put2.canvasH === HB,
    '画布随帧头变成 320×240', put2 ? put2.canvasW + '×' + put2.canvasH : 'n/a');
  const dst2 = new Uint32Array(put2.img.data.buffer);
  let mism2 = 0;
  for (let i = 0; i < WB * HB; i++) { if (dst2[i] !== expectPixel(pixelB(i))) { mism2++; } }
  ok(mism2 === 0, '横屏帧 ' + (WB * HB) + ' 像素同样正确', mism2 ? mism2 + ' 处不符' : '');
  ok(orientBtns[0].classList.contains('on') && !orientBtns[1].classList.contains('on'),
    '姿态按钮高亮跟随帧头 orientation=0');
  const st2 = state().status;
  ok(/seq 8/.test(st2) && /页面 gallery/.test(st2) && /图库 video/.test(st2), '状态行跟随新帧', st2);

  /* ---- seq 去重 ---- */
  const puts1 = putCalls.length;
  frameQueue.push(buildFrame(WB, HB, 8, 2, 0, 3, 1, pixelB));
  tick();
  await flush(6);
  ok(putCalls.length === puts1, 'seq 不变的重复帧不重画', 'putImageData 仍是 ' + putCalls.length + ' 次');

  /* ---- 条件请求：ETag → If-None-Match → 304 ---- */
  console.log('# 条件请求 / 304');
  etagValue = '"9-153632-123456"';
  frameQueue.push(buildFrame(WB, HB, 9, 2 /*gallery*/, 0, 3, 1 /*video*/, pixelB));
  const puts2 = putCalls.length;
  tick();
  await flush(8);
  ok(putCalls.length === puts2 + 1, '带 ETag 的新帧照常重画', 'putImageData ' + putCalls.length + ' 次');

  mode = '304';
  const before304 = putCalls.length;
  const gets0 = gets.length;
  tick();
  await flush(8);
  ok(gets.length === gets0 + 1 && gets[gets0].headers && gets[gets0].headers['If-None-Match'] === etagValue,
    '把上次的 ETag 作为 If-None-Match 发回',
    JSON.stringify(gets[gets0] && gets[gets0].headers));
  ok(putCalls.length === before304, '304 不重画', 'putImageData 仍是 ' + putCalls.length + ' 次');
  ok(!/⚠/.test(state().status) && /seq 9/.test(state().status), '304 不算错误、状态行保持', state().status);
  mode = 'serve';

  console.log('');
  console.log(failures ? ('== 冒烟测试失败：' + failures + ' 项 ==') : '== 冒烟测试全部通过 ==');
  process.exit(failures ? 2 : 0);
})();
