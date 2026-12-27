// Starts the viewer, and gives it what only a page can get: the files of the user, and decoded images.

import { attachGui, findGraphicsApi, loadWasmModule, waitForStatus, watchCanvasSize, withCString } from './iavis-canvas.js';

const canvas = document.getElementById('canvas');
const status = document.getElementById('status');

// ?api=webgl2 shows what a browser without WebGPU gets.
const api = new URLSearchParams(location.search).get('api') ?? (await findGraphicsApi());

// The hosted viewer has data-example in its page, so that visitors see a model at once. ?example does the same for links.
const startsWithExample = 'example' in document.body.dataset || new URLSearchParams(location.search).has('example');

const setBusy = (text) => withCString(viewer, text, (pointer) => viewer._viewer_set_busy(pointer));

let viewer;
try {
  if (!api) throw new Error('This browser has neither WebGPU nor WebGL 2.');
  viewer = await loadWasmModule('viewer', new URL(`./impaws-viewer-${api}.mjs`, import.meta.url).href, { canvas });
  watchCanvasSize(canvas, (width, height, cssWidth, cssHeight, scale) => viewer._viewer_resize(width, height, scale));
  viewer._viewer_start(/Mac|iPhone|iPad/.test(navigator.platform) ? 1 : 0);
  await waitForStatus(() => viewer._viewer_status(), { getError: () => viewer.UTF8ToString(viewer._viewer_error()) });
  // Before anything is drawn, so that nobody is asked for a file while the example is on its way.
  if (startsWithExample) setBusy('Opening an example...');
  attachGui(viewer, canvas);
  // WebKit lets a page ask for files only while it handles a click or a key. The panels see these in the next pictures,
  // so those are drawn here: one for pressing, one for letting go, and one more in case the pointer has just come.
  for (const type of ['pointerup', 'keydown'])
    addEventListener(type, () => {
      for (let i = 0; i < 3; ++i) viewer._viewer_draw();
    });
  status.textContent = '';
} catch (error) {
  status.textContent = `The viewer cannot start: ${error.message}`;
  throw error;
}

/** Waits until a picture with what was just said is on the screen. A hidden page draws none, so not for long. */
const nextPicture = () =>
  Promise.race([
    new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))),
    new Promise((resolve) => setTimeout(resolve, 200)),
  ]);

/** The texels of an image, not larger than `maxSize`. */
async function decode(bytes, type, maxSize) {
  const options = { colorSpaceConversion: 'none', premultiplyAlpha: 'none' };
  let bitmap = await createImageBitmap(new Blob([bytes], { type }), options);
  const factor = Math.min(1, maxSize / Math.max(bitmap.width, bitmap.height));
  const width = Math.max(1, Math.round(bitmap.width * factor));
  const height = Math.max(1, Math.round(bitmap.height * factor));
  const target = new OffscreenCanvas(width, height);
  const context = target.getContext('2d', { willReadFrequently: true });
  context.drawImage(bitmap, 0, 0, width, height);
  bitmap.close();
  return context.getImageData(0, 0, width, height);
}

async function decodeImages() {
  const images = [];
  for (let i = 0; i < viewer._viewer_image_count(); ++i) {
    const type = viewer.UTF8ToString(viewer._viewer_image_type(i));
    if (type) images.push({ i, type });
  }
  // All of them have to fit into the memory of the GPU.
  const maxSize = images.length <= 16 ? 4096 : images.length <= 64 ? 2048 : 1024;
  for (const { i, type } of images) {
    const size = viewer._malloc(4);
    const from = viewer._viewer_image_bytes(i, size) >>> 0;
    const length = viewer.HEAPU32[size >>> 2];
    viewer._free(size);
    if (!from) {
      viewer._viewer_set_image(i, 0, 0, 0);
      continue;
    }
    // A copy, because the memory can move while the browser decodes.
    const bytes = viewer.HEAPU8.slice(from, from + length);
    let decoded;
    try {
      decoded = await decode(bytes, type, maxSize);
    } catch {
      viewer._viewer_set_image(i, 1, 1, 0);
      continue;
    }
    const to = viewer._malloc(decoded.data.length) >>> 0;
    if (!to) throw new Error('there is not enough memory for the images');
    viewer.HEAPU8.set(decoded.data, to);
    viewer._viewer_set_image(i, decoded.width, decoded.height, to);
    viewer._free(to);
  }
}

let isOpening = false;
let openedCount = 0;

/** @param {{ path: string, file: File }[]} files */
async function open(files) {
  if (files.length === 0 || isOpening) return;
  isOpening = true;
  ++openedCount;
  try {
    setBusy('Reading the files...');
    viewer._viewer_clear_files();
    for (const { path, file } of files) {
      const bytes = new Uint8Array(await file.arrayBuffer());
      const to = withCString(viewer, path, (pointer) => viewer._viewer_add_file(pointer, bytes.length)) >>> 0;
      viewer.HEAPU8.set(bytes, to);
    }
    setBusy('Importing the model...');
    await nextPicture();
    if (!viewer._viewer_open()) return;
    setBusy('Decoding the images...');
    await nextPicture();
    await decodeImages();
    if (viewer._viewer_show()) document.title = `${files.length === 1 ? files[0].file.name : 'Model'} - Impaws viewer`;
  } catch (error) {
    // Such as not enough memory. The program cannot go on after that.
    status.textContent = `The viewer has stopped: ${error.message}`;
    throw error;
  } finally {
    isOpening = false;
    setBusy('');
  }
}

for (const id of ['files', 'folder']) {
  const input = document.getElementById(id);
  input.addEventListener('change', () => {
    const files = [...input.files].map((file) => ({ path: file.webkitRelativePath || file.name, file }));
    // So that the same file can be opened again.
    input.value = '';
    canvas.focus();
    open(files);
  });
}
viewer.chooseFiles = (wantsFolder) => document.getElementById(wantsFolder ? 'folder' : 'files').click();

/** Opens the model that comes with the viewer, for those who have none at hand. */
async function openExample() {
  const name = 'character.glb';
  const countBefore = openedCount;
  try {
    const response = await fetch(new URL(`./${name}`, import.meta.url));
    if (!response.ok) throw new Error(`the server says ${response.status}`);
    const file = new File([await response.blob()], name);
    // The user may have opened a model of their own by now.
    if (openedCount === countBefore) await open([{ path: name, file }]);
  } catch (error) {
    if (!isOpening) setBusy('');
    console.error(`The example cannot be opened: ${error.message}`);
  }
}
viewer.openExample = openExample;

/** The files in what was dropped, also those in folders. */
async function filesOf(entry) {
  if (entry.isFile) {
    const file = await new Promise((resolve, reject) => entry.file(resolve, reject));
    return [{ path: entry.fullPath.replace(/^\//, ''), file }];
  }
  const reader = entry.createReader();
  const found = [];
  // It gives a part of them each time.
  for (;;) {
    const entries = await new Promise((resolve, reject) => reader.readEntries(resolve, reject));
    if (entries.length === 0) return found;
    for (const inner of entries) found.push(...(await filesOf(inner)));
  }
}

addEventListener('dragover', (event) => {
  event.preventDefault();
  document.body.classList.add('dropping');
});
addEventListener('dragleave', (event) => {
  if (!event.relatedTarget) document.body.classList.remove('dropping');
});
addEventListener('drop', async (event) => {
  event.preventDefault();
  document.body.classList.remove('dropping');
  // All of it before the first wait: the browser forgets the entries after that.
  const entries = [...event.dataTransfer.items].map((item) => item.webkitGetAsEntry?.()).filter(Boolean);
  const plain = [...event.dataTransfer.files].map((file) => ({ path: file.name, file }));
  const files = [];
  for (const entry of entries) files.push(...(await filesOf(entry)));
  open(files.length ? files : plain);
});

// For the tests.
globalThis.viewer = viewer;

if (startsWithExample) openExample();
