import fs from 'node:fs';
import {pathToFileURL} from 'node:url';

export function compareLayouts(native, web) {
  const tolerance = 1 / 1024;
  let maxDifference = 0;
  const failures = [];
  for (const [name, result] of Object.entries({native, web})) {
    if (result.zeroWidthFailed !== true || result.scenarios?.length !== 4)
      throw Error(`${name}: missing scenario or zero-width failure`);
    for (const {lines, boxes} of result.scenarios) {
      if (!Number.isInteger(lines) || lines < 1 || boxes.length !== 5 ||
          boxes.some(box => box.length !== 4 || !box.every(Number.isFinite)))
        throw Error(`${name}: invalid lines or box geometry`);
    }
  }
  native.scenarios.forEach((a, i) => {
    const b = web.scenarios[i];
    if (a.lines !== b.lines) failures.push(`scenario ${i}: line count mismatch`);
    a.boxes.forEach((box, j) => box.forEach((value, k) => {
      const delta = Math.abs(value - b.boxes[j][k]);
      if (delta > tolerance) failures.push(`scenario ${i} box ${j} coordinate ${k}: ${value} vs ${b.boxes[j][k]}`);
      maxDifference = Math.max(maxDifference, delta);
    }));
  });
  return {tolerance, maxDifference, native, web, failures};
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const read = file => JSON.parse(fs.readFileSync(file, 'utf8'));
  const result = compareLayouts(read(process.argv[2]), read(process.argv[3]));
  console.log(JSON.stringify(result));
  if (result.failures.length) process.exitCode = 1;
}
