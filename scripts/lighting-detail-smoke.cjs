const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const path = require('node:path');
const {chromium} = require('playwright');
const {PNG} = require('pngjs');

const base = process.env.DEMO_URL || 'http://localhost:8137';
const directory = process.env.EVIDENCE_DIR || 'build/evidence/lighting-detail-browser';
const backends = process.env.BACKEND ? [process.env.BACKEND] : ['webgpu', 'webgl2'];

function brightnessChanges(first, second, threshold = 8) {
  assert.equal(first.width, second.width);
  assert.equal(first.height, second.height);
  let darker = 0, brighter = 0;
  for (let i = 0; i < first.data.length; i += 4) {
    const difference = second.data[i] + second.data[i + 1] + second.data[i + 2] -
      first.data[i] - first.data[i + 1] - first.data[i + 2];
    if (difference < -threshold) ++darker;
    if (difference > threshold) ++brighter;
  }
  return {darker, brighter};
}

function emitterProfile(image) {
  const y = Math.floor(image.height / 2);
  const red = x => image.data[4 * (y * image.width + x)];
  let peak = 0;
  for (let x = Math.floor(image.width * .2); x < image.width * .8; ++x) peak = Math.max(peak, red(x));
  return {center: red(Math.floor(image.width / 2)), peak};
}

async function compare(browser, backend, compactPbr) {
  const page = await browser.newPage({viewport: {width: 1280, height: 900}});
  const tag = backend === 'webgl2' && !compactPbr ? 'webgl2-basic' : backend;
  const errors = [];
  page.on('pageerror', error => errors.push(String(error)));
  page.on('console', message => { if (message.type() === 'error') errors.push(message.text()); });
  await page.route('https://fonts.googleapis.com/**', route => route.fulfill({contentType: 'text/css', body: ''}));
  const frames = async () => {
    const count = await page.evaluate(() => Number(document.body.dataset.frames));
    await page.waitForFunction(count => Number(document.body.dataset.frames) > count + 5, count, {timeout: 120000});
  };
  const open = async (scene, orthographic = false) => {
    await page.goto(`${base}/?scene=lighting-detail&view=${scene}&renderer=${backend}&pbr=${+compactPbr}&ortho=${+orthographic}`);
    await page.waitForFunction(scene => document.body.dataset.engine === 'error' ||
      (document.body.dataset.engine === 'ready' && document.body.dataset.lightingDetail === scene), scene, {timeout: 120000});
    assert.equal(await page.locator('body').getAttribute('data-engine'), 'ready', await page.locator('#status').textContent());
    await page.addStyleTag({content: '.scene-title,.view-footer,.camera-touch-controls{display:none!important}'});
    await frames();
  };
  const shot = async name => PNG.sync.read(await page.locator('#viewport').screenshot({path: path.join(directory, `${tag}-${name}.png`)}));
  const manyLights = async () => {
    await open('many-lights');
    const waitLightCount = count => page.waitForFunction(count =>
      Number(document.querySelector('#light-count')?.textContent) === count, count, {timeout: 120000});
    await waitLightCount(8);
    const baseline = await shot('many-lights-legacy');
    await page.locator('#lighting-detail-extra-lights').check();
    await waitLightCount(32);
    await frames();
    const coverage = brightnessChanges(baseline, await shot('many-lights-extended'));
    assert(coverage.brighter > 5000 && coverage.darker < 30, {tag, coverage});
    await page.locator('#lighting-detail-extra-lights').uncheck();
    await waitLightCount(8);
    await frames();
    const restored = brightnessChanges(baseline, await shot('many-lights-restored'));
    assert(restored.darker + restored.brighter < 30, {tag, restored});
    assert.deepEqual(errors, []);
    return {baselineLights: 8, extendedLights: 32, coverage, restored};
  };
  try {
    if (process.env.EXTENDED_LIGHTS_ONLY === '1') return {extendedLighting: await manyLights()};
    const contact = {};
    for (const orthographic of [false, true]) {
      const projection = orthographic ? 'orthographic' : 'perspective';
      await open('contact', orthographic);
      const baseline = await shot(`${projection}-ambient`);
      await page.locator('#lighting-detail-ao').check();
      await frames();
      const occluded = await shot(`${projection}-occluded`);
      const changes = brightnessChanges(baseline, occluded);
      assert(changes.darker > 400 && changes.brighter < 30, {tag, projection, changes});
      await page.locator('#lighting-detail-ao').uncheck();
      await frames();
      const restored = brightnessChanges(baseline, await shot(`${projection}-restored`));
      assert(restored.darker + restored.brighter < 30, {tag, projection, restored});
      contact[projection] = changes;
    }
    await open('rectangle');
    const rectangle = await shot('rectangle');
    await open('point');
    const point = await shot('point');
    await open('backface');
    const back = await shot('backface');
    const spread = brightnessChanges(point, rectangle);
    assert(spread.darker > 500 && spread.brighter > 500, {tag, spread});
    const sidedness = brightnessChanges(back, rectangle);
    assert(sidedness.brighter > 2000 && sidedness.darker < 30, {tag, sidedness});
    const profile = emitterProfile(rectangle);
    assert(profile.center >= .95 * profile.peak, {tag, profile});
    assert.deepEqual(errors, []);
    return {contact, spread, sidedness, profile, extendedLighting: await manyLights()};
  } catch (error) {
    const status = await page.locator('#status').textContent({timeout: 3000}).catch(() => null);
    console.error(tag, JSON.stringify({status, errors}));
    throw error;
  } finally {
    await page.close();
  }
}

(async () => {
  await fs.mkdir(directory, {recursive: true});
  const browser = await chromium.launch({executablePath: process.env.BROWSER_EXECUTABLE || undefined,
    args: ['--enable-unsafe-webgpu', '--disable-gpu-sandbox', '--ignore-gpu-blocklist']});
  try {
    const results = {};
    for (const backend of backends) {
      results[backend] = await compare(browser, backend, true);
      if (backend === 'webgl2') results['webgl2-basic'] = await compare(browser, backend, false);
    }
    await fs.writeFile(path.join(directory, 'results.json'), `${JSON.stringify(results, null, 2)}\n`);
    console.log(JSON.stringify(results, null, 2));
  } finally {
    await browser.close();
  }
})().catch(error => { console.error(error); process.exitCode = 1; });
