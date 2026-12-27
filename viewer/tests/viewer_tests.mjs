// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Uses the viewer in Chrome without a window: opens models as a user does, and looks at what is drawn. Needs Node 22 or
// newer. CHROME can name another browser of its kind.
//
//   node viewer_tests.mjs <folder with the viewer> [webgl2 | webgpu] [folder for pictures]

import { spawn, spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { tmpdir } from 'node:os';
import { extname, join, normalize } from 'node:path';
import { fileURLToPath } from 'node:url';

const [folder, api = 'webgl2', pictures] = process.argv.slice(2);
const root = fileURLToPath(new URL('../../', import.meta.url));
const names = ['google-chrome', 'google-chrome-stable', 'chromium', 'chromium-browser', 'chrome',
               '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'];
const chrome = process.env.CHROME ?? names.find((name) => spawnSync(name, ['--version']).status === 0);
if (!chrome) throw new Error('no Chrome found. Set CHROME to its path');

const types = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm',
                '.png': 'image/png' };
const server = createServer((request, response) => {
  try {
    const path = normalize(new URL(request.url, 'http://localhost').pathname);
    let bytes = readFileSync(join(folder, path === '/hosted.html' ? 'index.html' : path));
    // As ci.yaml does it for GitHub Pages.
    if (path === '/hosted.html') bytes = bytes.toString().replace('<body>', '<body data-example>');
    response.writeHead(200, { 'content-type': types[extname(path)] ?? 'application/octet-stream' }).end(bytes);
  } catch {
    response.writeHead(404).end();
  }
});
await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));

const profile = mkdtempSync(join(tmpdir(), 'impaws-viewer-'));
const drawing = api === 'webgl2' ? ['--use-angle=swiftshader', '--enable-unsafe-swiftshader'] : ['--enable-unsafe-webgpu'];
const browser = spawn(chrome, ['--headless=new', '--no-sandbox', '--no-first-run', `--user-data-dir=${profile}`,
                               '--remote-debugging-port=0', '--window-size=1100,750', ...drawing, 'about:blank']);
const stop = async (code) => {
  const gone = new Promise((resolve) => browser.once('exit', resolve));
  browser.kill();
  await gone;
  server.close();
  // Its other processes can write there a bit longer. What is left does not matter, it is a temporary folder.
  try {
    rmSync(profile, { recursive: true, force: true, maxRetries: 10, retryDelay: 200 });
  } catch (error) {
    console.log(`the profile stays: ${error.message}`);
  }
  process.exit(code);
};
setTimeout(() => {
  console.error('it takes too long');
  stop(1);
}, 100000).unref();

try {
  const port = await new Promise((resolve) => {
    let text = '';
    browser.stderr.on('data', (more) => {
      text += more;
      const found = /DevTools listening on ws:\/\/[^:]+:(\d+)/.exec(text);
      if (found) resolve(found[1]);
    });
  });
  const pages = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  const socket = new WebSocket(pages.find((page) => page.type === 'page').webSocketDebuggerUrl);
  await new Promise((resolve) => { socket.onopen = resolve; });
  let last = 0;
  const waiting = new Map();
  const errors = [];
  socket.onmessage = ({ data }) => {
    const { id, result, error, method, params } = JSON.parse(data);
    if (method === 'Runtime.exceptionThrown')
      errors.push(params.exceptionDetails.exception?.description ?? params.exceptionDetails.text);
    if (method === 'Runtime.consoleAPICalled' && params.type === 'error')
      errors.push(params.args.map((arg) => arg.value ?? arg.description).join(' '));
    const waiter = waiting.get(id);
    waiting.delete(id);
    if (error) waiter?.reject(new Error(error.message));
    else waiter?.resolve(result);
  };
  const call = (method, params = {}) => new Promise((resolve, reject) => {
    waiting.set(++last, { resolve, reject });
    socket.send(JSON.stringify({ id: last, method, params }));
  });
  const run = async (expression) => {
    const { result, exceptionDetails } = await call('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
    if (exceptionDetails) throw new Error(exceptionDetails.exception?.description ?? exceptionDetails.text);
    return result.value;
  };
  const frames = (count = 8) => run(`(async () => { for (let i = 0; i < ${count}; ++i) await new Promise(requestAnimationFrame); })()`);
  const waitFor = async (expression) => {
    for (let i = 0; i < 300; ++i) {
      if (await run(expression).catch(() => false)) return true;
      await new Promise((resolve) => setTimeout(resolve, 100));
    }
    return false;
  };
  const mouse = (type, x, y, button = 'none', buttons = 0, clickCount = 0) =>
    call('Input.dispatchMouseEvent', { type, x, y, button, buttons, clickCount });
  const click = async (x, y) => {
    await mouse('mouseMoved', x, y);
    await frames(2);
    await mouse('mousePressed', x, y, 'left', 1, 1);
    await mouse('mouseReleased', x, y, 'left', 0, 1);
    await frames();
  };
  const drag = async (x, y, toX, toY, button = 'left') => {
    const buttons = button === 'left' ? 1 : 2;
    await mouse('mouseMoved', x, y);
    await mouse('mousePressed', x, y, button, buttons, 1);
    await frames(2);
    await mouse('mouseMoved', toX, toY, button, buttons);
    await frames(2);
    await mouse('mouseReleased', toX, toY, button, 0, 1);
    await frames();
  };

  let failures = 0;
  const check = (what, found, wanted) => {
    const isRight = typeof wanted === 'function' ? wanted(found) : found === wanted;
    failures += !isRight;
    console.log(`${isRight ? 'ok  ' : 'FAIL'} ${what}${isRight ? '' : `: ${JSON.stringify(found)}`}`);
  };

  // A picture of the page, decoded by the page itself.
  const look = async (name) => {
    const { data } = await call('Page.captureScreenshot', { format: 'png' });
    if (pictures) writeFileSync(join(pictures, `${api}-${name}.png`), Buffer.from(data, 'base64'));
    return data;
  };
  // Of the part that the panel leaves free: how many texels are not like the first one, and their mean color.
  const measure = (picture) => run(`(async () => {
    const image = new Image();
    image.src = 'data:image/png;base64,${picture}';
    await image.decode();
    const canvas = new OffscreenCanvas(image.width, image.height);
    const context = canvas.getContext('2d');
    context.drawImage(image, 0, 0);
    const left = Math.round(image.width * 0.35);
    const top = Math.round(image.height * 0.08);
    const { data } = context.getImageData(left, top, image.width - left, image.height - top);
    let count = 0;
    const sum = [0, 0, 0];
    for (let i = 0; i < data.length; i += 4) {
      if (Math.abs(data[i] - data[0]) + Math.abs(data[i + 1] - data[1]) + Math.abs(data[i + 2] - data[2]) < 24) continue;
      ++count;
      for (let c = 0; c < 3; ++c) sum[c] += data[i + c];
    }
    return { part: count / (data.length / 4), color: sum.map((all) => all / Math.max(1, count)) };
  })()`);

  await call('Page.enable');
  await call('Runtime.enable');
  await call('DOM.enable');
  await call('Page.navigate', { url: `http://127.0.0.1:${server.address().port}/index.html?api=${api}` });
  check('the viewer has started', await waitFor(`globalThis.viewer?._viewer_status() === 1`), true);
  await frames();
  await look('start');

  // As in WebKit, which opens the dialog only while the page handles the click.
  await run(`document.getElementById('files').click = () => { globalThis.askedDuring = globalThis.event?.type; }`);
  await click(343, 342);
  check('the button asks for files while the click is handled', await run('globalThis.askedDuring'), 'pointerup');

  const open = async (...files) => {
    const { root: page } = await call('DOM.getDocument');
    const { nodeId } = await call('DOM.querySelector', { nodeId: page.nodeId, selector: '#files' });
    await run(`globalThis.isDone = false;
               globalThis.setBusy ??= viewer._viewer_set_busy;
               viewer._viewer_set_busy = (text) => { setBusy(text); isDone = viewer.UTF8ToString(text) === ''; };`);
    await call('DOM.setFileInputFiles', { nodeId, files: files.map((file) => join(root, file)) });
    const isDone = await waitFor('isDone');
    await frames();
    return isDone;
  };
  const failure = () => run('viewer.UTF8ToString(viewer._viewer_failure())');
  const shownParts = () => run('viewer._viewer_shown_parts()');

  check('a glTF file opens', await open('vendor/cgltf/fuzz/data/Box.glb'), true);
  check('nothing is wrong with it', await failure(), '');
  check('its mesh is shown', await shownParts(), 1);
  check('the title names it', await run('document.title'), 'Box.glb - Impaws viewer');
  const before = await look('box');
  const seen = await measure(before);
  check('the box is large, and red', seen, ({ part, color }) => part > 0.05 && color[0] > color[1] * 1.5);
  await drag(750, 400, 900, 450);
  const after = await look('box-turned');
  check('dragging turns it', after !== before, true);
  await mouse('mouseMoved', 750, 400);
  await call('Input.dispatchMouseEvent', { type: 'mouseWheel', x: 750, y: 400, deltaX: 0, deltaY: 600 });
  await frames();
  await look('box-smaller');

  check('an FBX file opens', await open('vendor/ufbx/data/maya_slime_7500_binary.fbx'), true);
  check('nothing is wrong with it', await failure(), '');
  check('its meshes are shown', await shownParts(), (count) => count > 0);
  await look('slime');
  const parts = await shownParts();
  // The box in front of the first node, and then again.
  await click(19, 106);
  check('a hidden node takes its meshes away', await shownParts(), (count) => count < parts);
  await look('slime-hidden');
  await click(19, 106);
  check('they come back', await shownParts(), parts);

  check('a file that is no model is refused', await open('LICENSE'), true);
  check('it says why', await failure(), (text) => text.includes('there is no glTF'));
  check('the last model stays', await shownParts(), parts);
  await look('refused');
  await call('Input.dispatchKeyEvent', { type: 'rawKeyDown', code: 'Escape', key: 'Escape' });
  await call('Input.dispatchKeyEvent', { type: 'keyUp', code: 'Escape', key: 'Escape' });
  await frames();
  check('Escape closes that', await failure(), '');
  await click(150, 172);
  await look('selected');

  const time = () => run('viewer._viewer_animation_time()');
  // Without the controls, which show where the pointer is.
  const lookAtModel = async () => (await call('Page.captureScreenshot',
    { format: 'png', clip: { x: 330, y: 30, width: 760, height: 520, scale: 1 } })).data;
  const press = async (code, key) => {
    await call('Input.dispatchKeyEvent', { type: 'rawKeyDown', code, key });
    await call('Input.dispatchKeyEvent', { type: 'keyUp', code, key });
    await frames();
  };
  check('a file with an animation opens', await open('examples/models/character.glb'), true);
  check('nothing is wrong with it', await failure(), '');
  check('the animation plays', await run('viewer._viewer_is_playing()'), 1);
  const early = await time();
  check('its time goes on', await waitFor(`viewer._viewer_animation_time() !== ${early}`), true);
  await press('Space', ' ');
  check('space stops it', await run('viewer._viewer_is_playing()'), 0);
  const stopped = await time();
  await look('animation');
  const pose = await lookAtModel();
  await frames(20);
  check('it stays there', await time(), stopped);
  check('and so does the picture', await lookAtModel() === pose, true);
  // The middle of the bar for the time.
  await click(880, 584);
  check('a click on the bar goes to another time', await time(), (now) => now !== stopped);
  check('it moves the model', await lookAtModel() !== pose, true);
  await press('Space', ' ');
  check('space plays it again', await run('viewer._viewer_is_playing()'), 1);
  // The button then has the focus, and must not take the key twice.
  await click(358, 584);
  check('the button stops it', await run('viewer._viewer_is_playing()'), 0);
  await press('Space', ' ');
  check('space still plays it', await run('viewer._viewer_is_playing()'), 1);
  // All of its nodes, and then again.
  await press('Space', ' ');
  await click(19, 106);
  check('it can be hidden', await shownParts(), 0);
  await click(900, 584);
  await click(19, 106);
  const back = await lookAtModel();
  await click(900, 584);
  check('what was hidden is where the time is', await lookAtModel() === back, true);

  await call('Page.navigate', { url: `http://127.0.0.1:${server.address().port}/index.html?api=${api}&example` });
  check('a link can open the example', await waitFor(`document.title === 'character.glb - Impaws viewer'`), true);
  await waitFor(`viewer._viewer_shown_parts() > 0`);
  check('the example is shown', await shownParts(), (count) => count > 0);

  await call('Page.navigate', { url: `http://127.0.0.1:${server.address().port}/hosted.html?api=${api}` });
  check('the hosted viewer opens it by itself', await waitFor(`viewer._viewer_shown_parts() > 0`), true);
  check('it moves', await waitFor(`viewer._viewer_animation_time() > 0`), true);
  await look('hosted');
  check('another file replaces it', await open('vendor/cgltf/fuzz/data/Box.glb'), true);
  check('the title names that one', await run('document.title'), 'Box.glb - Impaws viewer');

  check('nothing went wrong in the page', errors, (all) => all.length === 0);
  await stop(failures ? 1 : 0);
} catch (error) {
  console.error(error);
  await stop(1);
}
