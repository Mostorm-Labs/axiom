// Produces a Scene JSON patch for a new, empty board. The CLI applies it.
import {writeFile} from 'node:fs/promises';
import {pathToFileURL} from 'node:url';

const palettes = Object.freeze({
  calm: {fill:[0.87,0.93,1,1], ink:[0.12,0.22,0.38,1]},
  warm: {fill:[1,0.91,0.75,1], ink:[0.4,0.22,0.14,1]},
});
const id = n => n.toString(16).padStart(32,'0');
const fontId = 'bd33d3f01e91dea357eb3d95bbcfd0f5';

export function twoStep({style, first, second}) {
  if (!Object.hasOwn(palettes, style)) throw Error('style must be calm or warm');
  for (const label of [first, second]) {
    if (typeof label !== 'string' || !/^[A-Za-z0-9 ]{1,12}$/.test(label) || !label.trim())
      throw Error('labels must be 1–12 ASCII letters, digits or spaces and not blank');
  }
  const {fill, ink} = palettes[style];
  const shape = (n,x) => ({id:id(n),kind:'shape',transform:[1,0,0,1,x,60],shape:'rectangle',width:150,height:80,
    style:{fill:[...fill],stroke:[...ink],fillEnabled:true,strokeEnabled:true,strokeWidth:2,opacity:1}});
  const text = (n,x,content) => ({id:id(n),kind:'text',transform:[1,0,0,1,x,90],width:126,content,fontId});
  const connector = {id:id(5),kind:'connector',transform:[1,0,0,1,0,0],
    start:{objectId:id(1),port:2},end:{objectId:id(2),port:4},routing:1,bend:0,startMarker:1,endMarker:2,
    style:{stroke:{color:[...ink],width:2},opacity:1}};
  return [shape(1,40),shape(2,270),text(3,52,first),text(4,282,second),connector]
    .map(after => ({action:'add',after}));
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  try {
    if (process.argv.length !== 6) throw Error('usage: node two-step.mjs <calm|warm> <first> <second> <new-patch.json>');
    const [, , style, first, second, output] = process.argv;
    await writeFile(output, JSON.stringify(twoStep({style,first,second}),null,2)+'\n',{flag:'wx'});
  } catch (error) { console.error(error.message); process.exitCode = 1; }
}
