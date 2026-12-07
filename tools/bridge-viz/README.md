# bridge-viz: live Web Serial dashboard

Zero-backend dashboard for the AT32F421 1-Wire bridge. The page talks to the
RP2040 tester over Web Serial, switches it into `viz` streaming, decodes the
raw register map and event journal in the browser and renders the bridge
state, sensors, chart, journal and diagnostics.

No build step, no server-side code, no dependencies.

## Requirements

- Chrome or Edge 89+ (Web Serial is not available in Firefox or Safari).
- A secure context: `http://localhost` / `http://127.0.0.1` or HTTPS.
- A full browser window: Chrome or Edge. Embedded Electron browsers (including
  Qoder's in-app Browser) expose `navigator.serial` but cannot show the system
  port chooser; `requestPort` then fails instantly with "No port selected by
  the user". Opening `index.html` from the filesystem fails the same way.
- One page per serial port: close other tabs or terminals (for example a
  PuTTY session) before connecting.

## Run

```sh
cd tools/bridge-viz
python -m http.server 8765
```

Open <http://127.0.0.1:8765/>, click **Connect** and pick the tester's USB
CDC port. The bridge RTC and journal keep local wall-clock time (UTC+3)
stored as Unix seconds, so the page answers the boot `TIME?` request with the
host clock plus that offset, then sends `viz 4`. Use **Demo** to render
synthetic samples without hardware.

## Controls

| Control | Action |
|---------|--------|
| Connect | open the tester's USB serial port and start streaming |
| Demo | synthetic samples generated in the page (no port needed) |
| Hz | 1..10 sample rate; changing it restarts the stream |
| RTC sync | `rtcset <unix>`: write the current local wall-clock time (UTC+3) to the bridge |
| Rescan | `cmd 1`: queue a 1-Wire ROM search |
| Pause | `cmd 4`/`cmd 5`: pause or resume the manager (label follows state) |
| Sensor row | `select <n>`: publish that DS18B20 scratchpad in `REG_SCRATCH` |
| show raw hex | dump the raw 256-byte register map |

Only one tester command runs at a time. While `viz` streams, the firmware
drains all input except `q`, so the page sends `q`, waits for
`{"viz":1,"bye":1}`, runs the queued command and restarts `viz`. A command
can therefore interrupt the stream for a fraction of a second.

## Protocol

One JSON object per line from the tester (see `tools/rp2040-tester/README.md`):

```json
{"viz":1,"t":123456,"hz":4,"khz":400,"utc":1764345600,"rst":7,
 "map":"5a0819...","log":"45545631...","lage":0}
```

- `map`: 256-byte register file as 512 hex characters. Decoded per
  `docs/register-map.md`; the map version byte (`0x08`) is shown next to the
  header.
- `log`: 256-byte journal blob as 512 hex characters, re-read every 2 s.
  `lage` is its age in milliseconds. Decoded per `docs/event-log.md`.
- Each blob's CRC is verified in the page: the map CRC-16/CCITT-FALSE over
  non-skipped bytes, the journal header and record CRCs independently.
- `{"viz":1,"bye":1}` ends the stream (the tester prints its prompt after it).
- `{"viz":1,"err":"map"}` means the register-map read failed; the page keeps
  the last good sample.

Live-only fields (`REG_DIAG_*`, health, counters) are inside the map CRC skip
ranges by design, so the map CRC covers the snapshot, not those counters. The
page shows both.

## Files

| File | Purpose |
|------|---------|
| `index.html`, `style.css` | static layout |
| `js/app.js` | serial state machine, demo switching, command queue |
| `js/serial.js` | Web Serial transport, line splitting |
| `js/decode.js` | map/journal decoding, CRC-16 and CRC-8 |
| `js/regmap.js` | register and journal constants mirrored from `src/` |
| `js/ui.js` | DOM rendering and the canvas chart |
| `js/demo.js` | synthetic samples with valid CRCs (same decoder path) |
| `test/decoder.test.mjs` | known-answer CRC tests and decode round trips |

## Tests

Requires Node.js 20+:

```sh
cd tools/bridge-viz
node --test test/
```

The suite checks the Maxim CRC-8 vector, the CRC-16/CCITT-FALSE check value,
the map skip ranges, the demo map and journal decode, and that corrupting a
covered byte or record is detected.

## Notes

- The chart keeps 3 minutes of samples and draws the last 60 s; the Y axis
  fits the visible range with nice steps and only rescales when the data
  leaves the current range or settles into a much narrower one.
- The demo feeds the same decoder as hardware, so a `map`/`log` parsing bug
  shows up without a board.
- The bridge timestamps in the journal come from its own RTC; use **RTC
  sync** after a cold start so event times are meaningful.
- The bridge stores local wall-clock time (UTC+3) as Unix seconds; the page
  writes it pre-shifted and renders the stored value as-is, so RTC and
  journal figures match the bridge's own journal.