# Memory slots

Every OP-Z engine is linked for one fixed memory window, its slot, and an OP-Z keeps every engine it ever loaded: two engines in one slot crash it. The community's engines take their slots and plug ids from their own part of zoon's range, so zoon and this repository never hand out the same one ([zoon's memory-slots.md](https://github.com/sinedied/zoon/blob/main/dev/sdk/memory-slots.md#community-range)). `npm run opz -- new --community` picks the next free ones and adds the engine's row below, `opz community move` moves an engine here or to another slot, `opz community verify` checks them.

| Class | Slots, in allocation order | Plug ids |
|---|---|---|
| 5 KB | 63, 64, 65, 67, 69, 71, 90–255 | 62500–62899 |
| 10 KB | 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43 | |

**A slot and a plug id are forever** once an engine has been installed on an OP-Z: keep them. When another contribution took your slot first (two pull requests at once), `npm run opz -- community move engines/<name>` moves yours to the next free one, its versions raised.

## Allocations

Status: `scaffolded` (in development or experimental), `released`, `retired` (removed, its slot never reused).

| Slot | Class | Engine | Plug id | Kind | Status |
|---|---|---|---|---|---|
| 63 | 5 KB | `alias` | 62500 | synth | released |
| 64 | 5 KB | `lucina` | 62501 | synth | released |
| 65 | 5 KB | `felt` | 62502 | synth | scaffolded |
