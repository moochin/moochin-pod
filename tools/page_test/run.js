// Usage: (cd tools/page_test && npm install) && node tools/page_test/run.js data/index.html <screenshot-dir>
// Fake hub: serves data/index.html and a WebSocket that sends canned states.
// Drives the page with Playwright at iPhone size and screenshots each screen.
const http = require('http'), fs = require('fs'), path = require('path');
const { WebSocketServer } = require('ws');
const { chromium, devices } = require('playwright');
const page_html = fs.readFileSync(process.argv[2]);
const out = process.argv[3];
const received = [];

const base = {
  t: 'state', phase: 'idle', countdown: 3, drill: 0, seconds: 30, secondsOptions: [20, 30, 45, 60],
  drills: [
    { name: 'Reaction', desc: 'Hit the pod that lights. Random gaps, never the same pod twice.', metric: 'avg', decoys: false },
    { name: 'Sprint', desc: 'As many hits as you can. Next pod lights straight away.', metric: 'hits', decoys: false },
    { name: 'Sequence', desc: 'Pods light in order 1, 2, 3... for circuits.', metric: 'hits', decoys: false },
    { name: 'Colour call', desc: 'Green and red light together. Hit green. Red is a decoy.', metric: 'avg', decoys: true },
    { name: 'Left / right', desc: 'Blue = hit the left pod, yellow = hit the right pod.', metric: 'avg', decoys: true },
    { name: 'Beep test', desc: '20 m shuttles between two pods. Beat the beep; it gets faster every level.', metric: 'beep', minPods: 2, decoys: false },
    { name: 'Territory', desc: 'Red v blue. Tap a pod to steal it. A point for every second you hold each pod.', metric: 'territory', minPods: 2, decoys: false },
    { name: 'Last pod standing', desc: 'Tap the flashing pod in time or it goes out for good. It gets faster. How long can you last?', metric: 'lasted', minPods: 2, decoys: false },
    { name: 'Feet then hit', desc: 'Quick feet, then tackle the bag. Last pod blue = left shoulder, red = right. Get up and tap the start pod.', metric: 'tackle', minPods: 3, decoys: false }],
  leftMask: 3,
  version: 'v1.0.0',
  settings: { sound: true, bright: 2, autoOff: 15, autoOffOptions: [5, 10, 15, 30, 0], pods: 4, demo: false },
  player: 0, players: ['Sam', 'Dad', 'Player 3', 'Player 4'],
  pods: [['#ff3b30', 'connected'], ['#34c759', 'connected'], ['#0a84ff', 'searching'], ['#ffb400', 'connected']]
    .map(([c, st], i) => ({ n: i + 1, c, st })),
  demo: false,
};
let state = { ...base };
const srv = http.createServer((req, res) => {
  if (req.url === '/api/update' && req.method === 'POST') {
    let n = 0;
    req.on('data', (c) => { n += c.length; });
    return req.on('end', () => { received.push({ cmd: 'upload', bytes: n }); res.end('Updated. The hub is restarting.'); });
  }
  if (req.url.startsWith('/api/history')) {
    res.setHeader('content-type', 'application/json');
    const sessions = [];
    for (let i = 0; i < 12; i++) sessions.push({ id: 40 - i, time: `2026-11-${String(27 - i).padStart(2, '0')} 17:${10 + i}`, player: 0,
      drill: i % 4 === 1 ? 5 : i % 3 === 0 ? 3 : 0, sec: 30, hits: 20 + (i % 5), misses: i % 3, mistakes: i % 3 === 0 ? 2 : 0,
      avg: 420 + i * 9 + (i % 2) * 25, best: 280 + i * 3, aborted: i === 4, pb: i === 0, demo: i === 7 });
    sessions.unshift({ id: 43, time: '2026-11-28 17:20', player: 0, drill: 6, sec: 60, hits: 131, misses: 109, mistakes: 0, avg: 0, best: 0, dur: 60000, aborted: false, pb: false, demo: false });
    for (let i = 0; i < 2; i++) sessions.unshift({ id: 44 + i, time: `2026-11-28 17:3${i}`, player: 0, drill: 7, sec: 0, hits: 21 + i, misses: 4, mistakes: 0, avg: 900, best: 610, dur: 41250 + i * 6100, aborted: false, pb: i === 1, demo: false });
    for (let i = 0; i < 2; i++) sessions.unshift({ id: 46 + i, time: `2026-11-28 17:4${i}`, player: 0, drill: 8, sec: 0, hits: 12 - i, misses: i, mistakes: 0, avg: 4600, best: 3900, dur: 300000, feet: 840 - i * 60, left: 4300, right: 4900, aborted: false, pb: i === 1, demo: false });
    return res.end(JSON.stringify({ sessions }));
  }
  if (req.url === '/api/status') {
    res.setHeader('content-type', 'application/json');
    return res.end(JSON.stringify({ up: 754000, heap: 98304, minHeap: 81920, pods: [{ n: 1, st: 'connected', rssi: -61, drops: 0 }] }));
  }
  res.setHeader('content-type', 'text/html'); res.end(page_html);
});
const wss = new WebSocketServer({ server: srv, path: '/ws' });
const socks = new Set();
wss.on('connection', (s) => { socks.add(s); s.send(JSON.stringify(state)); s.on('message', (m) => received.push(JSON.parse(m))); });
const push = (st) => { state = st; for (const s of socks) s.send(JSON.stringify(st)); };

srv.listen(0, async () => {
  const url = `http://127.0.0.1:${srv.address().port}/`;
  const browser = await chromium.launch();
  for (const scheme of ['light', 'dark']) {
    const ctx = await browser.newContext({ ...devices['iPhone 13'], colorScheme: scheme });
    const p = await ctx.newPage();
    const errors = [];
    p.on('pageerror', (e) => errors.push(e.message));
    p.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
    push({ ...base });
    await p.goto(url); await p.waitForTimeout(400);
    await p.screenshot({ path: `${out}/1-home-${scheme}.png`, fullPage: true });
    if (scheme === 'light') {
      await p.click('#startBtn'); await p.click('[data-drill="1"]'); await p.click('[data-sec="45"]'); await p.click('[data-pod="0"]');
    }
    push({ ...base, phase: 'countdown', countdown: 2 }); await p.waitForTimeout(200);
    await p.screenshot({ path: `${out}/2-countdown-${scheme}.png` });
    push({ ...base, phase: 'running', run: { hits: 14, misses: 2, lastMs: 412, avgMs: 488, remainingMs: 12000, durationMs: 30000, lit: 1 } });
    await p.waitForTimeout(600);
    await p.screenshot({ path: `${out}/3-running-${scheme}.png` });
    if (scheme === 'light') await p.click('#stopBtn');
    push({ ...base, phase: 'finished', result: { hits: 23, misses: 2, wrong: 1, avgMs: 451, bestMs: 298, worstMs: 802, aborted: false, pb: true,
      pods: [{ hits: 7, misses: 0, avgMs: 430, bestMs: 298 }, { hits: 6, misses: 1, avgMs: 470, bestMs: 350 }, { hits: 0, misses: 0, avgMs: 0, bestMs: 0 }, { hits: 10, misses: 1, avgMs: 455, bestMs: 320 }] } });
    await p.waitForTimeout(200);
    await p.screenshot({ path: `${out}/4-results-${scheme}.png`, fullPage: true });
    if (scheme === 'light') { await p.click('#repeatBtn'); await p.click('#doneBtn'); }
    // Colour call results (wrong-pod column) and left/right home
    push({ ...base, drill: 3, phase: 'finished', result: { hits: 18, misses: 1, mistakes: 3, avgMs: 512, bestMs: 344, worstMs: 900, aborted: false, pb: false,
      pods: [{ hits: 5, misses: 0, mistakes: 1, avgMs: 500, bestMs: 344 }, { hits: 4, misses: 1, mistakes: 0, avgMs: 530, bestMs: 400 }, { hits: 0, misses: 0, mistakes: 0, avgMs: 0, bestMs: 0 }, { hits: 9, misses: 0, mistakes: 2, avgMs: 505, bestMs: 360 }] } });
    await p.waitForTimeout(200);
    await p.screenshot({ path: `${out}/8-results-colourcall-${scheme}.png`, fullPage: true });
    push({ ...base, drill: 4 }); await p.waitForTimeout(200);
    await p.screenshot({ path: `${out}/9-home-leftright-${scheme}.png` });
    if (scheme === 'light') { p.once('dialog', (d) => d.accept()); await p.click('#groupsBtn'); }
    await p.click('#historyBtn'); await p.waitForTimeout(500);
    await p.screenshot({ path: `${out}/10-history-${scheme}.png`, fullPage: true });
    await p.click('[data-hdrill="3"]'); await p.waitForTimeout(200);
    await p.screenshot({ path: `${out}/11-history-colourcall-${scheme}.png` });
    await p.click('#histBack'); await p.waitForTimeout(200);
    push({ ...base }); await p.waitForTimeout(200);
    // Beep test: home with the two start buttons, running, results, history
    push({ ...base, drill: 5 }); await p.waitForTimeout(200);
    await p.screenshot({ path: `${out}/13-beep-home-${scheme}.png`, fullPage: true });
    if (scheme === 'light') { await p.click('#beepTapBtn'); await p.click('#beepGroupBtn'); }
    push({ ...base, drill: 5, phase: 'running', run: { hits: 30, misses: 1, lastMs: 0, avgMs: 0, remainingMs: 0, durationMs: 0, lit: 1,
      beep: true, taps: true, level: 5, shuttle: 4, shuttles: 9, kmh10: 105, shuttleLeftMs: 3000, shuttleMs: 6857, reached: false, metres: 660 } });
    await p.waitForTimeout(400);
    await p.screenshot({ path: `${out}/14-beep-running-${scheme}.png` });
    push({ ...base, drill: 5, phase: 'finished', result: { hits: 65, misses: 2, mistakes: 0, avgMs: 0, bestMs: 0, worstMs: 0, aborted: false, pb: true,
      beep: true, taps: true, level: 8, shuttle: 4, metres: 1300, pods: [] } });
    await p.waitForTimeout(200);
    await p.screenshot({ path: `${out}/15-beep-results-${scheme}.png` });
    push({ ...base, drill: 5 }); await p.waitForTimeout(200);
    await p.click('#historyBtn'); await p.waitForTimeout(400);
    await p.click('[data-hdrill="5"]'); await p.waitForTimeout(200);
    await p.screenshot({ path: `${out}/16-beep-history-${scheme}.png` });
    await p.click('#histBack'); await p.waitForTimeout(200);
    // Territory and Last pod standing: home, running, results, history
    const shot = (n) => p.screenshot({ path: `${out}/${n}-${scheme}.png`, fullPage: true });
    push({ ...base, drill: 6, seconds: 60, secondsOptions: [30, 45, 60, 90, 120] }); await p.waitForTimeout(200);
    await shot('17-territory-home');
    if (scheme === 'light') { await p.click('[data-sec="90"]'); await p.click('#startBtn'); }
    push({ ...base, drill: 6, phase: 'running', run: { game: 'territory', hits: 0, misses: 0, lastMs: 0, avgMs: 0, remainingMs: 21000, durationMs: 60000, lit: -1,
      red: 131, blue: 109, redSteals: 9, blueSteals: 8, redPods: 5, inPlay: 15 } });
    await p.waitForTimeout(400); await shot('18-territory-running');
    if (await p.evaluate(() => document.documentElement.scrollWidth > window.innerWidth)) errors.push('Territory score too wide');
    push({ ...base, drill: 6, phase: 'finished', result: { game: 'territory', hits: 131, misses: 109, red: 131, blue: 109, redSteals: 14, blueSteals: 12, aborted: false, pb: false, pods: [] } });
    await p.waitForTimeout(200); await shot('19-territory-results');
    push({ ...base, drill: 7, phase: 'running', run: { game: 'lastpod', hits: 11, misses: 1, lastMs: 1240, avgMs: 1400, remainingMs: 0, durationMs: 0, lit: 1,
      elapsedMs: 28400, podsLeft: 3, inPlay: 7, callLeftMs: 1900, limitMs: 2400 } });
    await p.waitForTimeout(400); await shot('20-lastpod-running');
    push({ ...base, drill: 7, phase: 'finished', result: { game: 'lastpod', hits: 22, misses: 4, avgMs: 905, bestMs: 610, lastedMs: 47350, aborted: false, pb: true, pods: [] } });
    await p.waitForTimeout(200); await shot('21-lastpod-results');
    push({ ...base, drill: 7 }); await p.waitForTimeout(200);
    if (await p.isVisible('#lengths')) errors.push('Last pod standing should have no length');
    await p.click('#historyBtn'); await p.waitForTimeout(400);
    await p.click('[data-hdrill="7"]'); await p.waitForTimeout(200); await shot('22-lastpod-history');
    await p.click('[data-hdrill="6"]'); await p.waitForTimeout(200);
    await p.click('#histBack'); await p.waitForTimeout(200);
    // Feet then hit: home, running, results, history
    push({ ...base, drill: 8 }); await p.waitForTimeout(200); await shot('23-tackle-home');
    if (await p.isVisible('#lengths')) errors.push('Feet then hit should have no length');
    const sides = { leftHits: 4, rightHits: 3, leftMs: 4310, rightMs: 4920, feetMs: 812 };
    push({ ...base, drill: 8, phase: 'running', run: { game: 'tackle', hits: 7, misses: 0, lastMs: 4480, avgMs: 4570, remainingMs: 0, durationMs: 0, lit: 3,
      ...sides, step: 'hit', side: 1, startPod: 4, reps: 12 } });
    await p.waitForTimeout(400); await shot('24-tackle-running');
    push({ ...base, drill: 8, phase: 'finished', result: { game: 'tackle', hits: 7, misses: 1, ...sides, aborted: false, pb: true, pods: [] } });
    await p.waitForTimeout(200); await shot('25-tackle-results');
    if (await p.evaluate(() => document.documentElement.scrollWidth > window.innerWidth)) errors.push('Feet then hit too wide');
    push({ ...base, drill: 8 }); await p.waitForTimeout(200);
    await p.click('#historyBtn'); await p.waitForTimeout(400);
    await p.click('[data-hdrill="8"]'); await p.waitForTimeout(200); await shot('26-tackle-history');
    await p.click('#histBack'); await p.waitForTimeout(200);
    push({ ...base }); await p.waitForTimeout(200);
    await p.click('#settingsBtn'); await p.waitForTimeout(200);
    if (scheme === 'light') {
      await p.click('[data-key="bright"][data-val="3"]');
      await p.click('[data-key="autoOff"][data-val="0"]');
      fs.writeFileSync(`${out}/podhub-update.bin`, Buffer.alloc(200000, 0xE9));
      await p.setInputFiles('#fwFile', `${out}/podhub-update.bin`);
      await p.click('#fwBtn'); await p.waitForTimeout(800);
    }
    await p.screenshot({ path: `${out}/12-settings-${scheme}.png`, fullPage: true });
    await p.click('#setBack'); await p.waitForTimeout(200);
    await p.click('#playerBtn'); await p.waitForTimeout(200);
    if (scheme === 'light') { await p.click('[data-player="1"]'); await p.fill('#renameInput', 'Pete'); await p.click('#saveName'); }
    await p.screenshot({ path: `${out}/5-players-${scheme}.png` });
    await p.click('#closePlayers');
    await p.click('#details summary'); await p.waitForTimeout(300);
    await p.screenshot({ path: `${out}/6-details-${scheme}.png`, fullPage: true });
    // Hub goes away -> offline banner
    for (const s of socks) s.terminate();
    await p.waitForTimeout(300);
    await p.screenshot({ path: `${out}/7-offline-${scheme}.png` });
    // horizontal overflow check
    const overflow = await p.evaluate(() => document.documentElement.scrollWidth > window.innerWidth);
    console.log(scheme, 'errors:', JSON.stringify(errors), 'h-overflow:', overflow);
    await ctx.close();
  }
  await browser.close();
  console.log('commands received:', JSON.stringify(received.map((r) => r.cmd === 'hello' ? { cmd: 'hello', time: r.time.length } : r)));
  srv.close(); process.exit(0);
});
