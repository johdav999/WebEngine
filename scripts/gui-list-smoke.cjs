const assert = require('node:assert/strict');
const { chromium } = require('playwright');

const base = process.env.DEMO_URL || 'http://localhost:8080';

(async () => {
  const browser = await chromium.launch({ executablePath: process.env.BROWSER_EXECUTABLE });
  try {
    for (const backend of ['webgpu', 'webgl2']) {
      const page = await browser.newPage({ viewport: { width: 1100, height: 760 } });
      const errors = [];
      page.on('pageerror', error => errors.push(error.message));
      await page.route('https://fonts.googleapis.com/**', route => route.fulfill({ contentType: 'text/css', body: '' }));
      const url = new URL(base);
      url.search = new URLSearchParams({ gui: '1', guiList: '1', renderer: backend }).toString();
      await page.goto(url.href);
      await page.waitForFunction(() => {
        const { engine, gui, defaultModel } = document.body.dataset;
        return engine === 'ready' && gui === 'ready' && defaultModel === 'ready';
      }, null, { timeout: 60000 });
      assert.equal(await page.evaluate(() => EngineQuality.snapshot().backend), backend);

      const snapshot = () => page.evaluate(() => EngineGui.snapshot().widgets);
      const rows = async () => (await snapshot()).filter(widget => /^Route \d+$/.test(widget.text));
      const expectFocused = text => page.waitForFunction(expected => EngineGui.snapshot().widgets.some(widget => widget.text === expected && widget.focused), text);
      const expectStatus = text => page.waitForFunction(expected => EngineGui.snapshot().widgets.some(widget => widget.text === expected), text);
      const initialRows = await rows();
      assert.equal(initialRows.length, 7);
      const row2 = initialRows.find(widget => widget.text === 'Route 2');
      const canvas = await page.locator('#viewport').boundingBox();
      await page.mouse.click(canvas.x + row2.bounds.x + 30, canvas.y + row2.bounds.y + 12);
      await expectStatus('Selected route 2');
      await page.keyboard.press('ArrowDown');
      await expectFocused('Route 4');
      await page.keyboard.press('Enter');
      await expectStatus('Selected route 4');

      await page.keyboard.press('End');
      await expectFocused('Route 1000');
      const lastRows = await rows();
      assert.equal(lastRows.length, 7);
      assert.equal(lastRows[0].text, 'Route 994');
      assert(!lastRows.some(widget => widget.id === row2.id));
      const option = page.locator('#engine-gui-accessibility').getByRole('button', { name: 'Route 998', exact: true });
      await option.focus();
      await page.keyboard.press('Space');
      await expectStatus('Selected route 998');

      const dragged = lastRows.find(widget => widget.text === 'Route 997');
      const x = canvas.x + dragged.bounds.x + 30;
      const y = canvas.y + dragged.bounds.y + 12;
      await page.mouse.move(x, y);
      await page.mouse.down();
      await page.mouse.move(x, y + 38, { steps: 4 });
      await page.mouse.up();
      assert((await snapshot()).some(widget => widget.text === 'Selected route 998'));
      assert((await rows()).some(widget => widget.text === 'Route 993'));
      assert.deepEqual(errors, []);
      await page.close();
      console.log(`${backend} GUI list mouse, keyboard, accessibility and scroll checks passed`);
    }
  } finally {
    await browser.close();
  }
})().catch(error => { console.error(error); process.exitCode = 1; });
