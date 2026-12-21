# Louder nioh and otoh (personal builds)

Modified copies of zoon's two drum machines, [nioh](https://github.com/sinedied/zoon/tree/main/engines/nioh) (TR-909) and [otoh](https://github.com/sinedied/zoon/tree/main/engines/otoh) (TR-808), by [sinedied](https://github.com/sinedied), GPL-3.0-or-later. They are not zoon's releases and are not part of zoon-community.

| Engine | Change | Version | Loudest voice in its tests |
|---|---|---|---|
| nioh | +3 dB on every sound | engine 13, plug 14 | −6.6 dBFS (was −9.5) |
| otoh | +2 dB on every sound | engine 16, plug 17 | −6.4 dBFS (was −8.4) |

Each boost is the most that keeps the loudest voice in the engine's own tests under zoon's ceiling of −6 dBFS, about the loudest a TE sound gets through the OP-Z's gains. The output stage adds each sample × 4 instead of × 2, the level constant trimmed to the boost: the same code size and CPU as zoon's builds, and the balance between the sounds unchanged. Every check passes: scenarios and goldens, `crashcheck --full` (0 errors), `cycles`. Based on zoon `f1d6a540` (nioh 13, otoh 16); `loud-drums.patch` is the change against it.

For more loudness without higher peaks, use the kits' own compressor: Release 1 to 128.

## Install

1. Back up your OP-Z (zoon's app, and copy its content-mode disk).
2. In your clone of zoon, copy these over zoon's (or `git apply` the patch on zoon `f1d6a540`):

   ```bash
   cp -R zoon-engines/nioh/. <zoon>/engines/nioh/
   cp -R zoon-engines/otoh/. <zoon>/engines/otoh/
   ```

3. Build them, then install from the dev server's device page into their usual slots (nioh 7, otoh 6):

   ```bash
   npm run opz -- build engines/nioh
   npm run opz -- build engines/otoh
   npm run dev   # http://localhost:5190
   ```

4. **Restart the OP-Z**: until then it keeps running the old code.

Same slots and plug ids as zoon's: your projects and saved presets keep using them, now louder.

## Going back, and zoon's updates

The OP-Z only takes a build whose version is higher than the installed one. zoon's own nioh 13 and otoh 16 are lower, so they won't replace these, and zoon's next releases (nioh 14, otoh 17) would be skipped too. To return to zoon's sound, or to take a later zoon release, build zoon's code with its versions raised past these (nioh 15, otoh 18) and install that.
