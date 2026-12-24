const windowsPenDefaults = {
  round: "#419CFF",
  marker: "#FFC338",
  fountain: "#A17AF5",
  crayon: "#FF6355",
  eraser: "#969BAD",
  pencil: "#000000",
  chalk: "#36D18F",
  watercolor: "#19B9EA",
  laser: "#FB517E"
};
const tips = {
  round: '<rect x="20" y="2" width="14" height="30" rx="7" fill="INK"/>',
  marker: '<path d="M13 29v-16q0-3 3-4l22-8q3-1 3 3v25z" fill="INK"/>',
  fountain: '<path d="M27 0l16 24-7 18h-18l-7-18z" fill="INK" stroke="RIM" stroke-width="1"/><rect x="26" y="4" width="2" height="20" rx="1" fill="DETAIL"/><circle cx="27" cy="23" r="4" fill="DETAIL"/>',
  crayon: '<path d="M13 29l8-25q1-2 3-2h6q2 0 3 2l8 25z" fill="INK"/>',
  eraser: '<rect x="10" y="1" width="34" height="38" rx="7" fill="#F5F2ED"/>',
  pencil: '<path d="M14 19l12-22q1-2 2 0l12 22q-7-3-8 1-5-4-10 0-4-3-8-1z" fill="#EFC594"/><path d="M22 4l4-7q1-2 2 0l4 7z" fill="INK"/>',
  chalk: '<rect x="15" y="0" width="24" height="19" rx="3" fill="INK"/><rect x="15" y="0" width="24" height="5" rx="3" fill="SAMPLE"/>',
  watercolor: '<path d="M17 19c-9-10 11-12 13-25 3 9 15 16 7 25z" fill="INK"/><path d="M17 19q-5-7 10-14-8 9-3 14z" fill="SAMPLE"/>',
  laser: '<rect x="14" y="7" width="26" height="12" rx="4" fill="#92949F"/><rect x="19" y="5" width="16" height="5" rx="2" fill="#393A43"/><circle cx="27" cy="-2" r="5" fill="INK"/><circle cx="27" cy="-2" r="2" fill="#FFF8ED"/>'
};
const samples = {
  round: '<path d="M14 66c9-17 17 7 26-10" fill="none" stroke="SAMPLE" stroke-width="4"/>',
  marker: '<path d="M13 63l29-10-3 9-28 10z" fill="SAMPLE" opacity=".8"/>',
  fountain: '<path d="M12 87c6-6 13-18 20-17 8 2-9 15-3 14q5 0 13-7c-5 7-13 14-18 11-7-3 9-17 3-13q-6 3-15 12z" fill="SAMPLE"/>',
  crayon: '<path d="M14 66l8-11-2 13 13-13-3 12 10-9" fill="none" stroke="SAMPLE" stroke-width="3.4"/>',
  eraser: '<path d="M13 66l7-3m15-5l6-3" fill="none" stroke="SAMPLE" stroke-width="3"/><circle cx="27" cy="61" r="7" fill="none" stroke="#E3E6EE" stroke-width="1.8"/>',
  pencil: '<path d="M14 63l13-9m-10 14l19-14m-11 15l15-11" fill="none" stroke="SAMPLE" stroke-width="1.7"/>',
  chalk: '<ellipse fill="SAMPLE" cx="13.6" cy="64.6" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="30.85" cy="56.53133878747449" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="20.1" cy="65.76536504294643" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="36.6" cy="56.43564555865044" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="25.85" cy="58.43160179115259" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="15.1" cy="67.5963060020743" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="31.6" cy="57.79584322149742" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="20.85" cy="60.362776643267885" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="38.1" cy="59.86975314987189" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="26.6" cy="59.165084917377065" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="15.85" cy="62.32180738783991" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="33.1" cy="61.6244711860132" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="21.6" cy="60.547743019877274" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="38.85" cy="54.78526983514489" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="28.1" cy="63.339736779615784" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="16.6" cy="61.9480125478794" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="33.85" cy="56.78941682690348" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="23.1" cy="65.01534813112556" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="39.6" cy="53.8498557105946" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="28.85" cy="58.81022777086738" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="18.1" cy="66.65162763995376" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="34.6" cy="55.29694953016709" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="23.85" cy="60.84346178999552" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="41.1" cy="58.72941764260151" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="29.6" cy="56.77263723423389" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="18.85" cy="62.884713783627795" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="36.1" cy="60.290069277610954" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="24.6" cy="58.27988406099449" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="13.85" cy="64.92947265957034" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="31.1" cy="61.81542462453993" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="19.6" cy="59.82123806101377" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="36.85" cy="57.45318096730844" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="26.1" cy="63.307792353069104" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="14.6" cy="61.39879641392864" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="31.85" cy="59.4912951440412" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="21.1" cy="64.7699172041421" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="37.6" cy="53.49417770532593" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="26.85" cy="61.519345577131176" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="16.1" cy="66.2049437065748" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="32.6" cy="55.148500530270134" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="21.85" cy="63.53299568898904" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="39.1" cy="58.09637460877234" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="27.6" cy="56.842368706326226" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="16.85" cy="65.52809926333587" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="34.1" cy="59.488024575055434" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="22.6" cy="58.57586329154995" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="39.85" cy="57.98075525503364" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="29.1" cy="60.86396975869507" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="17.6" cy="60.34854151296194" rx="0.6" ry="0.6"/><ellipse fill="SAMPLE" cx="34.85" cy="59.927359358939185" rx="0.85" ry="0.85"/><ellipse fill="SAMPLE" cx="24.1" cy="62.22849391826188" rx="1.1" ry="1.1"/><ellipse fill="SAMPLE" cx="40.6" cy="52.6394426196702" rx="0.6" ry="0.6"/>',
  watercolor: '<path d="M16 65q5-11 12-4t10-4" fill="none" stroke="SAMPLE" stroke-width="8" opacity=".34"/><path d="M15 64q7-8 13-2t11-5" fill="none" stroke="SAMPLE" stroke-width="3" opacity=".82"/>',
  laser: '<path d="M14 66q13-1 21-8" fill="none" stroke="SAMPLE" stroke-width="3" opacity=".55"/><circle cx="35.5" cy="58.5" r="4.5" fill="SAMPLE"/><circle cx="35.5" cy="58.5" r="1.5" fill="#FFFFFF"/>'
};
function base64(input) {
  const alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  let result = "";
  for (let i = 0; i < input.length; i += 3) {
    const a = input.charCodeAt(i), b = input.charCodeAt(i + 1), c = input.charCodeAt(i + 2);
    result += alphabet[a >> 2] + alphabet[(a & 3) << 4 | (Number.isNaN(b) ? 0 : b >> 4)] + (Number.isNaN(b) ? "=" : alphabet[(b & 15) << 2 | (Number.isNaN(c) ? 0 : c >> 6)]) + (Number.isNaN(c) ? "=" : alphabet[c & 63]);
  }
  return result;
}
function windowsPenSvg(kind, color, dark, active) {
  const ink = /^#[0-9a-f]{6}$/i.test(color) ? color : "#202126";
  const rgb = [1, 3, 5].map((i) => parseInt(ink.slice(i, i + 2), 16) / 255).map((c) => c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4);
  const light = 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2];
  const detail = light < 0.18 ? "#F5F6FB" : "#10121B", rim = light < 0.18 ? "#A5ADBD" : light > 0.72 ? "#777F90" : "none";
  const mixed = "#" + [1, 3, 5].map(i => Math.round(parseInt(ink.slice(i,i+2),16)*.65+255*.35).toString(16).padStart(2,"0")).join("");
  const sample = kind === "fountain" ? light < 0.08 ? "#A5ADBD" : ink : mixed;
  const fountain = kind === "fountain", offset = fountain ? 16 : 0;
  const body = `<rect x="9" y="${18 + offset}" width="36" height="24" rx="8" fill="#64656E"/><rect x="5" y="${27 + offset}" width="44" height="90" rx="10" fill="${dark ? "#393A42" : "#E9ECF4"}" stroke="${dark ? "#FFFFFF" : "#222842"}" stroke-opacity="${dark ? ".125" : ".133"}" stroke-width="1"/><rect x="16" y="${36 + offset}" width="22" height="5" rx="3" fill="${ink}"/>`;
  const grooves = `<rect x="16" y="${50 + offset}" width="22" height="2" rx="1" fill="${dark ? "#22232B" : "#CFD0D6"}"/><rect x="16" y="${56 + offset}" width="22" height="2" rx="1" fill="${dark ? "#22232B" : "#CFD0D6"}"/>`;
  const tip = tips[kind].replaceAll("INK", ink).replaceAll("DETAIL", detail).replaceAll("RIM", rim).replaceAll("SAMPLE", sample);
  const layers = ["pencil", "chalk", "watercolor", "laser"].includes(kind) ? body + tip : tip + body;
  return `<svg xmlns="http://www.w3.org/2000/svg" width="54" height="118" viewBox="0 0 54 118" stroke-linecap="round" stroke-linejoin="round">${layers}${active ? samples[kind].replaceAll("SAMPLE", sample) : grooves}</svg>`;
}
// RNW applies transforms around the top-left; map a 56×108 cell to the
// canvas-facing bounds on each edge. This is independent of screen DPI.
function windowsPenMatrix(edge) {
  if(edge === "left") return [0,1,0,0,-1,0,0,0,0,0,1,0,108,0,0,1];
  if(edge === "right") return [0,-1,0,0,1,0,0,0,0,0,1,0,0,56,0,1];
  if(edge === "top") return [-1,0,0,0,0,-1,0,0,0,0,1,0,56,108,0,1];
  return undefined;
}
function windowsPenUri(kind, color, dark, active, windows) {
  return windowsVectorUri(windowsPenSvg(kind, color, dark, active),windows);
}
function windowsVectorUri(svg,windows) {
  return (windows ? "axiom-demo-icon:" : "data:image/svg+xml;base64,") + base64(svg);
}

function windowsPenOverlayFrame(edge, [x, y, width, height], pens, slot = 56) {
  // The native layer overlaps the 66-point shell by two points to cover the
  // outside edge. Its pixels and hit region come from the vector artwork.
  const scale = slot / 56;
  const left = edge === 'left' ? 64 * scale : 0;
  const top = edge === 'top' ? 64 * scale : 0;
  const w = edge === 'right' ? Math.min(width, 44 * scale) : width - left;
  const h = edge === 'bottom' ? Math.min(height, 44 * scale) : height - top;
  const vertical = edge === 'left' || edge === 'right';
  const extent = vertical ? height : width;
  const matrix = windowsPenMatrix(edge);
  const [a, b, c, d, tx, ty] = matrix ? [matrix[0], matrix[1], matrix[4], matrix[5], matrix[12], matrix[13]] : [1, 0, 0, 1, 0, 0];
  const items = pens.filter(({offset}) => offset + slot > 0 && offset < extent).map(({offset, raise, svg}) => {
    const lift = 36 - raise;
    return [a*scale,b*scale,c*scale,d*scale,(tx + a + c * lift)*scale + (vertical ? 0 : offset) - left,
      (ty + b + d * lift)*scale + (vertical ? offset : 0) - top, svg];
  });
  return w > 0 && h > 0 && items.length ? JSON.stringify([x + left, y + top, w, h, items]) : undefined;
}
export {
  windowsPenDefaults,
  windowsPenMatrix,
  windowsPenSvg,
  windowsPenUri,
  windowsPenOverlayFrame,
  windowsVectorUri
};
