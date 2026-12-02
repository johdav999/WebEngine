// node scripts/cooked-loading-smoke.cjs <wasm site> [<cooked directory>]
const {chromium} = require('playwright');
const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const http = require('node:http');
const path = require('node:path');

async function run() {
  if (!process.argv[2]) throw Error('Expected the cooked_loading_tests browser build directory');
  const site = path.resolve(process.argv[2]);
  const release = path.resolve(process.argv[3] || path.join(site, 'cooked'));
  const object = /^\/(cooked|damaged)\/(objects\/[a-f0-9]{64}\.wecook)$/;
  const allowed = new Set(['cooked_loading_tests.js', 'cooked_loading_tests.wasm', 'asset-worker.js',
    'asset_decode.js', 'asset_decode.wasm']);
  const counts = new Map();
  const server = http.createServer(async (req, res) => {
    const name = new URL(req.url, 'http://localhost').pathname;
    try {
      let bytes, type = 'application/octet-stream';
      if (name === '/') {
        type = 'text/html';
        bytes = Buffer.from('<!doctype html><meta charset="utf-8"><script src="cooked_loading_tests.js"></script>');
      } else if (name === '/cooked/manifest.wecook') {
        bytes = await fs.readFile(path.join(release, 'manifest.wecook'));
      } else if (object.test(name)) {
        const [, group, file] = object.exec(name);
        bytes = await fs.readFile(path.join(release, file));
        if (group === 'damaged') bytes[bytes.length - 1] ^= 1;
      } else if (allowed.has(name.slice(1))) {
        bytes = await fs.readFile(path.join(site, name.slice(1)));
        type = name.endsWith('.js') ? 'text/javascript' : 'application/wasm';
      } else {
        res.writeHead(404).end(); return;
      }
      counts.set(name, (counts.get(name) || 0) + 1);
      res.writeHead(200, {'Content-Type': type, 'Content-Length': bytes.length});
      res.end(bytes);
    } catch (error) {
      res.writeHead(500).end(String(error));
    }
  });
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  let browser;
  try {
    browser = await chromium.launch({headless: true, executablePath: process.env.BROWSER_EXECUTABLE});
    const page = await browser.newPage();
    const errors = [];
    page.on('pageerror', error => errors.push(String(error)));
    await page.goto('http://127.0.0.1:' + server.address().port);
    await page.waitForFunction(() => !!window.cookedTestResult, null, {timeout: 45000});
    const result = await page.evaluate(() => window.cookedTestResult);
    assert.equal(result.error, '');
    assert.deepEqual(errors, []);
    assert.equal(counts.get('/cooked/manifest.wecook'), 1);
    assert.equal([...counts.keys()].filter(s => s.startsWith('/cooked/objects/')).length, 3);
    assert.equal([...counts.keys()].filter(s => s.startsWith('/damaged/objects/')).length, 1);
    console.log(JSON.stringify({passed: true, browser: await browser.version(), requests: Object.fromEntries(counts)}));
  } finally {
    if (browser) await browser.close();
    await new Promise(resolve => server.close(resolve));
  }
}
run().catch(error => {console.error(error); process.exitCode = 1;});
