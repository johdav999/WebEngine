// Run the three portable C++ regressions as Wasm in Chromium.
// node scripts/character-direction-smoke.cjs <emscripten-build-directory>
const {chromium} = require('playwright');
const path = require('node:path');
const assert = require('node:assert/strict');

async function run() {
    const directory = path.resolve(process.argv[2]);
    const browser = await chromium.launch({executablePath: process.env.BROWSER_EXECUTABLE, headless: true});
    try {
        for (const name of ['foot_plant_tests', 'character_direction_tests', 'glb_morph_animation_tests']) {
            const page = await browser.newPage();
            await page.route('http://localhost/**', async route => {
                const file = new URL(route.request().url()).pathname.slice(1);
                if (!file) return route.fulfill({contentType: 'text/html', body: '<title>Character direction</title>'});
                if (file !== name+'.js' && file !== name+'.wasm') return route.fulfill({status: 404, body: ''});
                await route.fulfill({path: path.join(directory,file),
                    contentType: file.endsWith('.js') ? 'text/javascript' : 'application/wasm'});
            });
            await page.goto('http://localhost/');
            await page.addScriptTag({url: '/'+name+'.js'});
            const result = await page.evaluate(() => new Promise((resolve,reject) => {
                const lines = [];
                const timeout = setTimeout(() => reject(new Error('Wasm test timed out')),30000);
                createDirectionTest({print: line => lines.push(String(line)), printErr: line => lines.push(String(line)),
                    onExit(code) { clearTimeout(timeout); resolve({code,lines}); },
                    onAbort(error) { clearTimeout(timeout); reject(new Error(String(error))); }
                }).catch(reject);
            }));
            assert.equal(result.code,0,name+' '+result.lines.join('\n'));
            console.log(browser.version(),name,result.lines.join('\n'));
            await page.close();
        }
    } finally { await browser.close(); }
}
run().catch(error => {console.error(error);process.exitCode=1;});
