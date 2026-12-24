export type CanvasMode = {mode:'visible'|'manual'|'auto';request?:string;holding?:boolean};
type CanvasEvent = {type:'hide'|'restore'} | {type:'begin'|'expire';request:string} | {type:'end';request:string;success:boolean};
export const initialCanvasMode:CanvasMode;
export function canvasMode(state:CanvasMode,event:CanvasEvent):CanvasMode;
export function windowsFlatToolbar(width:number,titleWidth:number,rightWidth:number,compact:boolean,gutter:number):{
  available:number;stacked:boolean;cell:number;height:number;history:boolean;hand:boolean;eraser:boolean;pens:number;
};
