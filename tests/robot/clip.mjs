// clip.mjs <unpacked extension> <folder for pictures> <address>…: saves pages with Joplin's own extension in a Chrome of its own.
import { spawn } from 'node:child_process';
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
const [extension, out, ...pages] = process.argv.slice(2);
const profile = mkdtempSync(tmpdir() + '/clip-');
const chrome = spawn('google-chrome', ['--headless=new', '--remote-debugging-pipe', '--enable-unsafe-extension-debugging', '--no-first-run', '--window-size=1200,900', `--user-data-dir=${profile}`, 'about:blank'], { stdio: ['ignore', 'ignore', 'ignore', 'pipe', 'pipe'] });
const waiting = new Map(); let last = 0, rest = '';
chrome.stdio[4].on('data', (d) => { const parts = (rest + d).split('\0'); rest = parts.pop(); for (const p of parts) { const m = JSON.parse(p); if (waiting.has(m.id)) { const [yes, no] = waiting.get(m.id); waiting.delete(m.id); m.error ? no(new Error(m.error.message)) : yes(m.result); } } });
const cdp = (method, params = {}, sessionId) => new Promise((yes, no) => { const id = ++last; waiting.set(id, [yes, no]); chrome.stdio[3].write(JSON.stringify({ id, method, params, sessionId }) + '\0'); });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const run = async (s, code) => { const r = await cdp('Runtime.evaluate', { expression: code, returnByValue: true, awaitPromise: true }, s); if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? 'script'); return r.result.value; };
const until = async (s, code, what, ms = 25000) => { for (let t = 0; t < ms; t += 200) { const v = await run(s, code).catch(() => null); if (v) return v; await sleep(200); } throw new Error('never: ' + what + '\n' + await run(s, 'document.body.innerText').catch(() => '')); };
const shot = async (s, name) => writeFileSync(`${out}/${name}.png`, Buffer.from((await cdp('Page.captureScreenshot', {}, s)).data, 'base64'));
try {
    const { id } = await cdp('Extensions.loadUnpacked', { path: extension });
    for (const [i, entry] of pages.entries()) {
        const [button, url] = entry.replaceAll('_(HTML)', ' (HTML)').replaceAll('_page', ' page').replace('Clip_', 'Clip ').split('|');
        const { targetId } = await cdp('Target.createTarget', { url });
        const { sessionId: page } = await cdp('Target.attachToTarget', { targetId, flatten: true });
        await until(page, 'document.readyState === "complete"', 'the page');
        await cdp('Target.activateTarget', { targetId });
        const tab = (await cdp('Target.getTargets', { filter: [{ type: 'tab' }] })).targetInfos.find((x) => x.url === url);
        await cdp('Extensions.triggerAction', { id, targetId: tab.targetId });
        let popup;
        for (let t = 0; t < 50 && !popup; ++t) { await sleep(100); popup = (await cdp('Target.getTargets')).targetInfos.find((x) => x.url.startsWith(`chrome-extension://${id}/popup`)); }
        if (!popup) throw new Error('no popup');
        const { sessionId: s } = await cdp('Target.attachToTarget', { targetId: popup.targetId, flatten: true });
        if (!i) { await sleep(1500); await shot(s, 'popup-waits'); }
        await until(s, `[...document.querySelectorAll('a')].some(a => a.innerText.trim().startsWith(${JSON.stringify(button)}))`, button);
        await run(s, `[...document.querySelectorAll('a')].find(a => a.innerText.trim().startsWith(${JSON.stringify(button)})).click()`);
        await until(s, `document.querySelector('.Confirm a, a.Confirm, button.Confirm, .Preview a') !== null`, 'the preview').catch(() => {});
        await shot(s, `popup-${i}`);
        console.log('BUTTONS ' + await run(s, `[...document.querySelectorAll('a,button')].map(a => a.className + ':' + a.innerText.trim()).join(' / ')`));
        await run(s, `[...document.querySelectorAll('a,button')].find(a => /^(confirm)$/i.test(a.innerText.trim()))?.click()`);
        console.log(button + ': ' + await until(s, `/success[^\\n]*|created[^\\n]*|error[^\\n]*/i.exec(document.body.innerText)?.[0]`, 'the answer', 50000));
        await shot(s, `popup-${i}-done`);
        await cdp('Target.closeTarget', { targetId }).catch(() => {});
    }
} catch (e) { console.log('FAILED ' + e.message); process.exitCode = 1; }
chrome.kill(); await sleep(500); rmSync(profile, { recursive: true, force: true });
