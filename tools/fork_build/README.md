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
