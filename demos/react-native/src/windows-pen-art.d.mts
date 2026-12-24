export type WindowsPenKind = 'round'|'marker'|'fountain'|'crayon'|'eraser'|'pencil'|'chalk'|'watercolor'|'laser';
export const windowsPenDefaults: Partial<Record<WindowsPenKind,string>>;
export function windowsPenSvg(kind:WindowsPenKind,color:string,dark:boolean,active:boolean):string;
export function windowsPenUri(kind:WindowsPenKind,color:string,dark:boolean,active:boolean,windows:boolean):string;
export function windowsPenMatrix(edge:'top'|'right'|'bottom'|'left'):number[] | undefined;
export function windowsPenOverlayFrame(edge:'top'|'right'|'bottom'|'left',bounds:readonly [number,number,number,number],
  pens:readonly {offset:number;raise:number;svg:string}[],slot?:number):string | undefined;
export function windowsVectorUri(svg:string,windows:boolean):string;
