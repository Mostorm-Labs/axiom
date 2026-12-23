import type { Operation as OperationMessage } from './schema.mjs';
export type * from './schema.mjs';
export type Operation = OperationMessage;
export const Operation: {
  decode(bytes: Uint8Array): OperationMessage;
  encode(value: OperationMessage): Uint8Array;
};
