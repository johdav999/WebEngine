const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const path = require('node:path');
const { chromium } = require('playwright');
const { PNG } = require('pngjs');

const base = process.env.DEMO_URL || 'http://localhost:8080';
const evidence = process.env.EVIDENCE_DIR || 'build/evidence/render-surfaces';
const shaderTimeout = 300000;

function check(image, x, y, expected, name) {
  const index = (Math.floor(y * image.height) * image.width + Math.floor(x * image.width)) * 4;
  const color = [...image.data.subarray(index, index + 3)];
  assert(color.every((v, i) => expected[i] ? v > 180 : v < 65), `${name} at ${x}, ${y}: ${color}`);
}

function whiteText(image) {
  // The left panel's text row sits between the swatches and bar.
  for (let y = Math.floor(image.height * .475); y < image.height * .555; ++y) {
    for (let x = Math.floor(image.width * .03); x < image.width * .47; ++x) {
      const offset = (y * image.width + x) * 4;
      if (image.data[offset] > 180 && image.data[offset + 1] > 180 && image.data[offset + 2] > 180) return true;
    }
  }
  return false;
}

(async () => {
  await fs.mkdir(evidence, { recursive: true });
  const browser = await chromium.launch({ headless: true, executablePath: process.env.BROWSER_EXECUTABLE });
  const results = {};
  try {
    for (const backend of ['webgpu', 'webgl2']) {
      const page = await browser.newPage({ viewport: { width: 1280, height: 900 } });
      const errors = [];
      page.on('pageerror', error => errors.push(String(error)));
      page.on('console', message => { if (message.type() === 'error') errors.push(message.text()); });
      await page.goto(`${base}/?renderSurfaceTest=1&resilienceTest=1&renderer=${backend}`);
      await page.waitForFunction(() => ['ready', 'error'].includes(document.body.dataset.defaultModel)
        || document.body.dataset.engine === 'error', null, { timeout: shaderTimeout });
      assert.equal(await page.locator('body').getAttribute('data-default-model'), 'ready', await page.locator('#status').textContent());
      assert.equal(await page.evaluate(() => EngineQuality.snapshot().backend), backend);
      await page.addStyleTag({ content: '.scene-title,.view-footer,.camera-touch-controls{display:none!important}' });
      const capture = async (name, mode, checkImage) => {
        const frame = await page.evaluate(mode => {
          if (mode !== null && Module._engine_render_surface_fixture(mode) !== 1) throw Error('Fixture setup failed');
          return Number(document.body.dataset.frames);
        }, mode);
        if (name.startsWith('gui-')) {
          await page.waitForFunction(() => ['ready', 'error'].includes(document.body.dataset.gui));
          assert.equal(await page.locator('body').getAttribute('data-gui'), 'ready');
          // Let a frame consume the loaded font before sampling the GUI texture.
          const fontFrame = await page.evaluate(() => Number(document.body.dataset.frames));
          await page.waitForFunction(previous => Number(document.body.dataset.frames) > previous + 1, fontFrame);
        }
        await page.waitForFunction(previous => Number(document.body.dataset.frames) > previous + 2, frame);
        assert.equal(await page.locator('body').getAttribute('data-engine'), 'ready');
        const png = await page.locator('#viewport').screenshot({ path: path.join(evidence, `${backend}-${name}.png`) });
        const image = PNG.sync.read(png);
        checkImage(image, `${backend}/${name}`);
        return name;
      };
      const red = [1, 0, 0], green = [0, 1, 0], fallback = [1, 1, 0];
      const camera = (name, mode, upper) => capture(name, mode, (image, label) => {
        check(image, .5, .31, upper, label);
        check(image, .5, .69, upper === fallback ? fallback : [0, 0, 1], label);
        check(image, .5, .5, fallback, label); // Fallback for a monitor seen inside its own feed.
        check(image, .07, .16, [0, 0, 0], label); // The capture never replaces the window background.
      });
      const gui = (name, mode, [left, right]) => capture(name, mode, (image, label) => {
        check(image, .33, .40, left, label);
        check(image, .67, .40, right, label);
        check(image, .33, .68, left === fallback ? fallback : [0, 0, 1], label);
        check(image, .67, .68, right === fallback ? fallback : [1, 1, 1], label);
        check(image, .33, .32, left === fallback ? fallback : [1, 1, 1], label);
        check(image, .33, .35, left === fallback ? fallback : [0, 0, 0], label); // Just beyond a clipped widget.
        check(image, .33, .63, [0, 0, 0], label); // Mesh in front of the left GUI surface.
        check(image, .50, .12, [1, 1, 1], label); // Separate screen-space GUI.
        assert.equal(whiteText(image), left !== fallback, `${label} GUI text`);
      });
      const checks = [await camera('live', 0, red), await camera('frozen', 1, red),
        await camera('refreshed', 2, green), await camera('resized', 3, green),
        await camera('removed', 4, fallback), await camera('restored', 2, green)];
      await page.setViewportSize({ width: 960, height: 800 });
      checks.push(await camera('window-resized', 2, green));
      const recoverHeld = async mode => {
        const generation = await page.evaluate(mode => {
          if (Module._engine_render_surface_fixture(mode) !== 1) throw Error('Fixture hold failed');
          const current = EngineQuality.snapshot().generation;
          Module._engine_lose_gpu();
          return current;
        }, mode);
        await page.waitForFunction(previous => EngineQuality.snapshot().generation > previous
          && EngineQuality.snapshot().state === 'ready', generation, { timeout: shaderTimeout });
      };
      await recoverHeld(1);
      checks.push(await camera('recovery-fallback', null, fallback), await camera('recovered', 2, green));
      const guiLive = [red, [0, 1, 1]], guiUpdated = [green, [1, 0, 1]], guiFallback = [fallback, fallback];
      checks.push(await gui('gui-live', 5, guiLive), await gui('gui-held', 6, guiLive),
        await gui('gui-refreshed', 7, guiUpdated), await gui('gui-removed', 8, guiFallback),
        await gui('gui-restored', 5, guiLive));
      await recoverHeld(6);
      checks.push(await gui('gui-recovery-fallback', null, guiFallback), await gui('gui-recovered', 7, guiUpdated));
      checks.push(await gui('gui-input-start', 5, guiLive));
      const bounds = await page.locator('#viewport').boundingBox();
      const speedX = bounds.x + bounds.width * .33;
      const speedY = bounds.y + bounds.height * .40;
      const occludedY = bounds.y + bounds.height * .63;
      await page.mouse.click(speedX, occludedY);
      checks.push(await gui('gui-input-occluded', null, guiLive));
      await page.mouse.move(speedX, speedY);
      await page.mouse.down();
      await page.mouse.move(speedX, occludedY);
      await page.mouse.up();
      checks.push(await gui('gui-input-release-outside', null, guiLive));
      await page.mouse.click(speedX, speedY);
      checks.push(await gui('gui-input-activated', null, [green, guiLive[1]]));
      await page.evaluate(() => Module._engine_shutdown());
      assert.deepEqual(errors, []);
      results[backend] = checks;
      console.log(`${backend}: ${checks.length} render surface pixel cases passed`);
      await page.close();
    }
    await fs.writeFile(path.join(evidence, 'browser-results.json'), JSON.stringify(results, null, 2) + '\n');
    console.log('Render surface browser smoke passed on WebGPU and WebGL 2');
  } finally {
    await browser.close();
  }
})().catch(error => { console.error(error); process.exitCode = 1; });
