import {createRuntime} from './axiom.mjs';
import {captureBoardFile, diagnosticRestoreOptions, readBoardFile, restoreBoardResources, restoreBoardView} from './api/demo-board-file.mjs';
import {DEMO_CACHE_PROFILE_LABELS, describeDemoCacheLimits, describeDemoCacheUsage, demoCacheMetrics, demoUsageMetrics} from './api/demo-controls.mjs';

const projectBundle = () => import('./api/project-bundle.mjs');

let demoFontCatalog;
function readDemoFontCatalog() {
  const load = async file => {
    const response = await fetch(new URL(file, import.meta.url));
    if (response.status === 404) return null;
    if (!response.ok) throw new Error('无法读取 Demo 字体清单。');
    return response.json();
  };
  return demoFontCatalog ??= Promise.all([load('fonts/noto-sans-cjk-sc/resource.json'), load('fonts/catalog.json')])
    .then(([noto, catalog]) => new Map([
      ...(noto ? [['sha256:' + noto.sha256, {byteLength: noto.bytes, file: 'fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf'}]] : []),
      ...(catalog?.fonts ?? []).map(font => ['sha256:' + font.sha256, {
        byteLength: font.bytes, file: 'fonts/' + font.file,
      }]),
    ]))
    .catch(error => { demoFontCatalog = undefined; throw error; });
}

function fontReader(runtime) {
  const fonts = runtime.resources.list().entries.filter(entry => entry.kind === 2 && entry.token);
  return (digest, size) => {
    const font = fonts.find(entry => entry.sha256 === digest && Number(entry.byteLength) === size);
    if (!font) return undefined;
    try {
      return runtime.resources.readBytes(font.token);
    } catch (error) {
      if (error?.code !== 'RESOURCE_BYTES_UNAVAILABLE') throw error;
      return undefined;
    }
  };
}

async function readExternalFont(file, byteLength) {
  const response = await fetch(new URL(file, import.meta.url));
  if (response.status === 404) return undefined;
  if (!response.ok) throw new Error('请将外置字库部署到 Demo 的 fonts 目录。');
  const bytes = new Uint8Array(await response.arrayBuffer());
  if (byteLength !== undefined && bytes.byteLength !== byteLength) throw new Error('外置字库与 Demo 字体清单不匹配。');
  return bytes;
}

export async function loadDemoFonts(runtime) {
  // The Demo exposes a CJK standard face and a mixed-script sketch face.
  // SDK consumers can defer these requests until a font is selected.
  try {
    await runtime.fonts.load('noto-sans-cjk-sc');
  } catch (error) {
    if (error.code !== 'FONT_DOWNLOAD_FAILED') throw error;
    return;
  }
  try {
    await runtime.fonts.load('excalifont-xiaolai');
  } catch (error) {
    if (error.code !== 'FONT_DOWNLOAD_FAILED') throw error;
    await runtime.fonts.load('excalifont-noto');
  }
}

export async function openDemoRuntime(options, request, source) {
  const profile = request?.profile;
  const board = request?.board;
  if (request?.projectBytes) {
    const {openProjectBundle}=await projectBundle();
    const catalog = await readDemoFontCatalog();
    const opened = await openProjectBundle({
      open: (args, snapshot) => createRuntime({...options, documentId:args.documentId,
        diagnostics: profile && profile !== 'default' ? {cacheProfile:profile} : undefined,
        restore:{bytes:snapshot,metadata:args.restore}}),
    }, new Uint8Array(request.projectBytes), {resolveResource:async entry => {
      const asset=catalog.get(entry.sha256);
      if (!asset || BigInt(asset.byteLength)!==BigInt(entry.byteLength)) return undefined;
      const available=await source?.readFont(entry.sha256,asset.byteLength);
      return available ? new Uint8Array(available) : readExternalFont(asset.file,asset.byteLength);
    }});
    try {
      await opened.controller.fonts.load();
      request.projectState={original:opened.project,revision:opened.project.manifest.documentRevision};
      return opened.controller;
    } catch (error) {await opened.controller.close().catch(()=>{});throw error;}
  }
  const runtime = await createRuntime({...options,
    diagnostics: profile && profile !== 'default' ? {cacheProfile: profile} : undefined,
    ...(board ? await diagnosticRestoreOptions(board) : {}),
  });
  try {
    if (!board) {
      await loadDemoFonts(runtime);
      return runtime;
    }
    // The first scheduled frame should use the saved view even when reading
    // embedded resources or fetching the font catalog takes several frames.
    await restoreBoardView(runtime, board.header);
    let fonts;
    if (board.header.resources.some(resource => resource.builtinSha256)) {
      const catalog = await readDemoFontCatalog();
      fonts = new Map([...catalog].map(([hash, asset]) => [hash, {
        byteLength: asset.byteLength,
        async read() {
          const available = await source?.readFont(hash, asset.byteLength);
          if (available) return available;
          return readExternalFont(asset.file, asset.byteLength);
        },
      }]));
    }
    await restoreBoardResources(runtime, board, fonts);
    await runtime.fonts.load();
    return runtime;
  } catch (error) {
    await runtime.close().catch(() => {});
    throw error;
  }
}

export function installDemoDiagnostics({runtime, board, host, download, closeMenu, openPanel, signal}) {
  const $ = id => document.getElementById(id);
  const dialog = $('diagnostic-tools'), select = $('cache-profile'), status = $('diagnostic-status');
  const apply = $('apply-cache'), save = $('debug-export'), load = $('debug-import'), file = $('debug-file');
  const projectSave = $('project-export'), projectLoad = $('project-import'), projectFile = $('project-file');
  const close = $('diagnostic-close');
  const {profile, supportedProfiles, limits} = runtime.diagnostics.readCacheProfile();
  board.cacheProfile = profile;
  board.projectState = board.options?.projectState ?? null;
  board.readFont = (digest, size) => fontReader(runtime)(digest, size);
  $('limits').textContent = describeDemoCacheLimits(limits);
  for (const {label,value} of demoCacheMetrics(limits)) {
    const col = document.createElement('div'), number = document.createElement('b'), name = document.createElement('small');
    number.textContent = value;
    name.textContent = label;
    col.append(number,name);
    $('debug-budget').append(col);
  }
  for (const key of ['default', ...supportedProfiles]) select.add(new Option(DEMO_CACHE_PROFILE_LABELS[key], key));
  select.value = profile;

  let busy = false;
  const usage = $('cache-usage');
  if (runtime.readBuildInfo().features.diagnosticCacheUsage) {
    let timer;
    const sample = () => {
      if (document.hidden || busy) return;
      try {
        const current = runtime.diagnostics.readCacheUsage();
        const text = describeDemoCacheUsage(current);
        const summary = $('debug-usage-summary');
        if (summary.textContent !== text) {
          summary.textContent = text;
          const values = usage.querySelectorAll('.debug-stat b');
          demoUsageMetrics(current).forEach(({value},i) => { values[i].textContent = value; });
        }
      } catch {
        usage.textContent = 'SDK 渲染占用暂不可读';
        clearInterval(timer);
      }
    };
    const observer = new IntersectionObserver(([entry]) => {
      clearInterval(timer);
      if (!entry.isIntersecting || signal.aborted) return;
      timer = setInterval(sample, 1000);
      sample();
    });
    observer.observe(usage);
    signal.addEventListener('abort', () => {
      observer.disconnect();
      clearInterval(timer);
    }, {once: true});
  } else {
    usage.hidden = true;
  }
  function sync() {
    save.disabled = load.disabled = file.disabled = projectSave.disabled = projectLoad.disabled = projectFile.disabled = select.disabled = close.disabled = busy;
    apply.disabled = busy || select.value === profile;
  }
  function report(message, error = false) {
    status.textContent = message;
    status.dataset.error = String(error);
  }
  async function run(message, action) {
    if (busy) return;
    busy = true;
    sync();
    report(message);
    try {
      await action();
    } catch (error) {
      report(error.message || String(error), true);
    } finally {
      busy = false;
      sync();
    }
  }
  const capture = async () => {
    board.assertIdle();
    return captureBoardFile(runtime, profile, {fonts: await readDemoFontCatalog()});
  };
  async function replace(imported, message) {
    await host.replace({profile: select.value, board: imported, name: board.name, projectState:board.projectState});
    host.current.openDiagnostics(message);
  }

  board.openDiagnostics = (message = '') => {
    closeMenu();
    report(message);
    select.value = profile;
    sync();
    openPanel();
  };
  close.onclick = () => dialog.close();
  dialog.oncancel = event => { if (busy) event.preventDefault(); };
  select.onchange = sync;
  apply.onclick = () => void run('正在用当前画板重开…', async () => {
    await replace(await readBoardFile(await capture()), '已应用缓存档位，撤销历史重新开始。');
  });
  save.onclick = () => void run('正在读取快照和资源…', async () => {
    download(await capture(), 'application/octet-stream', 'axiom-board.axiom-debug');
    report('诊断文件已导出。');
  });
  projectSave.onclick = () => void run('正在读取工程快照和资源…', async () => {
    board.assertIdle();
    const {captureProjectBundle,decodeProjectBundle}=await projectBundle();
    const state=await runtime.readState(), revision=BigInt(board.projectState?.revision ?? '0')+1n;
    if(revision>0xffffffffffffffffn) throw new Error('工程修订号已用尽。');
    const bytes=await captureProjectBundle(runtime,state.documentId,revision.toString(),board.projectState?.original);
    const original=await decodeProjectBundle(bytes);
    download(bytes,'application/octet-stream','axiom-board.axiom');
    board.projectState={original,revision:revision.toString()};
    report('工程副本已准备下载；原文件未被覆盖。');
  });
  projectLoad.onclick = () => projectFile.click();
  projectFile.onchange = () => {
    const selected=projectFile.files[0];projectFile.value='';
    if(selected) void run('正在校验工程和资源…',async()=>{
      board.assertIdle();
      if(selected.size>128*1024*1024) throw new Error('工程文件过大。');
      const projectBytes=new Uint8Array(await selected.arrayBuffer());
      const {decodeProjectBundle}=await projectBundle();
      await decodeProjectBundle(projectBytes);
      await host.openProject({profile:select.value,projectBytes,name:selected.name});
      host.current.openDiagnostics('工程已在新画板打开；原画板与原文件均未修改。');
    });
  };
  load.onclick = () => file.click();
  file.onchange = () => {
    const selected = file.files[0];
    file.value = '';
    if (selected) void run('正在校验诊断文件…', async () => {
      await replace(await readBoardFile(selected), '画板已从诊断文件恢复，撤销历史重新开始。');
    });
  };
}
