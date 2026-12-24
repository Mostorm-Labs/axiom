// Close the isolated browser before deleting its profile, including on Windows.
export async function closeBrowser(browser, socket) {
  if (!browser || !browser.pid || browser.exitCode !== null || browser.signalCode !== null) return;
  const waitForExit = ms => new Promise(resolve => {
    const done = () => { clearTimeout(timer); browser.removeListener('exit', done); resolve(true); };
    const timer = setTimeout(() => { browser.removeListener('exit', done); resolve(false); }, ms);
    browser.once('exit', done);
    if (browser.exitCode !== null || browser.signalCode !== null) done();
  });
  const exited = waitForExit(30000);
  if (socket?.readyState === WebSocket.OPEN) {
    socket.send(JSON.stringify({id: 2147483647, method: 'Browser.close', params: {}}));
  } else {
    browser.kill();
  }
  if (await exited) return;
  const killed = waitForExit(10000);
  browser.kill();
  if (!await killed) throw Error('Browser did not exit during cleanup');
}
