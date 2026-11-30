import {readBoardFile} from './board-file.mjs';

const boardContainer = document.getElementById('debug-board');
const toggle = document.getElementById('debug-toggle');
const tools = document.getElementById('diagnostic-tools');
const profile = document.getElementById('cache-profile');
const applyButton = document.getElementById('apply-cache');
const exportButton = document.getElementById('debug-export');
const importButton = document.getElementById('debug-import');
const file = document.getElementById('debug-file');
const status = document.getElementById('diagnostic-status');
const limits = document.getElementById('limits');
let current;

function showTools(open) {
  tools.hidden = !open;
  toggle.setAttribute('aria-expanded',String(open));
}
toggle.onclick = () => showTools(tools.hidden);
document.addEventListener('keydown', event => {
  if (event.key !== 'Escape' || event.defaultPrevented || tools.hidden) return;
  showTools(false);
  toggle.focus();
});

function lock(locked) {
  if (current) current.frame.inert = locked;
  exportButton.disabled = importButton.disabled = file.disabled = profile.disabled = locked || !current;
  applyButton.disabled = locked || !current || profile.value === current.profile;
}

function report(message, error = false) {
  status.textContent = message;
  status.dataset.error = String(error);
}

async function run(message, action) {
  lock(true);
  report(message);
  try {
    await action();
  } catch (error) {
    report(error.message || String(error), true);
  } finally {
    lock(false);
  }
}

async function openBoard(nextProfile, board) {
  const frame = document.createElement('iframe');
  frame.title = 'Axiom 画板';
  frame.inert = true;
  frame.dataset.loading = '';
  let timeout;
  let diagnostics;
  try {
    const ready = new Promise((resolve, reject) => {
      const finish = callback => value => {
        clearTimeout(timeout);
        delete frame.axiomDiagnosticRequest;
        callback(value);
      };
      const fail = finish(reject);
      frame.axiomDiagnosticRequest = {profile: nextProfile, board, ready: finish(resolve), fail};
      timeout = setTimeout(() => fail(new Error('画板加载超时。')), 45000);
    });
    frame.src = './example.html';
    boardContainer.append(frame);
    diagnostics = await ready;
    if (current) {
      await current.diagnostics.close();
      current.frame.remove();
    }
    current = {frame, diagnostics, profile: nextProfile};
    delete frame.dataset.loading;
    const {optionalMiB, sharedMiB, entryMiB} = diagnostics.limits;
    limits.textContent = `缓存 ${optionalMiB} MiB · 共享上限 ${sharedMiB} MiB · 单项 ${entryMiB} MiB`;
  } catch (error) {
    if (diagnostics) await diagnostics.close().catch(() => {});
    frame.remove();
    throw error;
  } finally {
    clearTimeout(timeout);
  }
}

profile.onchange = () => lock(false);
applyButton.onclick = () => void run('正在用当前画板重开…', async () => {
  const board = await readBoardFile(await current.diagnostics.capture());
  await openBoard(profile.value, board);
  report('已应用缓存档位，撤销历史重新开始。');
});
exportButton.onclick = () => void run('正在读取快照和资源…', async () => {
  const blob = await current.diagnostics.capture();
  const url = URL.createObjectURL(blob);
  const link = document.createElement('a');
  link.href = url;
  link.download = 'axiom-board.axiom-debug';
  document.body.append(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 60000);
  report('诊断文件已导出。');
});
importButton.onclick = () => file.click();
file.onchange = () => {
  const selected = file.files[0];
  file.value = '';
  if (selected) void run('正在校验诊断文件…', async () => {
    await openBoard(profile.value, await readBoardFile(selected));
    report('画板已从诊断文件恢复。');
  });
};

void run('正在载入画板…', async () => {
  await openBoard(profile.value);
  report('画板已就绪。');
});
