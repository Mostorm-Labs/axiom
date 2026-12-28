import type {DiagnosticsOptions} from '../axiom.mjs';

export function navigationControl(kind:'panConstraint'|'canvasBounds', options:unknown):Record<string, unknown>;
export function copyValue<T>(value: T): T;
export function copyDiagnosticsOptions(options: unknown): DiagnosticsOptions | undefined;
