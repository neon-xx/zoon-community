# Engines

The community's engines, one folder each. zoon's app lists the released ones, from their `dist/` build. Making one: [start.md](../start.md).

## Status

- **in development**: in progress, not tested on hardware.
- **experimental**: played on an OP-Z, its parameters or its sound may still change.
- **released**: verified (`opz community verify`), played on its author's OP-Z, its `icon.svg` and doc block written: in zoon's app.

CPU: `opz cycles`, in cycles per sample (per voice for synths and drums). The breakdown is in each engine's `.c` header.

| Engine | Kind | Status | CPU |
|---|---|---|---|
| `alias` | synth | released | 92–118 per voice by wave (pulses 92, 4-bit sine 94, triangle and saw 108, metal 100, noise 107–118), worst block 119 (noise) |
| `felt` | synth | in development | 109 per voice, 91 at the top notes, worst mean 113, worst block 135 |
| `lucina` | synth | released | 119–121 per voice, 133 at the top notes, worst block 143; with the high-pass on (filter past 128) worst mean 145, worst block 155 |

## Folder layout

```text
engines/<name>/
  plug.json      the manifest, with its "doc" block (zoon's engines page) and its "author" (a GitHub handle)
  presets.json   the presets
  <name>.c       the engine, its design, numbers and CPU in its header (more .c/.h files may sit next to it)
  README.md      the short card: icon, title, status badge, a one- or two-sentence description, the credit line
  CHANGELOG.md   what a player hears changed in each plug.version
  icon.svg       its icon on zoon's engines page
  tests/         simulator scenarios (*.scn) and their golden renders (golden/*.sha256)
  dist/          <name>.engine and <name>.wasm, written by opz catalog
```

`<name>` is the device file name (`engines/<name>.engine` on the OP-Z): lowercase letters, digits and `_`, never a teenage engineering or zoon engine's name. Its memory slot and plug id are in [memory-slots.md](../memory-slots.md).
