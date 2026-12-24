// Document-space anchor for the optional drawing indicator.
export function shapeLanding({shape, width, height, transform:[a, b, c, d, tx, ty]}) {
  const wide = width >= 120 && height >= 80;
  const x = width * (wide && shape !== 'triangle' ? .35 : .5);
  const y = height * (shape === 'triangle' ? .65 : wide ? .36 : .5);
  return {x: a * x + c * y + tx, y: b * x + d * y + ty};
}
