const assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const fs = require('node:fs/promises');
const path = require('node:path');
const {chromium} = require('playwright');

const base = process.env.DEMO_URL || 'http://localhost:8137/';
const output = process.env.EVIDENCE_DIR || 'build/evidence/clip-browser';
const backendNames = process.env.CLIP_BACKEND ? [process.env.CLIP_BACKEND] : ['webgpu', 'webgl2'];
const siteRoots = (process.env.CLIP_SITE_ROOTS || '').split(path.delimiter).filter(Boolean).map(root => path.resolve(root));

async function serveLocal(route) {
  const name = decodeURIComponent(new URL(route.request().url()).pathname).slice(1) || 'index.html';
  for (const root of siteRoots) {
    const file = path.resolve(root, name);
    if (!file.startsWith(root + path.sep)) break;
    if (!(await fs.stat(file).catch(() => null))?.isFile()) continue;
    await route.fulfill({path: file, ...(file.endsWith('.wasm') ? {contentType: 'application/wasm'} : {})});
    return;
  }
  await route.fulfill({status: 404, body: 'File not found'});
}

function inspectClip(file, expectedAudioOnset) {
  const probe = JSON.parse(execFileSync('ffprobe', ['-v', 'error', '-count_frames', '-show_streams', '-show_format', '-of', 'json', file]));
  const video = probe.streams.find(s => s.codec_type === 'video');
  const audio = probe.streams.find(s => s.codec_type === 'audio');
  assert.deepEqual([video?.width, video?.height], [1280, 720]);
  assert(audio && audio.channels >= 1, 'Clip must have a game audio track');
  const duration = Number(probe.format.duration);
  if (Number.isFinite(duration)) assert(duration >= 1 && duration < 25, `Unexpected duration ${duration}`);

  const gray = execFileSync('ffmpeg', ['-v', 'error', '-threads', '1', '-i', file,
    '-map', '0:v:0', '-filter_threads', '1', '-vf', 'fps=2,scale=160:90', '-f', 'rawvideo', '-pix_fmt', 'gray', '-']);
  const pixels = 160 * 90;
  const frames = gray.length / pixels;
  assert(frames >= 3, 'Clip must contain a sequence of decoded video frames');
  const variance = frame => {
    let sum = 0, squares = 0;
    for (const value of frame) { sum += value; squares += value * value; }
    return squares / pixels - (sum / pixels) ** 2;
  };
  const varianceValues = Array.from({length: frames}, (_, i) => variance(gray.subarray(i * pixels, (i + 1) * pixels)));
  assert(varianceValues.some(value => value > 80), 'Clip must show actual rendered content');
  assert(!gray.subarray(0, pixels).equals(gray.subarray(gray.length - pixels)), 'Recorded game view must change');
  const pcm = execFileSync('ffmpeg', ['-v', 'error', '-threads', '1', '-i', file, '-map', '0:a:0', '-ac', '1', '-ar', '8000',
    '-f', 's16le', '-']);
  let peak = 0, firstAudibleSample = -1;
  for (let i = 0; i + 1 < pcm.length; i += 2) {
    const sample = Math.abs(pcm.readInt16LE(i));
    peak = Math.max(peak, sample);
    if (firstAudibleSample < 0 && sample > 150) firstAudibleSample = i / 2;
  }
  assert(peak > 150, `Clip must contain audible samples from the game mixer (peak ${peak})`);
  const audioOnset = firstAudibleSample / 8000 + (Number(audio.start_time) || 0);
  assert(Math.abs(audioOnset - expectedAudioOnset) < 0.25,
    `Expected sound around ${expectedAudioOnset.toFixed(3)} s, decoded onset was ${audioOnset.toFixed(3)} s`);
  const audioDuration = Number(audio.duration), videoDuration = Number(video.duration);
  const trackDurationDifference = Math.abs(audioDuration - videoDuration);
  if (Number.isFinite(trackDurationDifference)) assert(trackDurationDifference < 0.35, 'Track durations must remain close');
  return {width: video.width, height: video.height, videoCodec: video.codec_name, audioCodec: audio.codec_name,
    framesSampled: frames, lumaVariance: Math.max(...varianceValues), audioPeak: peak, audioOnset, expectedAudioOnset,
    ...(Number.isFinite(videoDuration) ? {averageVideoFps: Number(video.nb_read_frames) / videoDuration} : {}),
    ...(Number.isFinite(trackDurationDifference) ? {trackDurationDifference} : {}),
    ...(Number.isFinite(duration) ? {duration} : {})};
}

async function run() {
  await fs.mkdir(output, {recursive: true});
  const browser = await chromium.launch({
    headless: true,
    executablePath: process.env.BROWSER_EXECUTABLE || 'C:/Program Files/Google/Chrome/Application/chrome.exe',
    args: ['--enable-unsafe-webgpu', '--disable-background-timer-throttling', '--disable-renderer-backgrounding'],
  });
  const results = {browser: browser.version(), backends: {}};
  try {
    for (const backend of backendNames) {
      const page = await browser.newPage({viewport: {width: 1024, height: 760}, acceptDownloads: true});
      if (process.env.CLIP_FORCE_WEBM === '1') {
        await page.addInitScript(() => {
          const supports = MediaRecorder.isTypeSupported.bind(MediaRecorder);
          MediaRecorder.isTypeSupported = type => !type.startsWith('video/mp4') && supports(type);
        });
      }
      const errors = [];
      page.on('pageerror', error => errors.push(error.message));
      await page.route('https://fonts.googleapis.com/**', route => route.fulfill({contentType: 'text/css', body: ''}));
      if (siteRoots.length) await page.route(`${new URL(base).origin}/**`, serveLocal);
      await page.goto(new URL(`?scene=replay&renderer=${backend}&resilienceTest=1&gpuTiming=off`, base).href);
      await page.waitForFunction(() => document.body.dataset.engine === 'ready');
      assert.equal(await page.evaluate(() => EngineQuality.snapshot()?.backend), backend);

      const toggle = page.locator('#clip-toggle');
      await page.evaluate(() => {
        document.querySelector('#clip-toggle').addEventListener('click', () => { window.clipStartedAt = performance.now(); }, {once: true});
        document.querySelector('#sound-loop').addEventListener('click', () => { window.clipCueAt = performance.now(); }, {once: true});
      });
      await toggle.click();
      await page.waitForFunction(() => EngineRecordClip.snapshot().frames >= 3);
      await page.waitForTimeout(550);
      await page.locator('#sound-loop').click();
      await page.waitForFunction(() => EngineAudioSystemDemo.snapshot().devices.some(device => device.active));
      await page.locator('#viewport').focus();
      await page.keyboard.down('w');
      await page.waitForTimeout(1500);
      await page.keyboard.up('w');
      await page.evaluate(() => Module._engine_pause(1));
      const count = await page.evaluate(() => EngineRecordClip.snapshot().frames);
      await page.waitForFunction(count => EngineRecordClip.snapshot().frames > count + 4, count);
      await toggle.click();
      await page.waitForFunction(() => EngineRecordClip.snapshot().phase === 'ready');
      const firstSnapshot = await page.evaluate(() => EngineRecordClip.snapshot());
      const downloading = page.waitForEvent('download');
      await page.locator('#clip-download').click();
      const download = await downloading;
      const file = path.join(output, backend + path.extname(download.suggestedFilename()));
      if (process.env.CLIP_FORCE_WEBM === '1') assert(file.endsWith('.webm'));
      await download.saveAs(file);
      const expectedAudioOnset = await page.evaluate(() => (clipCueAt - clipStartedAt) / 1000);
      const decoded = inspectClip(file, expectedAudioOnset);

      await toggle.click();
      await page.waitForFunction(() => EngineRecordClip.snapshot().phase === 'recording' && EngineRecordClip.snapshot().frames >= 5);
      await page.evaluate(() => document.dispatchEvent(new Event('freeze')));
      await page.waitForFunction(() => EngineRecordClip.snapshot().phase === 'ready');
      assert.match(await page.locator('#clip-status').textContent(), /page was hidden/);
      await page.evaluate(() => document.dispatchEvent(new Event('resume')));

      const generation = await page.evaluate(() => EngineQuality.snapshot().generation);
      await toggle.click();
      await page.waitForFunction(() => EngineRecordClip.snapshot().phase === 'recording' && EngineRecordClip.snapshot().frames >= 6);
      await page.evaluate(() => Module._engine_lose_gpu());
      await page.waitForFunction(() => EngineRecordClip.snapshot().phase === 'ready');
      assert.match(await page.locator('#clip-status').textContent(), /graphics were interrupted/);
      await page.waitForFunction(generation => EngineQuality.snapshot()?.generation > generation
        && EngineQuality.snapshot().state === 'ready', generation, {timeout: 45000});
      assert.deepEqual(errors, []);
      results.backends[backend] = {...firstSnapshot, ...decoded, capturesWhilePaused: true,
        endsOnFreeze: true, endsOnDeviceLoss: true, file};
      await page.close();
      console.log(`${backend} encoded and decoded a 720p gameplay clip with game audio`);
    }
  } finally {
    await fs.writeFile(path.join(output, 'results.json'), JSON.stringify(results, null, 2));
    await browser.close();
  }
}

run().catch(error => { console.error(error); process.exitCode = 1; });
