// Observe both the process status and its stderr pipe before recording diagnostics.
// A descendant can retain the pipe briefly after the browser process has exited.
export function closeChrome(browser, sendClose, diagnostics, observation, timeoutMs=30000) {
  return new Promise((resolve,reject)=>{
    let timer;
    const cleanup=()=>{clearTimeout(timer);browser.removeListener('exit',onExit);browser.removeListener('close',onClose);};
    const onExit=(code,signal)=>{observation.browserExit={code,signal};};
    const onClose=(code,signal)=>{
      cleanup();onExit(code,signal);observation.shutdown=diagnostics();
      code===0&&!signal?resolve():reject(Error(`Chrome exit: ${code}/${signal}`));
    };
    timer=setTimeout(()=>{
      cleanup();observation.shutdown=diagnostics();reject(Error('Chrome exit timeout'));
    },timeoutMs);
    browser.once('exit',onExit);browser.once('close',onClose);
    if(browser.exitCode!==null||browser.signalCode!==null){
      onExit(browser.exitCode,browser.signalCode);
      if(browser.stderr?.readableEnded)onClose(browser.exitCode,browser.signalCode);
      return;
    }
    try{sendClose();}catch(error){cleanup();observation.shutdown=diagnostics();reject(error);}
  });
}
