// Document-space anchor for the optional drawing indicator.
export function shapeLanding({shape, width, height, transform:[a, b, c, d, tx, ty]}) {
  const wide = width >= 120 && height >= 80;
  const x = width * (wide && shape !== 'triangle' ? .35 : .5);
  const y = height * (shape === 'triangle' ? .65 : wide ? .36 : .5);
  return {x: a * x + c * y + tx, y: b * x + d * y + ty};
}

// Only visit objects that the Controller actually accepted in this batch.
export function committedLandings(changes, receipt) {
  const applied = new Set(receipt.results.filter(row => row.status === 'applied').map(row => row.id));
  const points = [];
  for (const {after} of changes) {
    if (!after || !applied.has(after.id) || after.transform?.length !== 6) continue;
    let point;
    if (after.kind === 'shape') point = shapeLanding(after);
    if (after.kind === 'roundStroke' && after.knots?.length) {
      const [x, y] = after.knots.at(-1);
      const [a,b,c,d,tx,ty] = after.transform;
      point = {x:a*x + c*y + tx, y:b*x + d*y + ty};
    }
    if (point && Number.isFinite(point.x) && Number.isFinite(point.y)) points.push(point);
  }
  return points;
}
