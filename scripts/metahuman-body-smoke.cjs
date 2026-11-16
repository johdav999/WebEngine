const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const { chromium } = require('playwright');
const { PNG } = require('pngjs');

const backend = process.env.BACKEND || 'webgpu';
const base = process.env.DEMO_URL || 'http://127.0.0.1:8137';
const evidence = process.env.EVIDENCE_DIR || `build/evidence/gavin-body/${backend}`;

function pixelDifference(a, b) {
  const first = PNG.sync.read(a), second = PNG.sync.read(b);
  assert.equal(first.width, second.width);
  assert.equal(first.height, second.height);
  let changed = 0;
  for (let i = 0; i < first.data.length; i += 4) {
    const distance = Math.abs(first.data[i] - second.data[i])
      + Math.abs(first.data[i + 1] - second.data[i + 1])
      + Math.abs(first.data[i + 2] - second.data[i + 2]);
    if (distance > 24) ++changed;
  }
  return changed;
}

function sample(clip, channel, time) {
  const index = clip.channels.indexOf(channel);
  const next = clip.frames.findIndex(frame => frame.time >= time);
  assert(index >= 0 && next > 0, 'sample falls inside the baked clip');
  const a = clip.frames[next - 1], b = clip.frames[next];
  return a.weights[index] + (b.weights[index] - a.weights[index]) *
    ((time - a.time) / (b.time - a.time));
}

async function run() {
  await fs.mkdir(evidence, { recursive: true });
  const report = { backend, passed: false, errors: [] };
  const browser = await chromium.launch({
    headless: true,
    executablePath: process.env.BROWSER_EXECUTABLE,
    args: ['--autoplay-policy=document-user-activation-required'],
  });
  try {
    const page = await browser.newPage({ viewport: { width: 1400, height: 980 } });
    page.on('pageerror', error => report.errors.push(error.message));
    page.on('console', message => {
      if (message.type() === 'error') report.errors.push(message.text());
    });
    const headName = process.env.HEAD_NAME || '';
    const explicitHead = headName ? '&head=' + encodeURIComponent(headName) : '';
    await page.goto(base + '/?bodyReview=1&renderer=' + backend + explicitHead);
    const wait = (condition, arg) => page.waitForFunction(condition, arg, { timeout: 90000 });
    const snapshot = () => page.evaluate(() => window.metahumanSnapshot);
    const view = page.locator('#character-view');
    const motion = page.locator('#body-motion');
    const capture = name => page.locator('#viewport').screenshot({ path: `${evidence}/${name}.png` });
    await wait(() => window.metahumanSnapshot?.loaded && !document.querySelector('#play').disabled);
    assert((await page.locator('#character-name').textContent()).startsWith(headName.replace(/\.wemh$/, '') || 'Gavin'));
    assert.equal(await page.evaluate(() => window.metahumanRenderState.backend), backend);
    await page.locator('#hair-physics').uncheck();
    await view.selectOption('1');
    await motion.uncheck();
    await wait(() => window.metahumanSnapshot.characterView === 1 && window.metahumanSnapshot.bodyRevision > 0);
    await page.waitForTimeout(250);
    const neutral = await snapshot();
    assert(neutral.attachmentError < .001);
    const neutralPixels = await capture('full-neutral');
    await motion.check();
    await wait(time => window.metahumanSnapshot.bodyTime > time + 1.2, neutral.bodyTime);
    await motion.uncheck();
    await page.waitForTimeout(250);
    const posed = await snapshot();
    const posedPixels = await capture('full-animated');
    assert(posed.bodyRevision > neutral.bodyRevision);
    assert(posed.attachmentError < .001);
    report.headTurn = Math.hypot(...posed.headForward.map((x, i) => x - neutral.headForward[i]));
    assert(report.headTurn > .025);
    report.bodyPixels = pixelDifference(neutralPixels, posedPixels);
    assert(report.bodyPixels > 300);

    await view.selectOption('2');
    await wait(() => window.metahumanSnapshot.characterView === 2);
    const upperNeutral = await capture('upper-neutral');
    const response = await page.request.get(base + '/assets/metahuman-dialogue/line-welcome.en-us.1.face.json');
    assert(response.ok());
    const clip = await response.json();
    await motion.check();
    await page.locator('#play').click();
    await wait(() => {
      const frame = window.metahumanSnapshot;
      return frame.state === 2 && frame.time >= .6 && frame.controls.JawOpen >= .10;
    });
    const speaking = await snapshot();
    for (const channel of ['JawOpen', 'MouthFunnel']) {
      const error = Math.abs(speaking.controls[channel] - sample(clip, channel, speaking.time) * speaking.speechArticulation);
      assert(error < 1e-5, channel + ' follows the audio cursor');
    }
    assert.notEqual(speaking.faceChecksum, posed.faceChecksum);
    assert(speaking.bodyRevision > posed.bodyRevision && speaking.attachmentError < .001);
    assert(speaking.bodyTime > posed.bodyTime);
    report.attachmentErrorMetres = speaking.attachmentError;
    report.bodyTime = speaking.bodyTime;
    report.speechSample = speaking.time;

    await page.locator('#pause').click();
    await wait(() => window.metahumanSnapshot.state === 3);
    const frozen = await snapshot();
    const speakingPixels = await capture('upper-speaking');
    await page.waitForTimeout(250);
    const held = await snapshot();
    assert.equal(held.bodyTime, frozen.bodyTime);
    assert.equal(held.faceChecksum, frozen.faceChecksum);
    assert.equal(held.time, frozen.time);
    report.speechPixels = pixelDifference(upperNeutral, speakingPixels);
    assert(report.speechPixels > 300);
    await page.locator('#pause').click();
    await wait(end => window.metahumanSnapshot.time >= end - .04
      && Object.keys(window.metahumanSnapshot.controls).length === 0, clip.frames.at(-1).time);
    report.finishTime = (await snapshot()).time;
    assert(Math.abs(report.finishTime - clip.frames.at(-1).time) < .04);
    await motion.uncheck();
    const seek = async seconds => {
      const accepted = await page.evaluate(time => Module._metahuman_command(16, time), seconds);
      assert.equal(accepted, 1);
      await wait(time => Math.abs(window.metahumanSnapshot.bodyTime - time) < .001, seconds);
      return snapshot();
    };
    const reference = await seek(0);
    const neckNeutral = await capture('neck-neutral');
    report.neckPoses = [];
    for (const [name, seconds, axis] of [
      ['turn-a', 20/30, 0], ['turn-b', 64/30, 0],
      ['nod-a', 38/30, 1], ['nod-b', 137/30, 1],
    ]) {
      const pose = await seek(seconds);
      const movement = pose.headForward[axis] - reference.headForward[axis];
      assert(Math.abs(movement) > .04, name + ' moves the expected axis');
      assert(pose.attachmentError < .001);
      assert(pose.neckFlex > .002, name + ' flexes the neck away from a rigid head');
      const changedPixels = pixelDifference(neckNeutral, await capture('neck-' + name));
      assert(changedPixels > 300);
      report.neckPoses.push({ name, seconds, movement, neckFlexMetres: pose.neckFlex, changedPixels });
    }
    await page.locator('#view-angle').fill('40');
    await seek(38/30);
    await capture('neck-nod-profile');
    await page.locator('#view-angle').fill('-40');
    await seek(64/30);
    await capture('neck-turn-profile');
    await page.locator('#view-angle').fill('0');
    await view.selectOption('0');
    await wait(() => window.metahumanSnapshot.characterView === 0);
    assert.equal(await page.locator('#error').textContent(), '');
    assert.deepEqual(report.errors, []);
    report.passed = true;
  } finally {
    await browser.close();
    await fs.writeFile(`${evidence}/report.json`, JSON.stringify(report, null, 2));
  }
}
run().catch(error => { console.error(error); process.exitCode = 1; });
