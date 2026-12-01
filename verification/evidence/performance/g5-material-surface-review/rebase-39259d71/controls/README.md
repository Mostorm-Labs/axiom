# Web demo panel read counts

This probe runs the installed standard demo in three fresh pages. It moves the camera six times using `panBy(3,1)`, first on an empty board, then with a 2×2 or 32×32 empty table selected. Between commands it waits for two animation callbacks. It checks the final camera, object count and selection and requires a clean SDK stamped with the revision supplied to the runner.

The runner inserts observation code into the fetched HTML inside its own browser. For each panel refresh it records synchronous facade JSON commands. It measures the full UTF-8 response to each table read and counts actual visits in the two full-table checks, including early exits. The command list excludes the separate text adapter, which uses dedicated WASM entry points. The frame and listener-state counts include SDK render opportunities within the recording interval. Listener-state calls are attributed to the unminified dispatcher using its JavaScript stack. These observations count work. They do not time frames, native calls, input latency or GPU work.

Use the verification Playwright installation and a matching, already served Web SDK. Set `CHROME_EXECUTABLE` when using a system Chrome, or `PLAYWRIGHT_MODULE` to select the absolute path of a Playwright module from another checkout.

```sh
node count.mjs "$AXIOM_DEMO_URL" counts.json 39259d71d20b1048e0e4d86ccda1aa2a4b350abf
```

## Measured counts on 39259d71

Chrome 158.0.8127.38 ran the clean main SDK. Every case recorded 12 calls to the SDK frame pump, 12 state reads by its one active state listener, and six panel refreshes. The camera moved from (0,0) to (−18,−6) at scale 1. Semantic generation and selection revision stayed constant within each case.

| Selected table | Panel JSON commands | Cells returned | Table response bytes | Visits in the two table checks |
| --- | ---: | ---: | ---: | ---: |
| Empty board | 42 | 0 | 0 | 0 |
| 2×2 | 48 | 24 | 4,926 | 48 |
| 32×32 | 48 | 6,144 | 446,826 | 12,288 |

Each table refresh sent two selection requests and one request each for state, selected image, cropping, table details, appearance and background. The two table checks inspect mixed fills and clearable text. The fixture uses identical fills and empty cells, so each check visits all cells. The 12 dispatcher reads are counted separately from the panel commands.

The repeated state/selection requests and full selected-table snapshot already existed at 5e182016. The recent toolbar adds the fill/text scans. The standard demo can refresh table details when their edit or selection inputs change and continue moving the toolbar with the submitted viewport. A local first step is to pass the state and selection already in the callback to the appearance-default decision.

In the SDK, both the state and selection commands obtain a full control snapshot and independently request a selection summary. The control snapshot itself computes that summary. The state command also reads the full table snapshot to return its three active IDs. These are source-level consequences of the counted calls. The probe does not separately measure native copies, selection traversal, or their durations.
