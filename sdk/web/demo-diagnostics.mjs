import {createRuntime} from './axiom.mjs';
import {captureBoardFile, diagnosticRestoreOptions, readBoardFile, restoreBoardResources, restoreBoardView} from './api/demo-board-file.mjs';
import {DEMO_CACHE_PROFILE_LABELS, describeDemoCacheLimits, describeDemoCacheUsage} from './api/demo-controls.mjs';

let builtinFonts;
function readBuiltinFontCatalog() {
  const load = async file => {
    const response = await fetch(new URL(file, import.meta.url));
    if (!response.ok) throw new Error('无法读取 SDK 内置字体清单。');
    return response.json();
  };
  return builtinFonts ??= Promise.all([load('./diagnostics/noto-font.json'), load('./diagnostics/font-catalog.json')])
    .then(([noto, catalog]) => new Map([noto, ...catalog.fonts].map(font =>
      ['sha256:' + font.sha256, {byteLength: font.bytes}])))
    .catch(error => { builtinFonts = undefined; throw error; });
}

function fontReader(runtime) {
  const fonts = runtime.resources.list().entries.filter(entry => entry.kind === 2 && entry.token);
  return (digest, size) => {
    const font = fonts.find(entry => entry.sha256 === digest && Number(entry.byteLength) === size);
    return font ? runtime.resources.readBytes(font.token) : undefined;
  };
}

export async function openDemoRuntime(options, request, source) {
  const profile = request?.profile;
  const board = request?.board;
  const runtime = await createRuntime({...options,
    diagnostics: profile && profile !== 'default' ? {cacheProfile: profile} : undefined,
    ...(board ? await diagnosticRestoreOptions(board) : {}),
  });
  if (!board) return runtime;
  let fontMount, fontRuntime, readFallbackFont;
  try {
    // The first scheduled frame should use the saved view even when reading
    // embedded resources or fetching the font catalog takes several frames.
    await restoreBoardView(runtime, board.header);
    let fonts;
    if (board.header.resources.some(resource => resource.builtinSha256)) {
      const catalog = await readBuiltinFontCatalog();
      fonts = new Map([...catalog].map(([hash, {byteLength}]) => [hash, {
        byteLength,
        async read() {
          const available = await source?.readFont(hash, byteLength);
          if (available) return available;
          // Load from the normal SDK data bundle if the outgoing board lacks this font.
          if (!fontRuntime) {
            fontMount = document.createElement('div');
            Object.assign(fontMount.style, {position: 'fixed', width: '16px', height: '16px', visibility: 'hidden'});
            document.body.append(fontMount);
            fontRuntime = await createRuntime({mount: fontMount, diagnostics: {cacheProfile: 'low'}});
            readFallbackFont = fontReader(fontRuntime);
          }
          return readFallbackFont(hash, byteLength);
        },
      }]));
    }
    await restoreBoardResources(runtime, board, fonts);
    return runtime;
  } catch (error) {
    await runtime.close().catch(() => {});
    throw error;
  } finally {
    await fontRuntime?.close().catch(() => {});
    fontMount?.remove();
  }
}

export function installDemoDiagnostics({runtime, board, host, download, closeMenu, openPanel, signal}) {
  const $ = id => document.getElementById(id);
  const dialog = $('diagnostic-tools'), select = $('cache-profile'), status = $('diagnostic-status');
  const apply = $('apply-cache'), save = $('debug-export'), load = $('debug-import'), file = $('debug-file');
  const close = $('diagnostic-close');
  const {profile, supportedProfiles, limits} = runtime.diagnostics.readCacheProfile();
  board.cacheProfile = profile;
  board.readFont = (digest, size) => fontReader(runtime)(digest, size);
  $('limits').textContent = describeDemoCacheLimits(limits);
  for (const key of ['default', ...supportedProfiles]) select.add(new Option(DEMO_CACHE_PROFILE_LABELS[key], key));
  select.value = profile;

  let busy = false;
  const usage = $('cache-usage');
  if (runtime.readBuildInfo().features.diagnosticCacheUsage) {
    let timer;
    const sample = () => {
      if (document.hidden || busy) return;
      try {
        const text = describeDemoCacheUsage(runtime.diagnostics.readCacheUsage());
        if (usage.textContent !== text) usage.textContent = text;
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
    save.disabled = load.disabled = file.disabled = select.disabled = close.disabled = busy;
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
    return captureBoardFile(runtime, profile, {fonts: await readBuiltinFontCatalog()});
  };
  async function replace(imported, message) {
    await host.replace({profile: select.value, board: imported, name: board.name});
    host.current.openDiagnostics(message);
  }

  board.openDiagnostics = (message = '') => {
    closeMenu();
    report(message);
    select.value = profile;
    sync();
    openPanel();
  };
  const entry = $('diagnostic-open');
  entry.hidden = false;
  entry.onclick = () => board.openDiagnostics();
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
  load.onclick = () => file.click();
  file.onchange = () => {
    const selected = file.files[0];
    file.value = '';
    if (selected) void run('正在校验诊断文件…', async () => {
      await replace(await readBoardFile(selected), '画板已从诊断文件恢复，撤销历史重新开始。');
    });
  };
}
