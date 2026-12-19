<!-- One engine per pull request (start.md § Rules). Title: "feat: add <name>" (or "fix: <name> v<n>"). Once CI has run, an automated review approves it or requests changes, then a maintainer merges. -->

<!-- One or two sentences: what it sounds like. -->

<!-- The summary of `npm run opz -- community verify engines/<name> --markdown`, then the screenshots of its engines page entry. -->

- [ ] Made with `opz new --community` (or moved with `opz community move`): its slot and plug id are in `memory-slots.md`
- [ ] `npm run opz -- community verify engines/<name>` passes: check, crashcheck --full, cycles within budget, `dist/` rebuilt from its source
- [ ] Played on my own OP-Z: installed from zoon's app, every preset played
- [ ] Its `icon.svg`, its doc block, its README card and its `CHANGELOG.md`, its row in `engines/README.md` with its CPU
- [ ] Original work, or ported code under a GPL-compatible license credited in its README, no teenage engineering material
