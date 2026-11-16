const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const { chromium } = require('playwright');

const backend = process.env.BACKEND || 'webgpu';
const base = process.env.DEMO_URL || 'http://127.0.0.1:8137';
const evidence = process.env.EVIDENCE_DIR || `build/evidence/metahuman-dialogue/${backend}`;
const root = base + '/assets/metahuman-dialogue/';

function sampleAt(clip, channel, time) {
  const index = clip.channels.indexOf(channel);
  assert(index >= 0);
  const next = clip.frames.findIndex(frame => frame.time >= time);
  assert(next > 0, 'sample falls between baked frames');
  const end = clip.frames[next], start = clip.frames[next - 1];
  const fraction = (time - start.time) / (end.time - start.time);
  return start.weights[index] * (1 - fraction) + end.weights[index] * fraction;
}

const emotions = [
  ['Anger', 'BrowDownLeft', .82],
  ['Sadness', 'BrowInnerUp', .75],
  ['Surprise', 'EyeWideLeft', .75],
  ['Fear', 'MouthStretchLeft', .54 * .25],
  ['Disgust', 'NoseSneerLeft', .85],
  ['Skepticism', 'BrowOuterUpLeft', .82],
  ['Tension', 'MouthPressLeft', .80 * .25],
];

async function run() {
  await fs.mkdir(evidence, { recursive: true });
  const report = { backend, passed: false, inferenceRequests: 0, errors: [] };
  const browser = await chromium.launch({
    headless: true,
    executablePath: process.env.BROWSER_EXECUTABLE,
    args: ['--autoplay-policy=document-user-activation-required'],
  });
  try {
    const page = await browser.newPage({ viewport: { width: 1280, height: 1000 } });
    page.on('pageerror', error => report.errors.push(error.message));
    await page.route(/\/infer\?/, route => { ++report.inferenceRequests; return route.abort(); });
    await page.goto(`${base}/?renderer=${backend}`);
    const wait = (predicate, arg) => page.waitForFunction(predicate, arg, { timeout: 120000 });
    await wait(() => window.metahumanSnapshot?.loaded && !document.querySelector('#play').disabled);
    assert.equal(await page.evaluate(() => window.metahumanRenderState.backend), backend);
    assert.match(await page.locator('#character-name').textContent(), /Gavin/);
    assert.equal(await page.locator('#dialogue').inputValue(), '0');
    assert.equal(await page.locator('#error').textContent(), '');
    const snapshot = () => page.evaluate(() => window.metahumanSnapshot);
    const neutral = await snapshot();
    assert(neutral.strandCount > 0);
    const catalog = await (await page.request.get(root + 'catalog.json')).json();
    const curveUrls = catalog.lines.map(line => `${root}line-${line.id}.${line.locale}.${line.take}.face.json`);
    const clips = await Promise.all(curveUrls.map(async url => (await page.request.get(url)).json()));
    const checkControl = (frame, clip, channel, bias = 0) => {
      const articulation = /^(Jaw|Mouth|Tongue)/.test(channel) ? frame.speechArticulation : 1;
      const expected = Math.max(0, Math.min(1, sampleAt(clip, channel, frame.time) * articulation + bias));
      assert(Math.abs(frame.controls[channel] - expected) < 1e-5,
        `${channel} matches the baked clip and expression at the audio source position`);
    };
    const speaking = async (clip) => {
      await wait(() => window.metahumanSnapshot.state === 2 && window.metahumanSnapshot.time > .5);
      const frame = await snapshot();
      assert.notEqual(frame.checksum, neutral.checksum);
      checkControl(frame, clip, 'JawOpen');
      return frame.time;
    };
    await page.locator('#play').click();
    report.welcomeSample = await speaking(clips[0]);
    const ease = t => t * t * (3 - 2 * t);
    const close = (value, expected) => assert(Math.abs(value - expected) < 1e-5, `${value} ~= ${expected}`);
    const initial = await snapshot();
    assert(initial.time < 2.1);
    const skepticism = initial.time < .8 ? .6 * ease(initial.time / .8)
      : .6 * (1 - ease((initial.time - .8) / 1.3));
    close(initial.emotionWeights[6], skepticism);
    checkControl(initial, clips[0], 'BrowOuterUpLeft', .82 * skepticism + .72 * initial.emotionWeights[3]);
    await page.locator('#pause').click();
    await wait(() => window.metahumanSnapshot.state === 3);
    const frozen = await snapshot();
    await page.locator('#viewport').screenshot({ path: evidence + '/welcome-speaking.png' });
    await page.waitForTimeout(250);
    const paused = await snapshot();
    assert.equal(paused.time, frozen.time);
    assert.equal(paused.checksum, frozen.checksum);
    assert.deepEqual(paused.emotionWeights, frozen.emotionWeights);
    await page.locator('#pause').click();
    await wait(time => window.metahumanSnapshot.time > time + .15, frozen.time);

    const emotion = page.getByLabel('Emotion preset');
    const intensity = page.getByRole('slider', {name: 'Emotion intensity'});
    await page.locator('#tag-playhead').click();
    assert(Number(await page.locator('#tag-time').inputValue()) > 0);
    await page.locator('#tag-time').fill('1.9');
    await emotion.selectOption({label: 'Surprise'});
    await intensity.fill('0.88');
    await page.locator('#tag-emotion').click();
    const tag = page.locator('#emotion-tags option[value="1.9"]');
    assert.match(await tag.textContent(), /Surprise · 88%/);
    const download = page.waitForEvent('download');
    await page.locator('#timeline-download').click();
    const savedPath = await (await download).path();
    const saved = JSON.parse(await fs.readFile(savedPath, 'utf8'));
    assert.equal(saved.line, 'line-welcome.en-us.1');
    await page.locator('#remove-emotion-tag').click();
    assert.equal(await tag.count(), 0);
    await page.locator('#timeline-upload').setInputFiles(savedPath);
    await tag.waitFor({state: 'attached'});
    await page.locator('#play').click();
    await wait(() => window.metahumanSnapshot.state === 2 && window.metahumanSnapshot.time > 1.3);
    const blended = await snapshot();
    assert(blended.time < 1.9);
    close(blended.emotionWeights[3], .88 * ease((blended.time - .8) / 1.1));
    close(blended.emotionWeights[6], .6 * (1 - ease((blended.time - .8) / 1.1)));
    checkControl(blended, clips[0], 'EyeWideLeft', .75 * blended.emotionWeights[3]);
    checkControl(blended, clips[0], 'JawOpen');
    await page.locator('#viewport').screenshot({ path: evidence + '/timeline-speaking.png' });
    report.timelineSample = blended.time;
    report.tagRoundTrip = true;
    await page.locator('#timeline-enabled').uncheck();
    assert.deepEqual(await emotion.locator('option').allTextContents(), ['Neutral', ...emotions.map(e => e[0])]);
    report.emotionPresets = [];
    for (const [index, [name, channel, bias]] of emotions.entries()) {
      // Give each preset the same welcome line even on slower rendering backends.
      await page.locator('#play').click();
      await speaking(clips[0]);
      const beforeSelection = (await snapshot()).time;
      await emotion.selectOption({label: name});
      for (const strength of [.5, 1]) {
        const before = Math.max(beforeSelection, (await snapshot()).time);
        await intensity.fill(String(strength));
        await page.waitForFunction(([preset, amount, time]) => {
          const frame = window.metahumanSnapshot;
          return frame.state === 2 && frame.time > time
            && frame.emotionPreset === preset && frame.emotionIntensity === amount;
        }, [index + 1, strength, before], { timeout: 12000 });
        const frame = await snapshot();
        checkControl(frame, clips[0], channel, bias * strength);
        checkControl(frame, clips[0], 'JawOpen');
        checkControl(frame, clips[0], 'MouthFunnel');
      }
      report.emotionPresets.push(name);
      if (name === 'Surprise') {
        await page.locator('#viewport').screenshot({ path: evidence + '/surprise-speaking.png' });
      }
    }
    await intensity.fill('0');
    await wait(() => window.metahumanSnapshot.state === 2 && window.metahumanSnapshot.emotionIntensity === 0);
    checkControl(await snapshot(), clips[0], 'MouthPressLeft');
    await emotion.selectOption({label: 'Neutral'});
    await intensity.fill('1');

    const broken = route => route.fulfill({ body: '{}', contentType: 'application/json' });
    await page.route(curveUrls[1], broken);
    await page.locator('#dialogue').selectOption('1');
    await wait(() => document.querySelector('#error').textContent.includes('pair does not match'));
    assert.equal(await page.locator('#dialogue').inputValue(), '0');
    assert.equal((await snapshot()).state, 2);
    await page.unroute(curveUrls[1], broken);
    await page.locator('#dialogue').selectOption('1');
    await wait(() => document.querySelector('#recording-name').textContent.startsWith('Here is another line')
      && window.metahumanSnapshot.state === 0);
    assert.equal((await snapshot()).time, 0);
    await page.locator('#timeline-enabled').check();
    await page.locator('#play').click();
    report.followUpSample = await speaking(clips[1]);
    const followUp = await snapshot();
    assert(followUp.time < 1);
    close(followUp.emotionWeights[3], .7 * ease(followUp.time));
    assert.equal(followUp.emotionWeights[6], 0);
    await page.locator('#viewport').screenshot({ path: evidence + '/follow-up-speaking.png' });
    await wait(() => window.metahumanSnapshot.state === 0);
    const finished = await snapshot();
    assert(Math.abs(finished.time - clips[1].duration) < .04);
    assert.deepEqual(finished.controls, {});
    assert.equal(await page.locator('#error').textContent(), '');
    assert.equal(report.inferenceRequests, 0);
    assert.deepEqual(report.errors, []);
    report.finishTime = finished.time;
    report.passed = true;
  } finally {
    await fs.writeFile(evidence + '/report.json', JSON.stringify(report, null, 2));
    await browser.close();
  }
}

run().catch(error => { console.error(error); process.exitCode = 1; });
