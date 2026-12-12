import type {DiagnosticsOptions} from '../axiom.mjs';

export function copyValue<T>(value: T): T;
export function copyDiagnosticsOptions(options: unknown): DiagnosticsOptions | undefined;
