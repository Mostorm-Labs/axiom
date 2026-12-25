// The Demo keeps each board's Runtime mounted so switching preserves its
// local history, selection, and camera. Only the active board receives input.
export function createDemoBoardHost({container, source, newOptions, onSwitch = () => {}}) {
  const boards = [];
  let active;
  let pending = false;

  function show(board, visible) {
    board.view.style.visibility = visible ? '' : 'hidden';
    board.view.inert = !visible;
    board.view.setAttribute('aria-hidden', String(!visible));
  }

  function activate(board) {
    if (active && active !== board) { active.stopLive?.(); show(active, false); }
    active = board;
    show(board, true);
    requestAnimationFrame(() => { if (active === board) board.view.contentWindow?.focus(); });
    onSwitch(board);
  }

  async function stage(preset, options, replace) {
    if (pending) throw new Error('画板正在初始化，请稍候');
    active?.assertIdle();
    pending = true;
    const previous = active;
    const frame = document.createElement('iframe');
    frame.className = 'axiom-demo-board-frame';
    frame.title = 'Axiom 画板';
    frame.dataset.loading = '';
    const next = {view: frame, name: options?.name ?? '', options};
    show(next, false);
    let timeout;
    try {
      const ready = new Promise((resolve, reject) => {
        frame.axiomDemoBoard = {host: api, board: next, preset, options, ready: resolve, fail: reject};
        timeout = setTimeout(() => reject(new Error('画板加载超时')), 60000);
      });
      frame.src = source;
      container.append(frame);
      Object.assign(next, await ready);
      previous?.assertIdle();
      if (replace && previous) {
        previous.stopLive?.();
        await previous.close();
        boards.splice(boards.indexOf(previous), 1, next);
        previous.view.remove();
      } else {
        boards.push(next);
      }
      delete frame.dataset.loading;
      activate(next);
    } catch (error) {
      await next.close?.().catch(() => {});
      frame.remove();
      throw error;
    } finally {
      clearTimeout(timeout);
      delete frame.axiomDemoBoard;
      pending = false;
    }
  }

  const api = {
    get current() { return active; },
    list: () => [...boards],
    initialize(board) {
      boards.push(board);
      activate(board);
    },
    create: preset => stage(preset, newOptions?.(active), false),
    openProject: options => stage(null, options, false),
    replace: options => stage(null, options, true),
    switchTo(board) {
      if (pending || !boards.includes(board)) throw new Error('画板暂不可切换');
      if (active === board) return;
      active?.assertIdle();
      activate(board);
    },
  };
  return api;
}
