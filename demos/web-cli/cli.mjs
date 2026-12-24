// Browser-only command interpreter. It holds routing and a borrowed read basis,
// never a document, permission policy, or Runtime implementation.
export const HELP = `targets                     List host-registered boards
select <name>               Explicitly select a board
capabilities                Show current permissions and supported operations
read                        Read scene and capture its complete basis
patch <JSON array>          Incremental changes; requires a fresh read
atomic <JSON array>         Atomic changes; requires a fresh read and capability
import <JSON scene>         Import a scene; requires a fresh read
preview                     Render selected board as PNG
export scene|png            Download last read scene or a new PNG
help                        Show this help
One command per line. JSON must occupy one line. A batch stops at the first error
or partial result. After every write, read and reconcile before another write.`;

const names = ['targets','select','capabilities','read','patch','atomic','import','preview','export','help'];
export function completions(prefix) { return names.filter(name => name.startsWith(prefix)); }

export function createCli({client, boards, onPreview = () => {}, onExport = () => {}}) {
  let selected = null, basis = null, scene = null;
  const clear = () => { basis = null; scene = null; };
  const board = () => { if (!selected) throw Error('SELECT_BOARD_FIRST'); return boards.get(selected); };
  const requireRead = () => { if (!basis) throw Error('READ_REQUIRED'); return basis; };
  const parse = text => { try { return JSON.parse(text); } catch { throw Error('INVALID_JSON'); } };
  async function execute(line) {
    const m = line.trim().match(/^(\S+)(?:\s+([\s\S]*))?$/);
    if (!m) return null;
    const [,command,arg=''] = m;
    if (command === 'help' && !arg) return HELP;
    if (command === 'targets' && !arg) return [...boards.keys()];
    if (command === 'select') {
      if (!boards.has(arg)) throw Error('UNKNOWN_BOARD');
      selected = arg; clear(); return {selected};
    }
    const target = board().target;
    if (command === 'capabilities' && !arg) return client.capabilities(target);
    if (command === 'read' && !arg) {
      clear(); const result = await client.execute({command:'live_read',target});
      basis = result.basis; scene = result.scene; return result;
    }
    if (command === 'patch' || command === 'atomic' || command === 'import') {
      const value = parse(arg), oldBasis = requireRead();
      clear();
      const request = command === 'import'
        ? {command:'live_import',target,basis:oldBasis,scene:value}
        : {command:command === 'atomic'?'live_patch_atomic':'live_patch',target,basis:oldBasis,changes:value};
      return client.execute(request);
    }
    if (command === 'preview' && !arg) {
      const png = await client.execute({command:'live_screenshot',target});
      await onPreview(png); return {mimeType:png.mimeType,width:png.width,height:png.height,generation:png.generation};
    }
    if (command === 'export' && arg === 'png') {
      const png = await client.execute({command:'live_screenshot',target});
      await onExport('png',png); return {exported:'png',generation:png.generation};
    }
    if (command === 'export' && arg === 'scene') {
      // Recheck read permission and obtain fresh state rather than exporting a cached grant.
      clear(); const result = await client.execute({command:'live_read',target});
      basis=result.basis; scene=result.scene; await onExport('scene',scene); return {exported:'scene',generation:result.generation};
    }
    throw Error('UNKNOWN_COMMAND_OR_ARGUMENTS');
  }
  async function batch(text, report = () => {}) {
    const lines = text.split(/\r?\n/); const results = [];
    for (let i=0; i<lines.length; i++) {
      const line = lines[i].trim(); if (!line || line.startsWith('#')) continue;
      try {
        const value = await execute(line); results.push({line:i+1,value}); report({line:i+1,value});
        if (value && typeof value === 'object' && value.status === 'failed') return {status:'stopped',line:i+1,results};
      } catch (error) {
        const code=error.code || error.message || String(error);
        report({line:i+1,error:code}); return {status:'stopped',line:i+1,error:code,results};
      }
    }
    return {status:'complete',results};
  }
  return Object.freeze({execute,batch, invalidate:clear, get selected(){return selected;}});
}
