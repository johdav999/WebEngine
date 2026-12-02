// Import one staged GLB through the ordinary WebEngine browser file picker.
// Requires the local development server, Playwright and pngjs.
const assert = require('node:assert/strict');
const { createHash } = require('node:crypto');
const fs = require('node:fs/promises');
const path = require('node:path');
const { chromium } = require('playwright');
const { PNG } = require('pngjs');

function changedPixels(first, second) {
    const a = PNG.sync.read(first);
    const b = PNG.sync.read(second);
    assert.deepEqual([a.width, a.height], [b.width, b.height]);
    let changed = 0;
    for (let index = 0; index < a.data.length; index += 4) {
        const delta = Math.abs(a.data[index] - b.data[index])
            + Math.abs(a.data[index + 1] - b.data[index + 1])
            + Math.abs(a.data[index + 2] - b.data[index + 2]);
        if (delta > 24) changed++;
    }
    return changed;
}

async function settle(page) {
    const before = await page.evaluate(() => Number(document.body.dataset.frames));
    await page.waitForFunction(frames => Number(document.body.dataset.frames) >= frames + 4, before);
}

async function preview(browser, base, model, output, renderer, result) {
    const page = await browser.newPage({ viewport: { width: 1280, height: 900 } });
    page.on('pageerror', error => result.pageErrors.push(String(error)));
    try {
        const url = new URL(base);
        url.searchParams.set('renderer', renderer);
        url.searchParams.set('gpuTiming', 'off');
        url.searchParams.set('shadows', 'off');
        await page.goto(url.href);
        await page.waitForFunction(() => document.body.dataset.engine === 'error' ||
            (document.body.dataset.defaultModel === 'ready' && Number(document.body.dataset.frames) > 5),
        null, { timeout: 60000 });
        assert.equal(await page.getAttribute('body', 'data-renderer'), renderer,
            await page.locator('#status').textContent());
        await page.locator('#pause').click();
        await page.addStyleTag({ content: '.scene-title { visibility: hidden }' });
        const canvas = page.locator('#viewport');
        await canvas.scrollIntoViewIfNeeded();
        await settle(page);
        const baseline = await canvas.screenshot();

        await page.locator('#fbx-file').setInputFiles(model);
        await page.waitForFunction(() => ['success', 'error'].includes(document.body.dataset.import));
        assert.equal(await page.getAttribute('body', 'data-import'), 'success',
            await page.locator('#import-status').textContent());
        const imported = await page.evaluate(() => {
            const data = document.body.dataset;
            const quality = window.EngineQuality.snapshot();
            return {
                triangles: Number(data.importedTriangles),
                vertices: Number(data.importedVertices),
                colorTextures: Number(data.importedTextures),
                materials: document.querySelector('#texture-info').textContent,
                pbr: quality.pbr,
                compactPbr: quality.effectiveCompactPbr,
            };
        });
        assert(imported.triangles > 0 && imported.vertices > 0, 'No geometry imported');
        assert(imported.colorTextures > 0, `No embedded color texture loaded: ${imported.materials}`);

        await settle(page);
        const firstShot = `${renderer}-initial.png`;
        const first = await canvas.screenshot({ path: path.join(output, firstShot) });
        const importDelta = changedPixels(baseline, first);
        assert(importDelta > 1000, `Import changed only ${importDelta} pixels`);
        const bounds = await canvas.boundingBox();
        assert(bounds, 'Viewport has no bounds');
        const { x, y, width, height } = bounds;
        await page.mouse.move(x + width * 0.24, y + height * 0.44);
        await page.mouse.down();
        await page.mouse.move(x + width * 0.76, y + height * 0.53, { steps: 12 });
        await page.mouse.up();
        await settle(page);
        const secondShot = `${renderer}-orbit.png`;
        const second = await canvas.screenshot({ path: path.join(output, secondShot) });
        const orbitDelta = changedPixels(first, second);
        assert(orbitDelta > 1000, `Orbit changed only ${orbitDelta} pixels`);
        assert.deepEqual(result.pageErrors, []);
        Object.assign(result, imported, {
            passed: true,
            changedAfterImport: importDelta,
            changedAfterOrbit: orbitDelta,
            screenshots: [firstShot, secondShot],
        });
    } finally {
        await page.close();
    }
}

async function main() {
    const [modelArg, outputArg, selection = 'both', ...extra] = process.argv.slice(2);
    if (!modelArg || !outputArg || extra.length || !['both', 'webgl2', 'webgpu'].includes(selection)) {
        throw new Error('Usage: node scripts/trellis-preview-smoke.cjs <model.glb> <evidence-dir> [both|webgl2|webgpu]');
    }
    const model = path.resolve(modelArg);
    const output = path.resolve(outputArg);
    const base = process.env.DEMO_URL || 'http://127.0.0.1:8080/';
    const localHosts = ['127.0.0.1', 'localhost', '[::1]'];
    const server = new URL(base);
    if (!localHosts.includes(server.hostname) || !['http:', 'https:'].includes(server.protocol)) {
        throw new Error('DEMO_URL must point to a loopback WebEngine instance');
    }
    const stats = await fs.stat(model);
    assert(stats.isFile() && stats.size > 0 && stats.size <= 32 * 1024 * 1024,
        'Use a GLB within the WebEngine preview limit of 32 MiB');
    assert.equal(path.extname(model).toLowerCase(), '.glb');
    await fs.mkdir(output, { recursive: true });
    const report = {
        model,
        sha256: createHash('sha256').update(await fs.readFile(model)).digest('hex'),
        bytes: stats.size,
        browsers: [],
    };
    let browser;
    try {
        browser = await chromium.launch({
            headless: true,
            executablePath: process.env.BROWSER_EXECUTABLE,
            args: ['--enable-unsafe-webgpu', '--disk-cache-size=1048576'],
        });
        for (const renderer of selection === 'both' ? ['webgl2', 'webgpu'] : [selection]) {
            const result = { renderer, passed: false, pageErrors: [] };
            report.browsers.push(result);
            try {
                await preview(browser, base, model, output, renderer, result);
            } catch (error) {
                result.failure = String(error);
            }
        }
    } catch (error) {
        report.browserError = String(error);
    } finally {
        await browser?.close();
    }
    await fs.writeFile(path.join(output, 'browser-preview.json'), `${JSON.stringify(report, null, 2)}\n`);
    console.log(JSON.stringify(report, null, 2));
    if (report.browserError || report.browsers.some(result => !result.passed)) process.exitCode = 1;
}

main().catch(error => {
    console.error(error);
    process.exitCode = 1;
});
