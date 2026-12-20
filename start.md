# Make your own engine

An OP-Z engine is fixed-point C for the OP-Z's Blackfin DSP, made with [zoon](https://github.com/sinedied/zoon)'s SDK: you write it, hear it on your computer, check it, play it on your OP-Z, then publish it here. This file takes you through it in order, by hand or with a coding agent.

> [!TIP]
> **Coding agents**: follow this file in order. Once zoon is cloned (step 2), load its `opz-engine-community` skill (`.agents/skills/opz-engine-community/SKILL.md`) to create, move and publish the engine, and its `opz-engine` skill for the DSP work. Ask the user before anything only they can do: their OP-Z test, their GitHub fork, their choices of sound and icon.

## 1. Prerequisites

- **An OP-Z** on OS 1.2.45 and a spare project: every engine is played on its author's own OP-Z before it is published.
- **macOS or Linux**. On Windows, use [WSL](https://learn.microsoft.com/windows/wsl/install) 2 with Ubuntu (`wsl --install -d Ubuntu`) and follow the Linux lines inside it: the dev server and the lab run there, and open in your Windows browser at `localhost`, which also connects to the OP-Z.
- [git](https://git-scm.com), [Node.js](https://nodejs.org) 24 or later and the [GitHub CLI](https://cli.github.com) logged in (`gh auth login`).
- **A C toolchain** and the libraries the Blackfin toolchain builds with:
  - macOS: `xcode-select --install` and [Homebrew](https://brew.sh) (the setup script installs the rest).
  - Debian or Ubuntu: `sudo apt-get install build-essential curl git libgmp-dev libmpfr-dev libmpc-dev libisl-dev zlib1g-dev`
- **WebAssembly** (the lab, the engines page's player, `opz catalog`): step 2's `dev/toolchain/wasi-sdk.sh` installs [wasi-sdk](https://github.com/WebAssembly/wasi-sdk), the release CI builds with, so your `dist/<name>.wasm` is the one CI gets.

## 2. Get zoon and your fork

```bash
gh repo fork sinedied/zoon-community --clone=false
git clone https://github.com/sinedied/zoon.git
cd zoon
npm install
dev/toolchain/setup.sh     # the Blackfin toolchain, in ~/opt/bfin-elf: it builds GCC, give it time
dev/toolchain/wasi-sdk.sh  # the WebAssembly toolchain CI uses, in ~/opt/wasi-sdk
npm run community -- --repo https://github.com/<you>/zoon-community.git
git -C community remote add upstream https://github.com/sinedied/zoon-community.git
```

`npm run community` clones your fork into zoon's `community/` folder and links its engines into zoon's `engines/`, so every command works on them. Everything below runs from the `zoon` folder. **Commit in `community/`** (`git -C community …`), never in zoon itself.

## 3. Create it

```bash
git -C community switch -c <name>
npm run opz -- new <name> --community --kind synth --author <you>
```

`--kind synth` (bass, lead, arp, chord), `drum` (kick, snare, perc, sample) or `fx` (the send effects, or with `--tape` or `--master` for those tracks). It picks your engine's memory slot and plug id, adds its rows to `memory-slots.md` and `engines/README.md`, and writes `engines/<name>/` from the SDK's template.

Made it with `opz new` but without `--community`, among zoon's own engines? `npm run opz -- community move engines/<name> --author <you>` makes it a community engine.

## 4. Write it, hear it, check it

```bash
npm run lab                                      # play it on an on-screen OP-Z: http://localhost:5192/?engine=<name>
npm run opz -- sim engines/<name>                # render its test scenarios (tests/*.scn)
npm run opz -- golden engines/<name>             # accept the renders, once they sound right
npm run opz -- check engines/<name>              # manifest, scenarios, goldens, the device build
npm run opz -- crashcheck engines/<name> --full  # the device build in the Blackfin simulator: 0 errors
npm run opz -- cycles engines/<name>             # its CPU against the OP-Z's budget
```

The rules an engine follows (integers only, no libc, what each callback may do, the CPU budgets) are in zoon's [engine ABI](https://github.com/sinedied/zoon/blob/main/dev/docs/engines.md) and its [developer guide](https://github.com/sinedied/zoon/blob/main/dev/README.md#building-engines). A mistake there doesn't fail a build: it freezes or reboots an OP-Z.

## 5. Play it on your OP-Z

1. Back up your OP-Z (zoon's app, and copy its content-mode disk).
2. `npm run opz -- build engines/<name>`, then `npm run dev` and open http://localhost:5190: the device page offers your build.
3. Install it on a spare project, **restart the OP-Z**, then play every preset, on its tracks, with the knobs moving.

Each new build you install: raise `engine_version` and `plug.version` together in `plug.json` (both under 128), or the OP-Z keeps the old one. Then restart.

## 6. Publish it

With an agent: ask it to publish `<name>`: the `opz-engine-community` skill runs the checklist. By hand:

1. Its `icon.svg` and its `"doc"` block (zoon's [opz-engine-docs](https://github.com/sinedied/zoon/blob/main/.agents/skills/opz-engine-docs/SKILL.md) skill has the format), its README card with your credit line, its `CHANGELOG.md`.
2. `npm run opz -- release engines/<name>` sets `sdk_version` in `plug.json` on the first release. Enter the CPU (from `opz cycles`) in its row of `engines/README.md`, then `npm run opz -- build engines/<name>` and `npm run opz -- catalog engines/<name>`.
3. `git pull` in zoon (CI runs zoon's latest tools), then `npm run opz -- community verify engines/<name>`. It rebuilds with the release's SDK. Resolve any failure and check the warnings. A different player host can change the `.wasm` bytes even with the right SDK.
4. Commit in `community/`, push the branch to your fork and open a pull request to `sinedied/zoon-community` with the template's checklist, the summary of `npm run -s opz -- community verify engines/<name> --markdown` and screenshots of its engines page entry.

Once CI has run, an automated review approves the pull request or requests changes. Fix what it asks and push: it reviews each new push again. A maintainer merges it.

The lab and normal builds use the latest SDK. A new SDK doesn't require a new release. Leave `sdk_version` alone until you want to publish an update. To check the old release locally, run `opz community verify` or add `--release-sdk` to `opz build`, `check`, `cycles` or `crashcheck`. Those builds stay in `build/verify/`.

For an update, set `sdk_version` to the current number shown by `opz catalog engines/<name> --list` if the pin is old. Raise `engine_version` and `plug.version` for the new binary, add a `CHANGELOG.md` line, retest it on your OP-Z and repeat steps 2 to 4. `opz release` never advances an existing pin.

## Rules

- **One engine per pull request**: its folder and its rows in `engines/README.md` and `memory-slots.md`, nothing else.
- **Played on your own OP-Z**, installed from zoon's app, every preset played.
- **Its slot and plug id are forever** once an OP-Z loaded it: never change them, except with `opz community move` when another contribution took your slot first.
- **Within the CPU budget, no crash check error**: no exception.
- **Its binary is its source's**: `dist/` comes from `opz catalog`. CI must reproduce `dist/<name>.engine` byte for byte with the recorded SDK. It also compares `dist/<name>.wasm` with the current player host and `dev/toolchain/wasi-sdk.sh`'s wasi-sdk (a warning).
- **Its code reaches nothing but the SDK**: the SDK's headers and its own files, asm only inside `#if defined(__bfin__)`, no other kind of file in its folder.
- **Original work**, or ported code under a GPL-compatible license, credited in its README. zoon's own code (the SDK, its helpers and templates, used or adapted) needs no credit. No teenage engineering material (firmware, engines, samples) and no port of closed-source software.
- **GPL-3.0-or-later**, like zoon: by contributing an engine, you license it so.
