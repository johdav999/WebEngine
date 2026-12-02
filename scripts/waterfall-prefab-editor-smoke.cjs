const assert = require('node:assert/strict');
const path = require('node:path');
const {chromium} = require('playwright');

const base = process.env.DEMO_URL || 'http://localhost:8371';
const file = path.resolve(__dirname, '../assets/prefabs/waterfall.weprefab');

async function instances(page) {
    return page.evaluate(() => {
        const nodes = EngineEditor.nodes();
        return nodes.flatMap((root, index) => {
            if (root.name !== 'Waterfall' || root.type !== 'Actor') return [];
            const children = [];
            for (let i=index+1; i<nodes.length && nodes[i].depth > root.depth; ++i)
                children.push({id:nodes[i].id, type:nodes[i].type, name:nodes[i].name});
            return [{id:root.id, children}];
        });
    });
}

async function check(browser, backend) {
    const page = await browser.newPage({viewport:{width:1440, height:980}});
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    try {
        await page.route('https://fonts.googleapis.com/**', route => route.fulfill({contentType:'text/css', body:''}));
        await page.goto(`${base}/?scene=prefabs&editor=1&renderer=${backend}`);
        await page.waitForFunction(() => document.body.dataset.engine === 'ready'
            && window.EnginePrefabEditor?.snapshot().document
            && document.querySelector('#prefab-editor').open, null, {timeout:90000});
        assert.equal(await page.evaluate(() => EngineQuality.snapshot().backend), backend);

        const chooser = page.waitForEvent('filechooser');
        await page.locator('#prefab-file-open').click();
        await (await chooser).setFiles(file);
        await page.waitForFunction(() => EnginePrefabEditor.snapshot().document?.name === 'Waterfall'
            || document.querySelector('#prefab-message').classList.contains('error'));
        const message = page.locator('#prefab-message');
        assert.equal(await message.evaluate(e => e.classList.contains('error')), false, await message.textContent());
        const definition = await page.evaluate(() => EnginePrefabEditor.snapshot().document);
        const parts = definition.nodes.filter(node => node.type !== 'Actor');
        assert.equal(parts.filter(p => p.type === 'MeshComponent').length, 2);
        assert.equal(parts.filter(p => p.type === 'ParticleEmitterComponent').length, 2);
        assert.equal(parts.filter(p => p.type === 'WaterRippleSourceComponent').length, 3);

        await page.locator('#prefab-place').click();
        await page.locator('#prefab-place').click();
        await page.locator('#prefab-close').click();
        const placed = await instances(page);
        assert.equal(placed.length, 2);
        const nodeIds = placed.flatMap(root => [root.id, ...root.children.map(n => n.id)]);
        assert.equal(new Set(nodeIds).size, nodeIds.length, 'Placements need independent identities');
        for (const root of placed) {
            for (const part of parts)
                assert(root.children.some(n => n.name === part.name && n.type === part.type), part.name);
            assert(root.children.some(n => n.type === 'PrefabInstanceComponent'));
        }

        async function selectRoot(id) {
            return page.evaluate(id => {
                EngineEditor.select(id);
                EnginePrefabEditor.refresh();
                return {instance:EnginePrefabEditor.snapshot().instance, transform:EngineEditor.snapshot().transform};
            }, id);
        }
        const second = await selectRoot(placed[1].id);
        const x = second.transform[0]+4;
        const input = page.locator('#editor-transform-0');
        await input.fill(String(x));
        await input.press('Tab');
        const first = await selectRoot(placed[0].id);
        assert.equal(first.instance.asset, definition.id);
        assert.equal(first.transform[0], second.transform[0], 'Moving one copy moved the other');
        assert.equal((await selectRoot(placed[1].id)).transform[0], x);

        const reopened = await page.evaluate(async () => {
            const bytes = EngineSceneArchive.saveSceneBytes();
            return bytes?.length > 0 && await EngineSceneArchive.openScene(new File([bytes], 'waterfalls.wescene'));
        });
        assert.equal(reopened, true, await page.locator('#archive-status').textContent());
        await page.waitForFunction(() => EngineEditor.active() && !EngineEditor.isBusy());
        assert.deepEqual(await instances(page), placed, 'Reopen changed identities or hierarchy');
        for (const [i, root] of placed.entries()) {
            const loaded = await selectRoot(root.id);
            assert.equal(loaded.instance.root, root.id);
            assert.equal(loaded.instance.asset, definition.id);
            assert.equal(loaded.transform[0], i === 0 ? first.transform[0] : x);
        }
        assert.deepEqual(errors, []);
        console.log(`${backend}: imported waterfall, placed two linked instances, moved one and reopened both`);
    } catch (error) {
        const status = await page.evaluate(() => ({
            engine:document.body.dataset.engine, status:document.querySelector('#status')?.textContent,
            prefab:document.querySelector('#prefab-message')?.textContent
        })).catch(() => ({}));
        console.error(backend, status, errors);
        throw error;
    } finally {
        await page.close();
    }
}

(async () => {
    const browser = await chromium.launch({executablePath:process.env.BROWSER_EXECUTABLE, headless:true});
    try {
        for (const backend of ['webgpu', 'webgl2']) await check(browser, backend);
    } finally {
        await browser.close();
    }
})().catch(error => { console.error(error); process.exitCode = 1; });
