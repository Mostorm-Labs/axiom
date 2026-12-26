// Windows helpers accept local, fully qualified drive paths only. Python
// verifies each directory component and the open handle's identity.
const windows = process.platform === 'win32';
export const absolute = value => typeof value === 'string' &&
  (windows ? /^[A-Za-z]:[\\/]/.test(value) : value.startsWith('/'));
export const helperArgs = windows ? ['-I', '-B', '-S', '-X', 'utf8', '-u'] : ['-u'];
