# GitHub Snapshots

A snapshot is one Git commit of the project folder as it is at that moment,
with a message the person writes, pushed to a GitHub repository (or any Git
remote). It is a backup and a history outside YHDE, not part of the log.
Editor: `client/godot/addons/yhde/ui/github_snapshot.gd`, in the account card
of the YHDE panel (the Team tab while connected). Server:
`/api/editor/changes` and `/api/editor/git-credit`
(`server/src/YHDE.Server/Accounts/DeviceEndpoints.cs`,
`Projects/ProjectChanges.cs`).

## 1. Using It

- Enter the repository address (empty: the folder's `origin` remote), and a
  branch if it should not be the folder's current one (`main` in a new
  repository).
- Write a commit message and press "Snapshot now". YHDE lists who changed
  the project since the last snapshot; tick who to credit (§4), then
  "Commit and push".
- Or a snapshot every 30 minutes or every 2 hours while the editor is open,
  with the message "Snapshot" and the date, crediting everyone who allowed
  it. A timed snapshot with nothing new says nothing.
- The settings are this computer's own, in `.godot/yhde/github.cfg`.

## 2. What Goes In

Git decides, so `.gitignore` applies exactly as it does for any commit. A
project without a `.gitignore` gets Godot's defaults (`.godot/` and
`/android/`). Files that are tracked in the person's own index but ignored
are left out too: a snapshot is the folder as `.gitignore` describes it.

## 3. How It Works

It runs the `git` installed on the computer, with the person's own Git
sign-in (for GitHub: `gh auth login`, then `gh auth setup-git`). YHDE never
sees a password or a token. Prompts for a password in a terminal are turned
off, so a missing sign-in fails with a message instead of waiting.

1. `git init` if the folder has no repository yet, and the remote is set.
2. The remote branch is fetched.
3. The files go through an index of their own (`.git/yhde-snapshot-index`),
   so what the person has staged for their own commits is never touched,
   and the current branch is never switched.
4. The commit is built with `git commit-tree` on top of both the local branch
   and the remote one: on the newer one when one contains the other, on both
   (a merge) when they went apart. Nothing is ever dropped, the push is
   always a fast-forward, and teammates taking snapshots of the same project
   never conflict.
5. The local branch moves to the new commit only if it did not change in the
   meantime, then the commit is pushed. When a teammate pushed in between,
   it starts again from step 2 once.
6. When the files are already committed on the local branch but the remote
   does not have that commit yet (committed by hand, or a new, empty
   repository), that commit is pushed as it is instead of a new one.

No hooks run (`commit-tree` runs none). The work happens on a thread, so the
editor never waits for the network.

## 4. Credit

The person taking the snapshot is its author (their own Git name and email).
Teammates are named as GitHub co-authors, with `Co-authored-by:` lines, which
GitHub shows on the commit with their avatars.

- Who changed what comes from the log. Every snapshot ends with a
  `YHDE-Seq: <seq>` line: where in the branch's log it was taken. The next
  snapshot, by anyone, reads it from the newest commit (here or on the
  remote) and asks the server who changed the project after it
  (`GET /api/editor/changes?project=&since=`: per person, the number of
  changes and files).
- A teammate can be credited only when they signed in with GitHub once (the
  server keeps their GitHub username, `oauth_links.login`) and allowed it
  for that project ("Credit me in this project's snapshots",
  `POST /api/editor/git-credit`, table `git_credit`, off until they turn it
  on). The address is GitHub's no-reply one,
  `<id>+<username>@users.noreply.github.com`, so commits link to their
  profile and no real email address goes into the history. The editor only
  writes addresses of that form.
- The server sends an address only for people who can be credited. The
  others are listed by name with the reason (no GitHub linked, hasn't
  allowed it, joined with a code), so the person taking the snapshot knows
  why someone is missing.
- The person ticks who to credit for each snapshot. A timed snapshot credits
  everyone who can be.
- Leaving a project or deleting the account removes the choice.

## See Also

- [assets.md](assets.md) for how `.gitignore` also decides what YHDE shares.
