# OpenCode Go usage fixtures (simulator)

Fake `/zen/go/v1/usage` JSON bodies for host tests and the `host_plan_monitor`
stub. **No API keys** — never put a real Bearer token or production key here.

| File | Purpose |
| --- | --- |
| `usage_ok.json` | Happy path: rolling / weekly / monthly with `status=ok` |
| `usage_rate_limited.json` | Rolling window `rate-limited` at 100% |
| `usage_partial.json` | Only `rolling` present (parser still OK) |
| `usage_malformed.json` | Missing `usage` object → parse fail |

The host unit test (`test_opencode_parse`) feeds these into the real
`opencode_go_parse_body`. The sim stub loads `usage_ok.json` by default when
`opencode_go_fetch` is called with the fake key `test-key`.
