// Paired with the ordinary TAP reporter. Count actual tests by source,
// so an extra pass in another file can never cover an omitted suite.
import {relative} from 'node:path';

export default async function* report(events) {
  const counts = Object.create(null);
  for await (const {type, data} of events) {
    // Node 22 omits details.type for tests; suites still report type 'suite'.
    if (type === 'test:pass' && !data.skip && !data.todo && data.details.type !== 'suite') {
      const name = relative(process.cwd(), data.file);
      counts[name] = (counts[name] || 0) + 1;
    }
  }
  yield JSON.stringify(counts);
}
