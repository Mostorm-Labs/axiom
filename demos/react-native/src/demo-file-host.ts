import type {Controller} from '../../../sdk/api/axiom.mjs';
import type {DiagnosticCompression, DiagnosticFonts} from '../../shared/demo-board-file.mjs';

export type ImageMime = Parameters<Controller['importImage']>[1];

export interface DemoFileHost {
  readFont?(relativePath: string): Promise<Uint8Array | null>;
  pickImage?(): Promise<{bytes: Uint8Array; mime: ImageMime} | null>;
  pickProject?(): Promise<Uint8Array | null>;
  shareImage?(filename: string, bytes: Uint8Array): Promise<void>;
  pickDiagnostic?(): Promise<Uint8Array | null>;
  shareDiagnostic?(bytes: Uint8Array): Promise<void>;
  diagnosticFonts?(): Promise<DiagnosticFonts>;
  diagnosticCompression?: DiagnosticCompression;
}

const base64Alphabet = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';

export function decodeImageBytes(base64: string): Uint8Array {
  const padding = base64.endsWith('==') ? 2 : base64.endsWith('=') ? 1 : 0;
  const bytes = new Uint8Array(base64.length / 4 * 3 - padding);
  for (let source = 0, target = 0; source < base64.length; source += 4) {
    const a = base64Alphabet.indexOf(base64[source]);
    const b = base64Alphabet.indexOf(base64[source + 1]);
    const c = base64Alphabet.indexOf(base64[source + 2]);
    const d = base64Alphabet.indexOf(base64[source + 3]);
    bytes[target++] = (a << 2) | (b >> 4);
    if (target < bytes.length) bytes[target++] = (b << 4) | (c >> 2);
    if (target < bytes.length) bytes[target++] = (c << 6) | d;
  }
  return bytes;
}

export function encodeImageBytes(bytes: Uint8Array): string {
  const chunks: string[] = [];
  for (let offset = 0; offset < bytes.length; offset += 12288) {
    let chunk = '';
    for (let i = offset; i < Math.min(offset + 12288, bytes.length); i += 3) {
      const a = bytes[i], b = bytes[i + 1] ?? 0, c = bytes[i + 2] ?? 0;
      chunk += base64Alphabet[a >> 2] + base64Alphabet[((a & 3) << 4) | (b >> 4)]
        + (i + 1 < bytes.length ? base64Alphabet[((b & 15) << 2) | (c >> 6)] : '=')
        + (i + 2 < bytes.length ? base64Alphabet[c & 63] : '=');
    }
    chunks.push(chunk);
  }
  return chunks.join('');
}
