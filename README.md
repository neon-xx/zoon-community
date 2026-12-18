# zoon-community

Engines for the teenage engineering OP-Z, made by its users and shared through [zoon](https://github.com/sinedied/zoon). Install them from zoon's app: turn on **community** on its engines page, then pick them on the device page.

Each engine here passed zoon's automated checks (crash check, CPU budget, its own memory slot, its binary built from its source) and a review, and its author played it on an OP-Z. zoon's author hasn't tested them all: use them at your own risk, and back up your OP-Z first.

## Engines

CPU: `opz cycles`, in cycles per sample (per voice for synths and drums).

| Engine | Kind | Status | CPU |
|---|---|---|---|

## Make your own

1. Clone [zoon](https://github.com/sinedied/zoon) and set it up: `npm install`, then the Blackfin toolchain (`dev/toolchain/setup.sh`) and the WebAssembly one ([zoon's dev guide](https://github.com/sinedied/zoon/blob/main/dev/README.md)).
2. Fork this repository, then from zoon: `npm run community -- --repo https://github.com/<you>/zoon-community.git`. It clones your fork into zoon's `community/` and links its engines among zoon's.
3. With a coding agent, ask it to make, move or publish a community engine: zoon's `opz-engine-community` skill leads it. By hand: `npm run opz -- new <name> --community --kind synth|drum|fx --author <you>`, then zoon's engine guide.
4. Publish: `npm run opz -- community verify engines/<name>` passes, then a pull request from a branch of your fork, with the template's checklist.

Commit in zoon's `community/` folder (`git -C community`), never in zoon itself.

## Rules

- **One engine per pull request**: its folder and its rows in `README.md` and `memory-slots.md`, nothing else.
- **Slots and plug ids are forever**: an OP-Z keeps every engine it loaded. Never change them once installed, except with `opz community move` when another contribution took your slot first.
- **Played on your own OP-Z**, installed from zoon's app, every preset played, removed and installed again. Its CPU within budget, no crash check error, no exception.
- **Its binary is its source's**: `dist/` comes from `opz catalog`, and CI rebuilds it and must get the same bytes.
- **Original work**, or ported code under a GPL-compatible license, credited in its README. No teenage engineering material (firmware, engines, samples) and no port of closed-source software.
- **Licensed GPL-3.0-or-later**, like zoon: by contributing an engine, you license it so.

## Folder layout

The same as zoon's engines:

```text
engines/<name>/
  plug.json      the manifest, with its "doc" block (zoon's engines page) and its "author" (your GitHub handle)
  presets.json   the presets
  <name>.c       the engine, its design, numbers and CPU in its header
  README.md      the short card: icon, title, status badge, a one- or two-sentence description, any credit line
  CHANGELOG.md   what a player hears changed in each plug.version
  icon.svg       its icon on zoon's engines page
  tests/         simulator scenarios (*.scn) and their golden renders (golden/*.sha256)
  dist/          <name>.engine and <name>.wasm, written by opz catalog
```
