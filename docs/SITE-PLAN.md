# Our own web site (installer + codeplug editor) - plan

Status, 2026-12-08: started in its own repository, `../packetp-site` (local, not pushed), steps 1-3 done and 5
begun; its `PLAN.md` tracks progress. Decided: a new site-only repository, English only, DM32-packet firmware only,
the name PACKET/P. Nothing in `patches/` or `src/` changes for this. The mock lives in [site-mock/](site-mock/): a
patch that recreates it, the screenshots, and the script that takes them.

## Goal

A web site of our own for the DM-32UV packet firmware, spun off from the RadioFoundry site that ships in the
RadioFoundry tree (`site/`; served with `site/build.py --serve`). Decisions so far:

| | |
|---|---|
| Hosting | GitHub Pages |
| Look | Bootstrap 3, like openwrt.org: black navbar, grey jumbotron, panels, list groups, blue `#337ab7` (see [Look](#look)) |
| RadioFoundry | No references on the pages; one attribution line in the footer. `LICENSE` and the SPDX headers in the source stay (MIT requires the notice) |
| Pages kept | Home (also the DM-32UV page), Install (flasher), Codeplug (editor), Features, Screenshots, Docs, Support |
| Pages removed | Tools (Satellite TLE included), Radios index and the other radios' pages, RadioFoundry's FAQ and docs |
| Support | A GitHub issue (issue templates in our repo) |
| Docs | Start again and write our own; the mock has a "coming soon" page |
| Radios | DM-32UV only |
| Features | Only what our build supports |

## What the RadioFoundry site is

- A Python static-site generator (`site/build.py`, `site/rfoundrysite/`, about 2,900 lines) and plain HTML, CSS and
  ES modules: no npm, no build step for the pages. Needs `markdown-it-py` and `resvg_py` (`site/requirements.txt`).
  RadioFoundry's own notes: `docs/dev/website.md`, `docs/dev/web-flasher.md`, `docs/dev/codeplug-editor.md`.
- **It reads the whole RadioFoundry repo when it builds**: `boards/*/board.toml` (five radios), the feature matrix,
  `make` queries, `docs/`, the screenshot gallery. A standalone copy has none of these.
- **It depends on RadioFoundry's services**:
  - the flasher calls `https://api.radiofoundry.org/v1/` (`static/js/flasher/app.js`: `builds/match`, `flashes`,
    `samples`);
  - Sentry error reports (`static/js/report.js`, `RFOUNDRY_SENTRY_DSN`);
  - the Satellite TLE page needs a `/api/amsat-tle` proxy (GitHub Pages can't);
  - firmware images come from RadioFoundry's GitHub releases (`site/cloudflare-build.sh`, assets named `rfoundry-*`).
- "RadioFoundry" appears about 500 times in the templates, JS and `i18n/en.json`. Some of those are names the radio and
  its image files report (image names, version strings, `[rfoundry]` log tags): change the visible wording only, or
  flashing breaks.
- The editor and flasher support many radios (Baofeng, TYT, CHIRP, qdmr, P25/NXDN/AES/T3 modes), but already hide modes
  by what the radio's firmware reports (`features`).
- Our patch 0018 put PACKET channels in the editor (Mode PACKET, a Packet section with the packet mode, CSV column).
  The channel table's Color Code column is still DMR-only and unrenamed; the packet mode is in the channel form only.

## Look

Decided by iterating on the mock (screenshots in [site-mock/shots/](site-mock/shots/)):

| Part | Bootstrap 3 component | Notes |
|---|---|---|
| Header | `navbar-inverse` | `#222`, grey links, the current page `#080808`. Logo greyed |
| Home | `jumbotron`, then three columns with "»" buttons | Big name, lead, a primary and a default `btn-lg`, the radio drawing on the right |
| Screenshots strip | `panel` with a heading | The packet screens from `docs/screens/` |
| Packet modes | Four `panel`s, C4FSK 9600 as `panel-primary` with a `label-success` "Default" | |
| Install task picker | `panel` holding a `list-group` | One row per task: blue title, description, "›". Rows share one border |
| Editor toolbar | `btn-group`s | New / Open / Save▾, Read / Write (primary), Undo / Redo |
| Save menu | `dropdown-menu` with a caret | |
| Editor tabs | `nav-tabs` with `badge` counts | Badge blue on the open tab, red on Problems with errors |
| Table actions | `btn-sm`, Delete `btn-danger`; filter as `input-sm form-control` | |
| Table | `table-striped table-hover` | Grey header with a 2px underline; selected rows `#d9edf7` |
| Dialogs | `modal` | Title bar and footer strip with dividers; form sections as underlined headings |
| Fields | `form-control` | 34px, `#ccc`, blue focus glow; checkbox labels normal weight |
| Footer | Light grey band | A GitHub issue card; "MIT licensed · Source code · Support"; the attribution line |

Rules learned on the way:

- **Font**: the system UI font (`system-ui, -apple-system, "Segoe UI", Roboto, …`) at normal weights. The Helvetica stack
  and Bootstrap's light 200/300 weights read as italic on Windows; rejected.
- **Borders 1px** (`#ddd`). 2px boxes were tried and rejected.
- **Light only**: no dark mode (the theme toggle is hidden).
- **Don't reuse the site's class names**: the site already has `.panel` (the Install page's "Choose a Task" box). The
  mock's Bootstrap panels are `.bs-panel` / `.bs-panel-primary`; reusing `.panel` broke the Install page.
- Icons: the tasks use Unicode symbols (⏻ is missing from some fonts). Use an icon set (Bootstrap Icons) instead.

## Recreating the mock

The mock is the RadioFoundry site from `build/rf` (patches through 0045 at the time; 0046-0049 don't touch `site/`)
with [site-mock/site-mock.patch](site-mock/site-mock.patch) applied. **Never in `build/rf` itself**: copy it.

```sh
W=/tmp/site-mock                                   # any scratch directory
rsync -a --exclude=.git --exclude=/build build/rf/ $W/rf/
cd $W/rf && patch -p1 < <DM32-packet>/docs/site-mock/site-mock.patch
mkdir -p site/static/img/mock
for n in p1_home_packet p5_terminal_session p1_channel_packet p2_packet_settings p5_packet_menu p1_quick_packet p5_monitor; do
	cp <DM32-packet>/docs/screens/$n.png site/static/img/mock/
done
uv run --no-project --with-requirements site/requirements.txt python3 site/build.py --out $W/out \
	--repo-url https://github.com/example/dm32-packet          # 11 warnings (links to removed pages), expected
python3 -m http.server 8001 --bind 127.0.0.1 --directory $W/out
```

Then http://127.0.0.1:8001/. Screenshots: [site-mock/screenshots.py](site-mock/screenshots.py) (Playwright; the
Chromium in `~/.cache/ms-playwright/chromium-1140/chrome-linux/chrome` works with `playwright==1.47.0`).
`site/build.py` deletes and recreates `--out`, so a server started with `cd $W/out` serves a deleted directory after a
rebuild: use `--directory`, as above.

What the patch changes:

| File | Change |
|---|---|
| `site/static/css/bootstrap-look.css` (new) | The whole look, loaded after `site.css`. Overrides use `:not(#x)` to beat the site's selectors where needed |
| `site/templates/base.html` | Loads it; brand "DM32**Packet**"; titles; the footer (GitHub card, attribution line); no Facebook card |
| `site/templates/home.html` | Jumbotron, three columns, screenshot panel, packet-mode panels; radios / in development / build versions gone |
| `site/templates/support.html` | Open an issue, Update first |
| `site/rfoundrysite/build.py` | Boards filtered to `dm32`; no radios, tools or satellite pages; the nav; a placeholder Docs page |
| `site/i18n/languages.json` | English only |
| `site/i18n/en.json` | Home title, lead, feature rows, nav words |

The mock takes shortcuts the real site must not:

- The home page and placeholder Docs text are written into templates and `build.py` in English, not in `en.json`.
  The wording is placeholder: check claims (QPSK 3600 "for weaker paths", "always go back to stock") before reuse.
- The task picker and the editor are restyled with CSS over the flasher's and editor's own markup (no JS changed).
- Still RadioFoundry or other radios in the mock: the Install page's "RadioFoundry Is Beta Software" dialog (Facebook
  link, error reports), the task descriptions and "Practice…" links, the site icon, the radio drawing's boot screen
  (the firmware's own), the Features page (RadioFoundry's build versions and every feature, "each radio"), the FAQ,
  the editor's Systems / DMR ID Database / APRS tabs, the privacy notice and reporting switch in the footer.

## Plan

Recommended: a **new public repo for the site only** (for example `marrold/dm32-site`; DM32-stuff stays private).
Copy `site/` from a recorded RadioFoundry commit, with our patches applied, and cut the generator loose from the
RadioFoundry repo: what it still needs (the DM-32UV, our feature list, the screenshots) becomes small data files made
once and checked in. Keep the editor and flasher JS close to upstream, so RadioFoundry's fixes and our own editor
patches (0018 and later) still merge; remove radios and features through data and the page layer first, delete modules
only where it's safe. Log every change to the shared JS against upstream.

1. **Fork and decouple.** Copy `site/`, record the upstream commit. The build reads only its own data. `--strict`
   passes.
2. **Drop RadioFoundry's services.** No Sentry, no problem-report upload. The flasher works without
   `api.radiofoundry.org` (build matching and flash logging off). Firmware from **our** GitHub Releases: a release step
   for our images and their manifest, after `tools/release.py`.
3. **Cut pages.** As in [Goal](#goal). Support: a link to our new-issue form, with issue templates. Docs: an empty
   skeleton (the index and a Getting started stub). Fix every link the cuts break.
4. **One radio, our features.** Radio data cut to `dm32`. Features page from what our build has (PKT and so on; no
   satellite), our own groups, no RadioFoundry build versions. Editor: hide or remove the other radios' stock
   codeplug formats (TYT, Baofeng DM-1701/1801) and P25, NXDN, AES and T3. Flasher: remove the other radios' paths
   (F4 stub, DM-1701 loader and so on) only after the DM-32UV flow is tested. Consider a Packet mode column in the
   channel table, and whether Color Code shows there for PACKET rows.
5. **Rebrand and re-theme.** Name, logo, icon, link preview image. The look from [Look](#look): start from
   `bootstrap-look.css`, or pull in Bootstrap itself (one stylesheet, still no build step), and give the flasher's task
   picker real `list-group` markup in its JS. Visible wording in `en.json`; leave the identifiers the radio reports.
   Footer attribution. Keep `LICENSE` and the SPDX headers.
6. **GitHub Pages.** An Actions workflow: on push to main and on a release, build, add the newest release's images,
   deploy. A `*.github.io` address unless we want a domain (WebUSB needs https; Pages has it).
7. **Check.** `site/tests` (Node) with the removed parts' tests gone; `--strict` build; link check. On a real DM-32UV
   through the Pages copy: back up, install, restore; the editor against the radio, PACKET channels included.

Risks: the flasher is the biggest piece (about 50 modules across radios and RadioFoundry's service), so hide before
deleting. Every edit to the shared JS makes upstream merges harder.

## Open questions

1. The site's name and address (`*.github.io` or a domain).
2. Which firmware it serves: DM32-packet only, or also DM32-dstar, DM32-pocsag and the others as builds to choose from.
3. Languages: English only, or keep es / it / zh (DM32-dstar already builds without Spanish).
4. Repo: a new site-only repo (recommended), or `site/` in a public DM32-packet repo.
