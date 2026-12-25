import {createLiveAgent} from './axiom-live.mjs';

// Each mounted board gets its own explicit grant, revoked before it is hidden.
export function installDemoLive({controller, board, container, signal}) {
  const button = document.createElement('button');
  button.type = 'button'; button.textContent = 'Live Agent';
  const dialog = document.createElement('dialog');
  dialog.innerHTML = `<form method="dialog"><h2>Live Agent</h2>
    <p>授权本机服务读取和修改当前画板。切换画板或停止会撤销授权。提交不代表保存。</p>
    <label>本机 WebSocket 地址 <input name="url" value="ws://127.0.0.1:8765" required></label><br>
    <label>令牌 <input name="token" type="password" autocomplete="off" required></label>
    <p data-state>已停止</p><p data-target></p><p data-error role="alert"></p>
    <button type="button" data-start>授权并连接</button>
    <button type="button" data-stop>停止并撤销</button><button>关闭</button></form>`;
  document.body.append(dialog); container.append(button);
  const form = dialog.querySelector('form'), state = dialog.querySelector('[data-state]'), error = dialog.querySelector('[data-error]');
  const labels = {stopped:'已停止', connecting:'正在连接', connected:'已连接并授权', reconnecting:'连接中断，正在重连'};
  const agent = createLiveAgent({controller, sessionId:crypto.randomUUID(), canvasId:crypto.randomUUID(),
    onState: value => { state.textContent = labels[value]; dialog.querySelector('[data-target]').textContent = agent.target ? JSON.stringify(agent.target) : ''; }});
  button.onclick = () => dialog.showModal();
  dialog.querySelector('[data-start]').onclick = () => {
    error.textContent = '';
    try { agent.start({url:form.elements.url.value, token:form.elements.token.value}); form.elements.token.value = ''; }
    catch (cause) { error.textContent = cause.message; }
  };
  dialog.querySelector('[data-stop]').onclick = () => { agent.stop(); form.elements.token.value = ''; };
  board.stopLive = () => { agent.stop(); form.elements.token.value = ''; dialog.close(); };
  signal.addEventListener('abort', board.stopLive, {once:true});
}
