import type {DiagnosticsOptions} from '../axiom.mjs';

export function copyValue<T>(value: T): T;
export function copyDiagnosticsOptions(options: unknown): DiagnosticsOptions | undefined;
export function templateMethods(owner:string,
  send:(command:string,input:unknown)=>Promise<{value?:unknown}>):import('../axiom.mjs').TemplateMethods;
