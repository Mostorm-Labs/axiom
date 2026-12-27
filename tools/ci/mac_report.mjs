// Paired with the ordinary TAP reporter. Count actual leaf tests by source,
// so an extra pass in another file can never cover an omitted suite.
import {relative} from 'node:path';

export default async function* report(events) {
  const counts = Object.create(null);
  for await (const {type, data} of events) {
    if (type === 'test:pass' && !data.skip && !data.todo && data.details.type === 'test') {
      const name = relative(process.cwd(), data.file);
      counts[name] = (counts[name] || 0) + 1;
    }
  }
  yield JSON.stringify(counts);
}
