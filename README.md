<div align="center">

<h1>
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/icons/zoon-dark.svg">
    <img src="docs/icons/zoon.svg" alt="zoon" width="160">
  </picture>
  <br>community
</h1>

**OP-Z engines made by its users, shared through zoon.**

[![Ko-fi](https://img.shields.io/badge/ko--fi-support-f6c700?style=flat-square&labelColor=3a3b3f&logo=kofi&logoColor=white)](https://ko-fi.com/sinedied) [![CI](https://img.shields.io/github/actions/workflow/status/sinedied/zoon-community/ci.yml?branch=main&style=flat-square&labelColor=3a3b3f&label=ci)](https://github.com/sinedied/zoon-community/actions/workflows/ci.yml) [![zoon](https://img.shields.io/badge/made_with-zoon-e8392c?style=flat-square&labelColor=3a3b3f)](https://github.com/sinedied/zoon) [![License](https://img.shields.io/badge/license-GPL--3.0--or--later-3b7cf0?style=flat-square&labelColor=3a3b3f)](LICENSE)

[Install them](#install-them) · [Engines](engines/README.md) · [Make your own](start.md)

</div>

---

Synths, drums and effects for the teenage engineering OP-Z, made by OP-Z users with [zoon](https://github.com/sinedied/zoon)'s SDK. They run on the official firmware and install from zoon's app.

> *zoon-community is an independent project, not affiliated with teenage engineering. OP-Z is teenage engineering's product and trademark, and nothing here ships their firmware, engines, keys or artwork.*

## Install them

1. Open [zoon](https://sinedied.github.io/zoon/) and connect your OP-Z ([zoon's get started](https://github.com/sinedied/zoon#get-started): OS 1.2.45, the supported browsers).
2. On the **engines** page, turn on **community**: each engine gets its page, and you can play it right there in the browser.
3. **Back up**, then on the **device** page pick a slot: the community's engines are in their own band, under teenage engineering's.

> [!WARNING]
> Each engine passed zoon's automated checks (crash check, CPU budget, its own memory slot, its binary built from its source) and a review, and its author played it on an OP-Z. They are built and tested by their authors themselves: use them at your own risk, and back up your OP-Z first. Like zoon's, they can't be used alongside other custom engines (op-free and the like).

## Engines

The list is in [engines/README.md](engines/README.md) with each engine's status and CPU cost. Each one is documented on [zoon's engines page](https://sinedied.github.io/zoon/#/engines), with the **community** toggle on.

## Make your own

Got an idea? You can build it with zoon's SDK, test and tweak it in the lab, play it on your OP-Z, and share it here if you think it can be interesting for others. Read [start.md](start.md) for a step by step guide, or point your coding agent at it:

**macOS, Linux, or WSL (bash)**

```bash
copilot -p "$(curl -fsSL https://raw.githubusercontent.com/sinedied/zoon-community/main/start.md)"
claude "$(curl -fsSL https://raw.githubusercontent.com/sinedied/zoon-community/main/start.md)"
codex "$(curl -fsSL https://raw.githubusercontent.com/sinedied/zoon-community/main/start.md)"
agy "$(curl -fsSL https://raw.githubusercontent.com/sinedied/zoon-community/main/start.md)"
```

**Windows (PowerShell)**

```powershell
copilot -p (Invoke-RestMethod https://raw.githubusercontent.com/sinedied/zoon-community/main/start.md)
claude (Invoke-RestMethod https://raw.githubusercontent.com/sinedied/zoon-community/main/start.md)
codex (Invoke-RestMethod https://raw.githubusercontent.com/sinedied/zoon-community/main/start.md)
agy (Invoke-RestMethod https://raw.githubusercontent.com/sinedied/zoon-community/main/start.md)
```

---

⭐ Like it? Star [zoon](https://github.com/sinedied/zoon) and this repository.
