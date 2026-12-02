// Test the public quality controls and rendered pixels in both browser backends.
const { chromium } = require('playwright');
const { PNG } = require('pngjs');
const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const path = require('node:path');
const evidence = process.env.EVIDENCE_DIR || 'build/evidence/screen-aa';
const base = process.env.DEMO_URL || 'http://localhost:8134';

function partialEdges(image) {
  const background = image.data[0];
  let count = 0;
  for (let y = Math.floor(image.height * .15); y < image.height * .85; ++y) {
    for (let x = Math.floor(image.width * .15); x < image.width * .85; ++x) {
      const i = 4 * (y * image.width + x);
      if (image.data[i] > background + 3 && image.data[i] < 252 &&
          image.data[i + 1] < 5 && image.data[i + 2] < 5) ++count;
    }
  }
  return count;
}

function objectCenter(image, channel) {
  let sum = 0, samples = 0;
  for (let y = 0; y < image.height; ++y) for (let x = 0; x < image.width; ++x) {
    const i = 4 * (image.width * y + x);
    const color = image.data[i + channel], other = image.data[i + (1 - channel)];
    if (color > 45 && color > other * 1.4) { sum += x; ++samples; }
  }
  assert(samples > 200, `Could not locate color ${channel}`);
  return sum / samples;
}

function changedPixels(before, after, top, bottom) {
  let changed = 0;
  for (let y = top; y < bottom; ++y) for (let x = 0; x < before.width; ++x) {
    const offset = 4 * (y * before.width + x);
    if ([0, 1, 2].some(c => Math.abs(before.data[offset+c] - after.data[offset+c]) >= 2)) ++changed;
  }
  return changed;
}

(async () => {
  await fs.mkdir(evidence, {recursive:true});
  const browser = await chromium.launch({headless:true, executablePath:process.env.BROWSER_EXECUTABLE});
  try {
    for (const backend of (process.env.AA_BACKENDS || 'webgpu,webgl2').split(',')) {
      const page = await browser.newPage({viewport:{width:1200,height:960},deviceScaleFactor:1});
      const errors = [];
      page.on('pageerror', e => errors.push(String(e)));
      page.on('console', m => { if (/Validation Error|INVALID_OPERATION|shader.*error/i.test(m.text())) errors.push(m.text()); });
      await page.addInitScript(() => {
        const schedule = window.requestAnimationFrame.bind(window);
        const cancel = window.cancelAnimationFrame.bind(window);
        const pending = new Map();
        let frozen = false, id = -1;
        window.requestAnimationFrame = callback => {
          if (!frozen) return schedule(callback);
          pending.set(id, callback);
          return id--;
        };
        window.cancelAnimationFrame = handle => handle < 0 ? pending.delete(handle) : cancel(handle);
        window.motionFrame = {
          freeze: () => { frozen = true; },
          step: () => new Promise(resolve => schedule(time => {
            const callbacks = Array.from(pending.values());
            pending.clear();
            for (const callback of callbacks) callback(time);
            resolve();
          })),
          resume: () => {
            frozen = false;
            for (const callback of pending.values()) schedule(callback);
            pending.clear();
          }
        };
      });
      await page.goto(`${base}/?renderer=${backend}&compositingTest=1&resilienceTest=1`);
      await page.waitForFunction(() => document.body.dataset.defaultModel === 'ready',null,{timeout:120000});
      await page.addStyleTag({content:'.scene-title,.camera-touch-controls,.view-footer{display:none!important}.viewport-panel,#viewport{border-radius:0!important}'});
      await page.locator('#viewport').evaluate(el => Object.assign(el.style,{width:'480px',height:'320px',flex:'none'}));
      const waitFrames = async () => {
        const n = await page.evaluate(() => Number(document.body.dataset.frames));
        const result = await page.waitForFunction(n => {
          if (EngineQuality.snapshot().state === 'failed')
            return document.querySelector('#status').textContent || 'Renderer failed';
          return Number(document.body.dataset.frames) >= n + 12 ? 'ready' : false;
        },n,{timeout:120000});
        const status = await result.jsonValue();
        await result.dispose();
        assert.equal(status, 'ready', status);
      };
      assert.equal(await page.evaluate(() => Module._engine_compositing_fixture(11)),1);
      await waitFrames();
      const capture = async name => PNG.sync.read(await page.locator('#viewport').screenshot({path:path.join(evidence,`${backend}-${name}.png`)}));
      const baseline = partialEdges(await capture('off'));
      for (const [mode,name] of [[1,'fxaa'],[2,'taa'],[3,'taau']]) {
        await page.locator('#quality-screen-aa').selectOption(String(mode));
        await waitFrames();
        const image = await capture(name);
        const state = await page.evaluate(() => EngineQuality.snapshot());
        assert.equal(state.backend,backend);assert.equal(state.screenAntiAliasing,mode);
        assert.equal(state.outputWidth,480);assert.equal(state.outputHeight,320);
        assert.equal(state.width,mode === 3 ? 322 : 480);
        const edges = partialEdges(image);
        assert(edges > baseline + 30,`${backend} ${name} diagonal coverage ${edges}, baseline ${baseline}`);
        console.log(backend,name,{edges,baseline,input:[state.width,state.height],output:[state.outputWidth,state.outputHeight]});
      }
      assert.equal(await page.evaluate(() => Module._engine_screen_aa(2,0)),0);
      const beforeMotion = await capture('before-motion');
      // Rotate the red object while retaining the same camera, viewport and
      // history. Pixels exposed by the moving corners must return to background.
      assert.equal(await page.evaluate(() => Module._engine_compositing_fixture(4)),1);
      await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
      const moved = await capture('after-motion');
      assert.equal(await page.evaluate(() => Module._engine_screen_aa(0,.67)),1);
      await waitFrames();
      const reference = await capture('after-motion-reference');
      let exposed = 0, stale = 0;
      const background = reference.data[0];
      for (let i = 0; i < reference.data.length; i += 4) {
        if (beforeMotion.data[i] > 245 && reference.data[i] === background) {
          ++exposed;
          if (moved.data[i] > background + 60) ++stale;
        }
      }
      assert(exposed>100 && stale/exposed<.1,`Disocclusion: ${stale}/${exposed} old bright pixels`);
      console.log(backend,'moving-object disocclusion',{exposed,stale});
      assert.equal(await page.evaluate(() => Module._engine_screen_aa(3,.67)),1);
      assert.equal(await page.evaluate(() => Module._engine_compositing_fixture(0)),1);
      await waitFrames();
      const split = await capture('camera-change');
      const pixel = (x,y) => split.data.subarray(4*(Math.floor(y*split.height)*split.width+Math.floor(x*split.width)),4*(Math.floor(y*split.height)*split.width+Math.floor(x*split.width))+3);
      assert(pixel(.25,.5)[0]>200 && pixel(.75,.5)[1]>200,'camera change retained old colors');
      assert.equal(await page.evaluate(() => Module._engine_temporal_motion_fixture(0)),1);
      await waitFrames();
      const before = await capture('rigid-and-skin-before');
      assert.equal(await page.evaluate(() => Module._engine_temporal_motion_fixture(1)),1);
      await waitFrames();
      const after = await capture('rigid-and-skin-after');
      const motion = await page.evaluate(() => EngineQuality.snapshot());
      assert(motion.temporalMotionRigidDraws > 0 && motion.temporalMotionSkinnedDraws > 0,
             `Missing motion submissions on ${backend}: ${JSON.stringify(motion)}`);
      const shifts = [0, 1].map(channel => objectCenter(after, channel) - objectCenter(before, channel));
      assert(shifts.every(shift => shift > 10), `Rigid and joint translation on ${backend}: ${shifts}`);
      console.log(backend, 'rigid and skinned motion', { shifts, rigid: motion.temporalMotionRigidDraws, skinned: motion.temporalMotionSkinnedDraws });
      await page.evaluate(() => window.motionFrame.freeze());
      await page.waitForTimeout(100);
      const reproject = async (stage, name) => {
        await page.evaluate(async stage => {
          const {step} = window.motionFrame;
          Module._engine_screen_aa(0,.67);
          Module._engine_temporal_motion_fixture(0);
          await step();
          Module._engine_screen_aa(3,.67);
          const before = Number(document.body.dataset.frames);
          for (let i = 0; i < 16; ++i) await step();
          if (Number(document.body.dataset.frames) !== before + 16) throw new Error('Unexpected frame count during motion warm-up');
          Module._engine_temporal_motion_fixture(stage);
          await step();
        },stage);
        return capture(name);
      };
      const tracked = await reproject(1,'history-tracked');
      const recreated = await reproject(2,'history-new');
      await page.evaluate(() => window.motionFrame.resume());
      const half = tracked.height >> 1;
      const historyChanges = [changedPixels(tracked,recreated,0,half),changedPixels(tracked,recreated,half,tracked.height)];
      assert(historyChanges.every(count => count > 25), `Vector resolve made no change on ${backend}: ${historyChanges}`);
      console.log(backend,'rigid and skinned reprojection changed pixels',historyChanges);
      const generation = await page.evaluate(() => EngineQuality.snapshot().generation);
      await page.evaluate(() => Module._engine_lose_gpu());
      await page.waitForFunction(g => EngineQuality.snapshot().generation>g && EngineQuality.snapshot().state==='ready',generation,{timeout:120000});
      await waitFrames();assert.equal(await page.evaluate(() => EngineQuality.snapshot().screenAntiAliasing),3);
      if (backend==='webgl2') assert.equal(await page.evaluate(() => Module.canvas.getContext('webgl2').getError()),0);
      assert.deepEqual(errors,[]);await page.close();
    }
  } finally { await browser.close(); }
})().catch(error => {console.error(error);process.exitCode=1;});
