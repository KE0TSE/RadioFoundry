<!-- SPDX-License-Identifier: MIT -->

# The MM ComTech feature picker and build service

The web flasher's build step lets people pick which features go into the firmware, the way radiofoundry.org does. A
pick that is the full build installs the prebuilt image on the site right away. Any other pick is built on request:

```
flasher (GitHub Pages) ──POST /v1/builds──▶ build service (Cloudflare Worker, worker/)
                                               │ starts
                                               ▼
                         .github/workflows/custom-build.yml (GitHub Actions, this repository)
                           checks out the image's commit (radioworks for the DM-32UV and DM-36, this repository's
                           release branch for the others), builds with every switch set, and keeps the image as the
                           run's artifact (7 days)
flasher ◀──image and manifest── build service ◀── the artifact
```

| File | Does |
|---|---|
| `board_data.py` | Reads each image's switches, variants and per-board limits from the commit it was built from. The Fork web site workflow writes them to `static/firmware/fork-builds.json`, with the service's address |
| `custom_build.py` | One custom build in a firmware checkout: every switch on the make command line, the preset the radio reports, the release manifest, `result.json` for the service. A build that doesn't fit says `too big: <region> overflowed by <N> bytes`, which the flasher shows as "N KB too big" |
| `worker/worker.js` | The build service. It keeps no data of its own: a pick's id is the SHA-256 of the board, commit, switches and options, so the same pick is built once and served from that run while its artifact lasts |
| `site/static/js/flasher/forkbuilds.js` | The flasher's side: the image's switches in the picker, the prebuilt image for the full pick, the service for the rest |

The HD2 V3 isn't in the board registry: its picks are the extras in its branch's `boards/hd2v3/options.json`, sent as
options (`HD2_OPT_...=on`) on top of the published profile. `tools/bundle_hd2.py` copies the list to
`static/firmware/hd2v3.json`. The page offers them only when the Worker's `/v1` lists `hd2v3`: paste the new `worker.js`
once.

Without the repository variable `MMCT_BUILD_API` the flasher works as before: prebuilt images only, no picker.

Each build takes about 2 to 6 minutes (the DM-32UV's C-SKY toolchain image takes longest). At most `MAX_ACTIVE` builds
(8) wait or run at once; more are told the service is busy. Public repositories get GitHub Actions minutes free.

## One-time set-up

### 1. A GitHub token for the service

GitHub > Settings > Developer settings > Personal access tokens > **Fine-grained tokens** > Generate new token:

- Name: `mmcomtech-builds`; Expiration: up to a year (put a reminder to renew it, the picker's custom builds stop when
  it runs out)
- Repository access: **Only select repositories** > `KE0TSE/RadioFoundry`
- Repository permissions: **Actions: Read and write** (Metadata: read-only comes with it). Nothing else.

Copy the token; GitHub shows it once. It never goes into the repository.

### 2. The Worker on Cloudflare

A free Cloudflare account is enough. In the dashboard:

1. **Workers & Pages** > **Create** > **Create Worker**, name it `mmcomtech-builds`, **Deploy**.
2. **Edit code**: replace everything with the contents of `tools/fork_build/worker/worker.js`, **Deploy**.
3. The Worker's **Settings** > **Variables and Secrets** > **Add**:

   | Type | Name | Value |
   |---|---|---|
   | Secret | `GITHUB_TOKEN` | the token from step 1 |
   | Text | `REPO` | `KE0TSE/RadioFoundry` |
   | Text | `WORKFLOW` | `custom-build.yml` |
   | Text | `WORKFLOW_REF` | `main` |
   | Text | `ORIGINS` | `https://ke0tse.github.io` |
   | Text | `MAX_ACTIVE` | `8` |

4. Open the Worker's address with `/v1` on the end (`https://mmcomtech-builds.<your-subdomain>.workers.dev/v1`). It
   should show `{"service":"MM ComTech build service",...}`.

Or from a command line with Node.js: `cd tools/fork_build/worker`, `npx wrangler login`, `npx wrangler deploy`,
`npx wrangler secret put GITHUB_TOKEN`. That also sets up the per-address limit in `wrangler.toml` (3 new builds a
minute).

### 3. Tell the site where the service is

GitHub > KE0TSE/RadioFoundry > Settings > Secrets and variables > Actions > **Variables** > New repository variable:
`MMCT_BUILD_API` = `https://mmcomtech-builds.<your-subdomain>.workers.dev/v1/`

Then run **Fork web site** as usual. The flasher's build step now shows the feature groups for the MM ComTech radios.

## When something goes wrong

- A pick that fails to build shows the build's first error in the flasher. The run is under Actions > **Custom build**,
  named `custom-build <id>`.
- "The build service is busy": `MAX_ACTIVE` builds are already waiting or running.
- "GitHub answered 401": the token ran out or was revoked. Make a new one (step 1) and replace the Worker's
  `GITHUB_TOKEN`.

Tests: `node --test tools/fork_build/worker/worker.test.mjs`, `python3 -m pytest tools/fork_build`, and
`site/tests/forkbuilds.test.mjs` with the site's tests.

## The install counter

The home page and the flasher's first screen show installs and updates in the last 24 hours and the total. Each
finished install or update (not a backup, a restore or the practice mode, and nothing with `?reporting=0`) sends the
service `POST /v1/count` with the kind and the radio model. The service keeps hourly tallies for 8 days and a running
total in Workers KV: numbers only, no address or id. Anyone could send counts by hand, so read it as a rough number.

One-time set-up, in the Cloudflare dashboard:

1. **Storage & Databases** > **KV** > **Create a namespace**, name it `mmcomtech-counts`.
2. The `mmcomtech-builds` Worker > **Settings** > **Bindings** > **Add** > **KV namespace**: variable name `COUNTS`,
   namespace `mmcomtech-counts`, **Deploy**.
3. **Edit code**: paste the new `worker.js` again, **Deploy**.

Check it: `https://<the Worker>/v1/counts` answers `{"enabled":true,...}`. Until the binding is there it answers
`{"enabled":false}` and the counter stays hidden. The free plan's 1,000 KV writes a day are about 500 flashes a day.

## The flash log

The flasher's flash report (its Privacy Notice says what it holds: the task, the radio, the firmware, the result, the
page's steps) goes to this service, not to radiofoundry.org. It keeps them in a D1 database for 180 days, without the
sender's address. `?reporting=0` on the flasher turns it off for that visitor.

One-time set-up, in the Cloudflare dashboard:

1. **Storage & Databases** > **D1 SQL Database** > **Create**, name it `mmcomtech-flashes`. The Worker makes its
   table itself.
2. The `mmcomtech-builds` Worker > **Settings** > **Bindings** > **Add** > **D1 database**: variable name `FLASHES`,
   database `mmcomtech-flashes`, **Deploy**.
3. Same page, **Variables and Secrets** > **Add** > type **Secret**, name `ADMIN_KEY`, a long random value (keep it
   in your password manager), **Deploy**.
4. **Edit code**: paste the new `worker.js` again, **Deploy**.

Reading it: open `https://<the Worker>/v1/flashes?key=<ADMIN_KEY>` in a browser for a table of the last 7 days (add
`&days=30`, `&radio=dm32`, `&result=fail`); **details** shows everything one flash sent, its steps and how it ended.
Keep that address to yourself: the key is in it.

## RadioReference

The codeplug editor's **From RadioReference** downloads a trunked system straight from the RadioReference.com Web
Service (`site/static/js/codeplug/rrapi.js`): a ZIP code lists the county's and the state's systems, or a system ID
loads one. Each visitor signs in with their own RadioReference user name and password (a Premium subscription, as
RadioReference requires). The editor sends them, with the call, to `POST /v1/rr` here; the Worker adds the site's
application key and passes the call to RadioReference. The login is never kept or logged here, and the editor keeps
the password only in the open page. The Worker answers only the read-only calls the editor makes (`RR_OPS` in
`worker.js`), rate limited by `LIMITER` when there is one.

One-time set-up, in the Cloudflare dashboard:

1. The `mmcomtech-builds` Worker > **Settings** > **Variables and Secrets** > **Add** > type **Secret**, name
   `RR_APP_KEY`, the application key RadioReference gave you, **Deploy**. Never put the key in the repository or
   the site.
2. **Edit code**: paste the new `worker.js` again, **Deploy**.

Check it: in the editor, Systems > **From RadioReference**, enter your login and a ZIP code, **Find systems**. Until
the secret is there the editor says downloading isn't set up and the CSV files still work.

## RepeaterBook

The codeplug editor's **Repeaters from RepeaterBook** (Channels tab, `site/static/js/editor/rbpart.js`) searches
RepeaterBook.com's API through `POST /v1/rb` here, to the limits RepeaterBook approved for this application (the
centralized model: one token, on this Worker only). Every limit is enforced here, not in the page:

| What | Limit |
|---|---|
| Search | `export.php` only, amateur repeaters only (never GMRS); near a place, 25 miles by default and 50 at most, or one county; no paging, wildcards or state-wide searches; band and mode filters |
| Answer | at most 100 repeaters (more: none shown, the user is asked for a smaller search), closest first, off-air left out, only the fields the editor uses |
| Per user (a keyed hash of the address, plus Turnstile) | 1 search per 6 seconds, 10 a minute, 50 a day, 1 at a time; the same search refused for 10 minutes |
| Whole service | 30 searches a minute, 500 a day, 3 at RepeaterBook at once (others wait up to 10 seconds, then busy) |
| 429 from RepeaterBook | every search paused for Retry-After, or 5 minutes, doubling for each 429 within the hour, to 1 hour; a longer Retry-After is kept whole; never retried |
| Any 7 days | RepeaterBook allows 5,000 unique listings. No listing is kept, so every one received counts, repeats too, and the search stops at 4,700 |
| Auth or User-Agent error, or a redirect | the search turns itself off until you fix the cause and turn it back on (below) |
| 5xx or no answer | not retried; that user may search again after 30 seconds |
| A sweep (8 places from one user in an hour) or 10 refusals in 10 minutes | that user is stopped for 24 hours |
| Kept | in the D1 database (`RB_DB`, else the flash log's `FLASHES`): counts, the hash of the address, a hash of each search for 10 minutes, and request metadata (time, kind, radius, count, status) for 7 days. Never a location, an address or a repeater |
| Answers | `Cache-Control: no-store`; the token goes only to `https://www.repeaterbook.com/api/export.php` in `X-RB-App-Token`, redirects not followed |

One-time set-up, in the Cloudflare dashboard:

1. Your profile > **Authentication**: turn on two-step login (the application says so).
2. **Turnstile** > **Add widget**: name `MM ComTech RepeaterBook`, hostname `ke0tse.github.io`, mode **Managed**,
   **Create**. It shows a site key and a secret key.
3. The flash log's D1 database (`FLASHES`, [above](#the-flash-log)) must be bound: the search keeps its limits there.
4. RepeaterBook: sign in and accept the export agreement linked in the approval email. Nothing works before that.
5. The `mmcomtech-builds` Worker > **Settings** > **Variables and Secrets** > **Add**:

   | Type | Name | Value |
   |---|---|---|
   | Secret | `RB_APP_TOKEN` | the token RepeaterBook gave you |
   | Secret | `RB_USER_AGENT` | the User-Agent exactly as on the approved form, character for character |
   | Secret | `TURNSTILE_SECRET` | the Turnstile secret key |
   | Text | `RB_TURNSTILE_SITEKEY` | the Turnstile site key |
   | Text | `RB_ENABLED` | `1` |

   **Deploy**. Never put the token in the repository, the site or a chat.
6. **Edit code**: paste the new `worker.js` again, **Deploy**.
7. **Settings** > **Trigger events** > **Add** > **Cron Triggers**: `17 4 * * *` (UTC), **Add**. It clears what is past
   its time even on a day without searches.

Check it: `https://mmcomtech-builds.call-sign-ke0tse.workers.dev/v1/rb/config` answers `"enabled": true`. Then in the
editor, Channels > **Repeaters from RepeaterBook**, your ZIP code, **Search**.

- **Kill switch**: set `RB_ENABLED` to `0` and **Deploy**. Every search stops at once; the site needs no change.
- **Daily totals**: `/v1/rb/summary?key=<ADMIN_KEY>` in a browser: searches, results and refusals by day, the flags
  (limit, sweep, refused, origin, turnstile, outside, cap, near_cap, week, svc_minute, 429, auth, redirect), blocked
  users, the week's listings,
  and whether the search is off or paused. Look at it daily; watch for flags and sudden jumps.
- **Back on after an auth or User-Agent error**, once the cause is fixed (PowerShell):
  `Invoke-RestMethod -Method Post -Uri "https://mmcomtech-builds.call-sign-ke0tse.workers.dev/v1/rb/enable" -Headers @{ Authorization = "Bearer <ADMIN_KEY>" }`
- **If the token may have leaked or the search was misused**: set `RB_ENABLED` to `0`, revoke and replace the token with
  RepeaterBook, put the new one in `RB_APP_TOKEN`, check the summary, fix what allowed it, and email RepeaterBook within
  24 hours of finding it: what happened, when, how much data may be affected and what you did.

## Reports from Locals

[MM ComTech Prep](https://ke0tse.github.io/mmcomtech-prep/)'s local reports go through `/v1/reports` here. The source is
`service/reports.js` in [KE0TSE/mmcomtech-prep](https://github.com/KE0TSE/mmcomtech-prep): change it there, then copy it
into the "Reports from Locals" section of `worker.js`, or the two drift apart.

It uses what is already set up above: the `FLASHES` database (it makes its own tables), `TURNSTILE_SECRET`,
`RB_TURNSTILE_SITEKEY` and `ADMIN_KEY` (16 characters or more). Paste the new `worker.js` and **Deploy**; the site shows
its Local reports tab once the service answers.

Check it: `https://<the Worker>/v1/reports/config` answers `"enabled": true`.

- **Off**: set `REPORTS_ENABLED` to `0` and **Deploy**. The tab goes away.
- **Approve first**: set `REPORTS_APPROVE` to `1`. New reports wait for you, except those from trusted reporters.
- **Trusted reporters, hiding, deleting and blocking**: on the site, Local reports > **Site owner**, with `ADMIN_KEY`.
