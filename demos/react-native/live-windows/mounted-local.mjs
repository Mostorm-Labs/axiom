import {createLiveAgent} from '../../../packages/axiom-live/index.mjs';
import {createLoopbackSocketFactory} from '../src/demo-live-native-socket.mjs';
import {createWindowsLiveHost} from './host.mjs';

export function createMountedLocalLive({native, port, controller, isCurrent, onState, onWrite}) {
  const url = `ws://127.0.0.1:${port}/`;
  const factory = createLoopbackSocketFactory(native);
  let epoch = 0;
  let host;
  let closing = Promise.resolve();

  const revoke = () => {
    ++epoch;
    const previous = host;
    host = undefined;
    previous?.revoke();
    closing = factory.shutdown();
    void closing.catch(() => {});
    onState('stopped');
  };

  const grant = async () => {
    if (host || !isCurrent()) return;
    const revision = ++epoch;
    const allowed = () => epoch === revision && isCurrent();
    onState('connecting');
    try {
      await closing;
      const [credential, generation] = await Promise.all([native.readLocalCredential(), native.newId()]);
      if (!allowed()) throw new Error('GRANT_CANCELLED');
      if (!/^[a-f0-9]{64}$/.test(credential) || !/^[a-f0-9]{32}$/.test(generation)) throw new Error('LIVE_CONFIG_INVALID');
      class Socket {
        readyState = 0;
        constructor(address) {
          if (address !== url || !allowed()) throw new Error('LIVE_ACCESS_DENIED');
          void factory.open().then(socket => {
            if (this.readyState === 3 || !allowed()) { socket.close(); this.close(); return; }
            this.socket = socket;
            socket.onmessage = event => this.onmessage?.(event);
            socket.onclose = () => this.close();
            this.readyState = 1;
            this.onopen?.();
          }, () => this.close());
        }
        send(value) { this.socket.send(value); }
        close() {
          if (this.readyState === 3) return;
          this.readyState = 3;
          if (this.socket) this.socket.close();
          else factory.cancel();
          this.onclose?.();
        }
      }
      host = createWindowsLiveHost({onWrite, createAgent: options => createLiveAgent({...options,
        reconnectDelay:null, newGeneration: () => generation}), newId: () => native.newId(), WebSocket:Socket,
        onState: state => {
          if (epoch !== revision || !host || state === 'connecting') return;
          if (state === 'disconnected' || state === 'stopped') {
            revoke();
            onState('disconnected');
          } else onState(state);
        }});
      await host.grantLoopback({controller,url,token:credential,isCurrent:allowed});
    } catch {
      if (epoch !== revision) return;
      revoke();
      onState('disconnected');
    }
  };
  return Object.freeze({grant,revoke,get target() { return host?.target ?? null; }});
}
