// Captures de l'interface web (main/web/index.html) avec des réponses factices.
//   node web.js <index.html> <dossier de sortie>     (Playwright + Chromium)
const fs = require('fs'), path = require('path'), { chromium } = require('playwright');
const [html, out] = [fs.readFileSync(process.argv[2]), process.argv[3]];
const MB = 1048576, GB = 1024 * MB;
const status = { v: '0.15.5', up: 275400, bat: 78, usb: false, chg: false, ssid: 'Maison', ip: '192.168.1.42', rssi: -58, bt: true, mesh: true,
  node: 'Seb', mfreq: 869.618, mbw: 62.5, msf: 8, mcr: 8, mtx: 22, mcontacts: 42, mqueue: 0, mapp: true, mtcp: true, mclient: '192.168.1.20',
  sd: 'mounted', sdfree: 1.21 * GB, sdtot: 1.84 * GB, websd: true, heap: 61440, psram: 4.3 * MB };
const settings = lang => ({ bright: 120, tmo: 10, theme: 2, face: 1, lang, vib: true, nwake: true, tap: true, dnd: false, silent: false, vol: 70, wrist: true,
  wsens: 1, woff: true, activ: true, glance: true, gpct: 25, gdur: 4, steps: true, bt: true, mesh: true, ant: false, mtcp: true, wpwr: 2, wlow: true, wnob: false, wnet: 0, websd: true,
  nets: ['Maison', 'Bureau', 'Téléphone', '', ''] });
const files = { p: '/', more: false, ro: false, free: 1.21 * GB, tot: 1.84 * GB, e: [['logs', 1], ['meshcore', 1], ['MODS', 1], ['REC', 1], ['tiles.pmtiles', 0, 412 * MB], ['notes.txt', 0, 2140]]
  .map(([n, d, s]) => ({ n, d, s: s || 0, t: 0 })) };
(async () => {
  const b = await chromium.launch();
  for (const lang of ['fr', 'en']) {
    const p = await b.newPage({ viewport: { width: 380, height: 260 }, deviceScaleFactor: 2 });
    let auth = false;
    await p.addInitScript(l => localStorage.setItem('tw_lang', l), lang);
    await p.route('**/*', r => {
      const u = new URL(r.request().url()), j = (o, s = 200) => r.fulfill({ status: s, contentType: 'application/json', body: JSON.stringify(o) });
      if (u.pathname === '/') return r.fulfill({ contentType: 'text/html; charset=utf-8', body: html });
      if (!u.pathname.startsWith('/api/')) return r.fulfill({ status: 404 });
      if (!auth) return j({ err: 'auth' }, 401);
      return j(u.pathname === '/api/status' ? status : u.pathname === '/api/settings' ? settings(lang === 'en' ? 1 : 0) : files);
    });
    const shot = n => p.screenshot({ path: path.join(out, `web-${n}-${lang}.png`), fullPage: true });
    await p.goto('http://montre.test/'); await p.waitForSelector('#login:not(.hide)'); await shot('login');
    auth = true; await p.reload(); await p.waitForSelector('#kv_w dd'); await shot('status');
    await p.click('nav button[data-v=se]'); await p.waitForSelector('#sf .card'); await shot('settings');
    await p.setViewportSize({ width: 620, height: 260 }); await p.click('nav button[data-v=fi]'); await p.waitForSelector('#fl tr'); await shot('files');
    await p.close();
  }
  await b.close();
})();
