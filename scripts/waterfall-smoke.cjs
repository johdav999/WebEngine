const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const path = require('node:path');
const { chromium } = require('playwright');
const { PNG } = require('pngjs');

const base = process.env.DEMO_URL || 'http://localhost:8148';
const evidence = process.env.EVIDENCE_DIR || 'build/evidence/waterfall';

async function recordView(page, name) {
  // Use the playground recorder so the clip contains only submitted game frames.
  const toggle = page.locator('#clip-toggle');
  await toggle.evaluate(button => button.click());
  await page.waitForFunction(() => EngineRecordClip.snapshot().frames >= 66);
  await toggle.evaluate(button => button.click());
  await page.waitForFunction(() => EngineRecordClip.snapshot().phase === 'ready');
  const download = page.waitForEvent('download');
  await page.locator('#clip-download').evaluate(link => link.click());
  const file = await download;
  await file.saveAs(path.join(evidence,name + path.extname(file.suggestedFilename())));
}

// The gallery frames the middle of the sheet above the pool and below the lip.
function changedSheetPixels(a, b) {
  let count = 0;
  for (let y = Math.floor(a.height * .39); y < a.height * .54; ++y) {
    for (let x = Math.floor(a.width * .46); x < a.width * .54; ++x) {
      const i = (y * a.width + x) * 4;
      const delta = [0, 1, 2].reduce((sum, k) => sum + Math.abs(a.data[i + k] - b.data[i + k]), 0);
      if (delta > 12) ++count;
    }
  }
  return count;
}

async function check(browser, backend) {
  const page = await browser.newPage({ viewport: { width: 1400, height: 900 }, deviceScaleFactor: 1 });
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.route('https://fonts.googleapis.com/**', route =>
    route.fulfill({ status: 200, contentType: 'text/css', body: '' }));
  try {
    await page.goto(`${base}/?scene=waterfall&renderer=${backend}&waterTest=1`);
    await page.waitForFunction(() => document.body.dataset.defaultModel === 'ready'
      && document.body.dataset.engine === 'ready', null, { timeout: 90000 });
    const preset = page.locator('#water-preset');
    assert.equal(await preset.inputValue(), '34');
    assert.equal(await page.evaluate(() => EngineQuality.snapshot().backend), backend);
    await page.waitForFunction(() => Module._engine_water_time() >= 1
      && EnginePerformance.snapshot().latest?.current?.particles > 0);
    await page.addStyleTag({ content: '.scene-title,.camera-touch-controls,.view-footer,#clip-toggle{display:none!important}' });
    async function shot(name) {
      const frame = await page.evaluate(() => Number(document.body.dataset.frames));
      await page.waitForFunction(n => Number(document.body.dataset.frames) > n + 4, frame);
      assert.equal(await page.locator('body').getAttribute('data-engine'), 'ready');
      return PNG.sync.read(await page.locator('#viewport').screenshot({ path: path.join(evidence, backend + '-' + name + '.png') }));
    }
    await page.evaluate(() => { Module._engine_pause(1); Module._engine_water_time_set(1); });
    const still = await shot('waterfall');
    assert.equal(changedSheetPixels(still, await shot('paused')), 0, 'Paused water sheet changed');
    assert.equal(await page.evaluate(() => Module._engine_water_time_set(1.37)), 1);
    const changed = changedSheetPixels(still, await shot('advanced'));
    assert(changed > 45, 'The flowing sheet did not move above the pool');
    await preset.selectOption('0');
    await page.waitForFunction(() => EnginePerformance.snapshot().latest?.current?.particles === 0);
    await page.evaluate(() => Module._engine_pause(0));
    await preset.selectOption('34');
    await page.waitForFunction(() => EnginePerformance.snapshot().latest?.current?.particles > 0);
    const metrics = await page.evaluate(() => EnginePerformance.snapshot().latest.current);
    assert(metrics.particleDrawCalls > 0, 'The spray and mist emitters were not drawn');
    const views = [];
    for (const [drop,id] of [['short','35'],['tall','36'],['spillway','37']]) {
      await preset.selectOption(id);
      for (const [view,camera] of [['front','0'],['side','8']]) {
        await page.locator('#water-view').selectOption(camera);
        const label=drop+'-'+view;
        if(process.env.WATERFALL_CLIPS==='1') await recordView(page,backend+'-'+label);
        await page.waitForFunction(() => EnginePerformance.snapshot().latest.current.particles > 0);
        await page.evaluate(() => Module._engine_pause(1));
        const captureTime=await page.evaluate(() => Module._engine_water_time());
        const before=await shot(label);
        assert.equal(await page.evaluate(t => Module._engine_water_time_set(t+.24),captureTime),1);
        const pixels=changedSheetPixels(before,await shot(label+'-advanced'));
        assert(pixels>45,drop+' '+view+' waterfall has no visible curtain movement');
        views.push({drop,view,pixels});
        await page.evaluate(() => Module._engine_pause(0));
      }
    }
    assert.deepEqual(errors, []);
    console.log(JSON.stringify({ backend, changedSheetPixels: changed, particles: metrics.particles, views }));
  } finally {
    await page.close();
  }
}

(async () => {
  await fs.mkdir(evidence, { recursive: true });
  const browser = await chromium.launch({ executablePath: process.env.BROWSER_EXECUTABLE, headless: true });
  try {
    for (const backend of ['webgpu', 'webgl2']) await check(browser, backend);
  } finally {
    await browser.close();
  }
})().catch(error => { console.error(error); process.exitCode = 1; });
