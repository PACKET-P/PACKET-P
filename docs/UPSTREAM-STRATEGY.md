<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Taking RadioFoundry changes into DM32-packet

Status: in use since 2026-12-23. The submodule, `patches/upstream/` and the triage log ([UPSTREAM.md](UPSTREAM.md)) exist; the
triage script and the GitHub Action don't.

Goal: take upstream **fixes**, not upstream features. Features come in only when we deliberately move the pin.

## Where we start

- DM32-packet is RadioFoundry pinned at `352a320e` (2026-12-04), plus our patch series (`patches/0001`–`0033`) and
  `src/pkt`. `tools/prepare.sh` builds `build/rf` at `RF_PIN` (`tools/pin.sh`), from `../RadioFoundry` or a
  clone of github.com/RadioFoundry/RadioFoundry in `build/upstream`; a re-pin is a one-line change there.
- Upstream main moves fast: about 180 commits in the 2.5 weeks to 2026-12-05. It has no release tags and no stable
  branch, so nothing upstream is "fixes only".
- Our patches touch about 73 upstream files. Upstream fixes often touch the same files (`core/ui/ui_app.c`,
  `core/settings/settings.h`, `core/debuglink/*`, `platform/hrc7000/dmr_glue.c`), so even small backports can conflict.

## Decisions

1. **The pin is a git submodule** (done 2026-12-09). RadioFoundry is `upstream/RadioFoundry`, a submodule pinned at
   `352a320e`; `tools/pin.sh` reads the pin from it (the gitlink in the index), so it needn't be checked out.
   - It is only ever read from: no edits or commits inside it. All our changes still go through `build/rf` and
     `tools/mkpatch.sh`.
   - Not set up recursively. Only FreeRTOS is used, and `prepare.sh` already deletes the empty submodule folders.
   - Checked out only for upstream work (triage, `git format-patch`): `git submodule update --init
     upstream/RadioFoundry`, full history. `prepare.sh` takes RadioFoundry from the checkout when it has the pin,
     else from `../RadioFoundry`, else a blobless clone in `build/upstream`, and always builds the recorded commit.
   - A re-pin: check the new commit out in the submodule and `git add upstream/RadioFoundry` (or
     `git update-index --cacheinfo 160000,<commit>,upstream/RadioFoundry`), then the on-air retest.
2. **Fixes are backported as their own series, `patches/upstream/`.**
   - One upstream commit per file, named by its short hash, e.g. `990df1e4-dmr-glue-softmodem-overlay.patch`.
   - `prepare.sh` applies them after the pin and before `0001`, so our patches sit on "pin + fixes". `mkpatch.sh`
     numbers only `patches/*.patch`, so the subdirectory doesn't affect its numbering.
   - At a re-pin, delete each backport the new pin already contains.
3. **A triage log, `docs/UPSTREAM.md`.** It records the last upstream commit reviewed, and for each commit since: its
   verdict (take, ask, defer, skip) and a one-line reason. Each sync starts from that commit.
4. **Routine syncs never move the pin.** Moving the pin is a separate step that the repo owner approves, and it is
   the only way features come in.
5. **Re-pin only at milestones.** For example, when the backport list passes about 10–15 patches, when one needs a lot
   of hand-porting, or when a fix depends on an upstream feature. Do it at a quiet point between pieces of feature work.

## Why the pin stays put during routine syncs

- **Moving the pin brings in everything.** Even a week's move brings in about 70 upstream commits: features,
  refactors, UI changes and settings changes. "Fixes only" can't work if syncs move the pin.
- **The changes are very different in size.** A backport is one small diff, and undoing it means deleting one file. A
  re-pin rebases the whole patch series and needs the full on-air retest. If something breaks after a re-pin, the
  cause could be any upstream commit or a bad conflict fix.
- **It's easier to tell what broke.** If a sync changes only `patches/upstream/`, a regression points at those few
  files.
- **Timing is a choice.** A re-pin unsettles the tree, so the owner picks when it happens.
- **The two fit together.** Backports sit right after the pin, so at a re-pin they are deleted and our patches move
  less in the rebase.
- **What it costs:** the drift grows. Backports get harder the longer the pin stays put, so a re-pin is still needed
  from time to time.

## Telling a fix from a feature

RadioFoundry titles state the new behaviour and don't use a `fix:` prefix. For example, "FD6818: tone squelch closes
after a match" (#1301) and "Radio: busy channel lockout sees the open squelch" (#1372) are both bug fixes. Keyword
matching on titles doesn't work. The commit bodies are consistent and are the main signal.

**Points to a fix:**
- The body describes something wrong in the past tense, then its cause, then the change. Example: "*could key over
  the call the radio was playing… tx_check() now runs before end_reception()*".
- "Fixes #N" pointing to an issue. The issue's label confirms it, which needs `gh` logged in.
- A small diff that changes existing code and adds no menu entries, settings or strings. Often a new host test or a
  `docs/gotchas` entry.
- No "Size:" line, or about 0 B.

**Points to a feature:**
- The body describes a new capability. "Closes #N" pointing to a request.
- A "Size: +N B flash" line. Upstream records size mainly when it adds code.
- New settings fields, menu entries, strings or files.

**Grey areas:**
- Groundwork for a later feature, e.g. `990df1e4` (room for later soft modem fields): skip, but watch for the commit
  that builds on it.
- Refactors and robustness changes, e.g. `813adf8f` (debuglink section numbers): defer to a re-pin.
- A fix that depends on an earlier feature: defer to a re-pin, or port only the fix.
- Changes that only save resources ("APRS: less RAM"): not a fix, but RAM is at 93%, so the owner decides.

### Two separate questions

1. **Does it affect our image?** This is mechanical. Check whether the commit touches code built into the DM-32 image
   with our config: `platform/hrc7000`, the DM-32 board, FD6818, the core code we build, and shared drivers. Compare
   against the build's object list, not by guessing from paths. Skip other-radio ports, HIL scripts, CI, docs and web
   tooling unless they change a shared driver.
2. **Is it a fix?** Use the signals above, then put the commit in one bucket:
   - **take**: a clear fix, in our image, and it applies cleanly or nearly so.
   - **ask**: a fix that needs hand-porting or affects the settings layout, a fix in our modem, air, HR_C7000, APRS
     or KISS code, or anything in the grey areas.
   - **defer**: robustness or refactor changes, and fixes that depend on features. These wait for the next re-pin.
   - **skip**: features, other radios, docs and CI.

Misclassification is the main risk, more than applying patches. The likely mistake is a fix skipped as a feature,
because fixes are phrased as new behaviour. Two things limit that: anything in the packet path that changes behaviour
goes to **ask**, and the owner spot-checks the skips in `docs/UPSTREAM.md`.

## Guardrails (agreed)

- **The pin moves only when the owner approves.** A routine sync only adds files to `patches/upstream/` and updates
  `docs/UPSTREAM.md`.
- **No silent changes to the settings layout.** Anything that changes `settings_t`, the codeplug records or the flash
  layout goes to **ask**, even a clear fix. Our settings record sizes and the radioCoreTest flash cut depend on it.
- **Retest by area.**
  - Every backport: host tests (`make -C tests test`, RadioFoundry host tests).
  - Every batch: an image build.
  - Backports touching the modem, air, HR_C7000, settings or anything else in the packet path: the on-air suite
    (`tools/l2_bpq_air_test.py` and the C4FSK and GFSK loops against the MMDVM_HS hat).
  - Every re-pin: the full on-air suite.
- **Batch it and report back.** One sync handles everything since the last commit reviewed and reports what was taken,
  what needs the owner, and what was deferred. Nothing is committed without the owner's OK.

## First triage pass (commits `352a320e..a4b7d594`, reviewed 2026-12-07)

| Commit | Title | Verdict | Reason |
|---|---|---|---|
| `b33afb41` | Quick Menu: Power: always three levels (#1443) | skip | Feature. Touches `ui_app.c`. |
| `f8f2a0db` | USB: CDC FIFO sizes a board can set (#1400) | skip | Feature. |
| `33e07055` | HR_C6000 mic gain: follow-ups from review (#1399) | skip | Different chip. Touches `settings.h`: confirm it leaves the settings layout unchanged. |
| `990df1e4` | DMR glue: fit air_softmodem_t across txq..last_hdr (#1442) | skip, watch | Groundwork for later soft modem fields. Watch for the commit that uses them (our 0024 known gain). |
| `813adf8f` | Debug link: view sections keep fixed numbers (#1491) | defer | Robustness change. Overlaps our 0023 (monitor over the debug link). |
| `a4b7d594` | radios: update in-progress and planned port statuses (#1462) | skip | Docs. |

Nothing needs backporting yet.

## Automating it with a GitHub Action (optional, later)

`anthropics/claude-code-action` runs Claude Code inside a GitHub workflow. Both workflows below end by opening a pull
request and never push to `main`. Merging the PR is the owner's OK.

1. **Upstream sync.** Runs weekly or by hand. Triages new commits with the rules above, writes `patches/upstream/`
   files, runs `prepare.sh`, the host tests and an image build, and updates `docs/UPSTREAM.md`. The PR description is
   the report: taken, needs the owner, deferred, skipped.
2. **Re-pin.** Run by hand only, with the target upstream commit as an input; starting it counts as approval. Moves
   the submodule, rebases the patch series, regenerates the patches, tests and builds. The PR lists every conflict it
   resolved.

**Who can run it:**
- Only people with write access can start a manually triggered workflow.
- A first step checks the person who started it against an explicit list of usernames.
- Optionally, the Claude credential lives in a protected GitHub environment that needs the owner's approval for each
  run.
- Avoid comment triggers unless they check the commenter's permission.
- Secrets aren't passed to pull requests from forks.

**Setup and limits:**
- **Repo hosting:** DM32-packet has no remote yet. It would need to be a private GitHub repo.
- **Build:** feasible. Upstream already builds in Actions with its toolchain image (`tools/docker/csky-toolchain`).
- **On-air tests:** not in the cloud. They need the radio, the hat and LinBPQ. A self-hosted runner at the bench is
  possible only on a private repo, and it's the riskiest part to automate. Keep it manual: the PR says which areas
  need an on-air run, and that run happens before merging.
- **Context:** the Action doesn't see local Claude memory. The rules must be in the repo: a `CLAUDE.md` with the triage
  rules, the settings-layout rule, the retest-by-area list and "no AI attribution in commits", plus this file and
  `docs/UPSTREAM.md`.
- **Credential and cost:** an Anthropic API key, or an OAuth token from `claude setup-token` to use a Claude
  subscription. Each run uses tokens. An Actions job is cut off at 6 hours, which a re-pin with many conflicts could
  approach.

**Security.** The run reads upstream commit messages and diffs, written by other people, while holding a token that
can write to the repo. So:
- give the workflow token only the access it needs: writing repo contents and pull requests;
- protect `main` and never merge automatically;
- limit Claude's tools to git, the build, the tests and file edits, with no general network access beyond fetching
  upstream;
- keep the Claude credential as the workflow's only secret.

## To do, in order

1. Add the submodule at `upstream/RadioFoundry`, pinned at `352a320e`. Point `prepare.sh` at it and have it check the
   submodule is at the recorded commit. Check that `build/rf` comes out identical.
2. Add the `patches/upstream/` step to `prepare.sh`.
3. Write `docs/UPSTREAM.md` with the first triage pass and the last-reviewed commit.
4. Write a small triage script: list candidate commits since the last-reviewed commit that touch code in our image.
5. Write a repo `CLAUDE.md` with the rules above.
6. Optional: log `gh` in for issue labels. Push to a private GitHub repo and add the two workflows.
