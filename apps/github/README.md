# Ramas (a GitHub client)

Repositories of GitHub on the board (`aos.github`): READMEs, code, commits,
issues, pull requests, Actions and releases, without an account for what is
public and with a token of yours for the rest.

**It is not GitHub's app** and has no relation with that company: it uses its
public REST API and none of its logos. GitHub is a trademark of GitHub, Inc.
"Ramas" is Spanish for branches, and stays the same in every language.

![A repository and its README](../../docs/img/app-github.png)
![The photos of a README](../../docs/img/app-github-readme.png)
![A commit's change](../../docs/img/app-github-diff.png)
![The runs of Actions](../../docs/img/app-github-actions.png)
![Landscape: the list beside what is open](../../docs/img/land-github.png)

Taken on the board, reading the public repositories of P4OS and AmoledOS
without a token.

## Using it

- **Open a repository:** type `owner/name` (or paste its address), or words
  to search. The star keeps it on the first screen, on this board only: it
  does not star it on GitHub.
- **A repository:** description, README, files with coloured code, branches,
  commits and their diff, issues and pull requests with filters, runs,
  releases. In landscape the list stays on the left.
- **Requests:** GitHub allows 60 an hour without an account, for each
  internet connection, and 5000 with a token. What is left shows on the
  first screen. When they run out the app says until when, and what was
  already read can still be opened, marked with its age.
- **Actions:** a run that is going refreshes by itself: every few seconds
  with a token, every two minutes without one, and only on request when few
  requests are left. A failed step's log opens at the error. Logs need a
  token even in a public repository; that is GitHub's rule.
- **Releases:** a file downloads to `descargas/` on the card after a
  confirmation with its name, size and origin. It shows progress, can be
  cancelled and goes on from where it was, and is compared with the SHA-256
  that GitHub publishes when there is one.
- **Writing** (commenting, opening, closing and reopening, rerunning): a
  sheet shows the method, the address, the body and in whose name, and
  nothing goes out until "Send".
- **Notices with the app closed:** off at first. Settings chooses which (a
  run failed, a run went well, a release, a notification of the account) and
  how often; the three dots of each favourite choose which repositories. The
  first look only takes note of how things are.
- **Keyboard:** arrows or `j`/`k` walk the rows, Enter opens, Esc goes back,
  `/` searches, `r` refreshes, `h` goes home, space and `b` page, `n`/`p`
  jump between changes, `e` finds the next error in a log.

## The token

It is entered in Settings, or pasted on the portal's page. A **fine-grained**
one, limited to the repositories you want to see here:

| Permission | To read | To write |
|---|---|---|
| Metadata | GitHub adds it by itself | |
| Contents | code, commits, branches, releases | never needed |
| Issues | reading them | comment, open, close, reopen |
| Pull requests | reading them | comment, close |
| Actions | runs and logs | rerun |

With everything in *Read-only* the app can change nothing, and says so when
an action needs more. **Notifications** are the exception: GitHub does not
give them to fine-grained tokens, only to a classic one with the
`notifications` scope.

What is done with it:

- It is the preference `gh_token`; "token" in the name keeps it out of a
  backup without a passphrase (`docs/BACKUP.md`).
- It is written in one place, `request()` in `gh_http.c`, which asks
  `gh_token_goes()` on **every hop**: only `https`, only `api.github.com`.
  Release files and logs redirect to other hosts, and there it does not go.
- It is never in the log, in an address, on the screen or in an answer of
  the portal, which can only write it. The portal's page warns when it is
  open over plain `http`.
- What was read with it is not kept on the card. A picture passes by it to be
  decoded and is deleted at once, or when the app closes if there was no
  memory for it.

TLS always verifies the certificate; there is no switch for it. A board that
does not know the time yet says so and sends nothing.

## How it is made

| File | What |
|---|---|
| `md_read.c` | Markdown to blocks. **Reusable**: plain C, nothing of GitHub's or LVGL's |
| `md_view.c` | draws those blocks with LVGL; asks the app about links, pictures and code |
| `gh_json.c` | JSON read in place, in one buffer |
| `gh_rules.c` | addresses, paging, the limits, where the token may go |
| `gh_lines.c`, `gh_hl.c`, `gh_view.c` | code, diffs and logs: lines, colours, and a view that only draws what is seen |
| `gh_http.c`, `gh_cache.c`, `gh_api.c` | the connection, the kept answers with their ETag, the jobs and their threads |
| `gh_watch.c` | the background watch |
| `gh_store.c` | favourites, options, the token |
| `gh_ui.c`, `gh_scr_*.c` | the screens |
| `gh_web.c`, `web/github.js` | the portal's page, over the live channel |

**Somebody else's text.** Everything that arrives is treated so: the readers
have limits on size, depth and count, broken input gives text and not an
error, and no construction takes more than time in proportion to its length.
Raw HTML in a README is read for a few tags (images, links, headings) and the
rest is dropped. Pictures come from wherever the README says, which may not
be GitHub: Settings can turn them off.

**ETags.** Every answer is kept with its ETag and asked for again with it.
GitHub does not count a 304 only when the request carries a token, so without
one the app also avoids asking again for what it has just read.

**Compressed answers.** The API is asked for gzip (`third/tinfl.c`, miniz's,
MIT). The list of releases repeats the whole of who uploaded each file; those
of a store of apps, with hundreds of files each, took 38 s to pass the limit
of 3 MB on the board. They are now asked for three at a time, and one at a
time when three pass 1.5 MB. The limit counts what comes out, not what
travels, so a small answer cannot open into a huge one.

**Pictures.** A README with fifty photos does not fit in the PSRAM. They are
asked for one at a time as they come near the screen, and freed when they are
far, keeping their place so that nothing moves. Before decoding, the size in
the file's header says how large a block the decoder will want: without it
the picture waits, what does not show is freed, and it is tried again a few
times. Nothing is decoded nor put on the screen while a finger is down.

## Testing

    tests/github_host/run.sh

builds the readers and the HTTP client with ASan and UBSan and runs them
against broken, random and huge input and against `tools/fake_github_api.py`:
paging, 304, both limits, 404, redirects, compressed answers (cut, broken, one
that opens into 64 MB), and that the token reaches no host but the API's. The
Markdown reader also goes over this repository's own README.

`tools/fake_github_api.py` is a made-up GitHub on this computer (its help has
the tokens it knows and how to make it fail). The simulator talks to it with:

    tools/fake_github_api.py --port 18443 --certs <scratch>/ghcerts
    GH_SIM_API=https://localhost:18443 GH_SIM_RAW=https://127.0.0.1:18444/raw \
        P4_SIM_EXTRA_CA=<scratch>/ghcerts/ca.pem sim/build-github/p4os_sim

Those two variables only exist in the simulator's build, and so does
`GH_SIM_ROOM_KB`, the free memory it makes believe it has for the pictures.
`--local owner/name=FOLDER` adds to the made-up GitHub the README of a folder
of this computer with its pictures.

Tried there on 2026-12-22, upright and landscape, with ASan and UBSan: every
screen above, writing, downloads that end, break and redirect badly, the
hour's limit, following a run, notices, the keyboard and the portal's page.

On the board, on 2026-12-23, against the real GitHub and without a token: the
READMEs of P4OS and AmoledOS with their pictures, files, commits, a commit's
diff, the runs of Actions, and landscape. It found four faults: the releases
of P4OS did not open, what followed a centred caption was centred too, the
JPEG decoder ran out of memory with many photos, and a short swipe on a link
opened it while pictures were loading. **The repairs were tried only in the
simulator.** Nothing that takes a token (logs, writing, notifications,
private repositories), nor a download, has been tried on the board or against
the real GitHub.

## What it does not do

- Merge a pull request, write a review, edit files, or star on GitHub.
- Search inside the code.
- Draw SVG or animated pictures: their description shows instead.
- Discussions, projects, wikis and gists.
