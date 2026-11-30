# Changelog

What changed in each YHDE release. The website's "What's new" page shows the
same history (`server/admin-ui/src/site/pages/Changelog.tsx`), plus release
notes published on the admin page.

## v0.7.7 (2026-12-01)

### Godot add-on

- Compressed resources arrive without anyone accepting them. A `.res` saved
  compressed (terrain, navigation and other baked data usually is) was held
  as possible code until someone accepted it in the YHDE panel, so a
  teammate's level opened without its data. They are now checked unpacked,
  like every other resource: only one with a `@tool` script inside waits for
  your OK.
- Edits wait for the files the edited scene or resource uses. While a
  teammate's `@tool` script waited for your OK, an edit to a scene that uses
  it was applied anyway: the scene was opened without the script and saved
  again, which dropped the node's script and every exported value. The same
  went for a material whose shader had not arrived yet.
- Accepting held code reloads the open scenes that use it, so their nodes
  get their scripts and exported values back.
- The native core is built for Linux and Windows on ARM64 too.
- GitHub snapshots leave out Godot's `~` copies of native libraries. After the
  repository's history was rewritten (squashed or cleared), the next
  snapshot builds on the new history instead of merging the old one back in.

## v0.7.6 (2026-11-30)

### Godot add-on

- GitHub snapshots push commits that are already made. When everything was
  committed by hand, or the project was pointed at a new, empty repository,
  "Snapshot now" said "Nothing changed since the last snapshot" and pushed
  nothing.

## v0.7.5 (2026-11-28)

Update the server first: older servers refuse the add-on folders that start
with a dot (such as OpenXR Vendors' `.bin`), which 0.7.5 shares. Server
operators: restart the backup container after updating
(`docker compose restart backup`), so it runs the new backup script.

### Godot add-on

- Add-ons that keep their libraries in a folder starting with a dot arrive
  complete. OpenXR Vendors keeps every library in `.bin/`, which was never
  shared, so the plugin failed on teammates' computers with a flood of
  errors. Hidden files such as `.gitignore`, `.gdignore` and
  `.editorconfig` are shared too; folders of one computer's own tools
  (`.godot`, `.git`, `.vscode`, `.idea`, `.gradle` and the like) are not.
- What your `.gitignore` leaves out stays out: exports, `/android/`, build
  output. A `.yhdeignore` next to it uses the same rules, to leave out more
  or bring back (`!`) what Git leaves out. Our 1.6 GB VR test project now
  sends 95 MB: the rest was its Android build folder and exports.
- The copies of GDExtension libraries the editor makes on Windows
  (`~name.dll`) are no longer shared.
- Changing project settings no longer breaks the project for teammates.
  Settings that belong to one computer stay as they are: which plugins are
  enabled, and whether Blender and FBX2glTF import is on (an editor without
  Blender offers to turn `.blend` import off, which used to turn it off for
  everyone). Settings that only take effect after a restart (XR, renderer,
  physics engine, autoloads) tell you to restart. The main scene and the
  autoload scripts arrive before `project.godot`.
- A `.blend` set to "Keep File" (the godot-xr-tools hands) is no longer
  imported over and over, and the "Couldn't find the given section deps"
  errors are gone.
- Big scenes full of `@tool` nodes (XR rigs, add-on helpers) no longer make
  the editor lag while connected: YHDE spends at most a millisecond a frame
  following them, and its checks of the scene and the project folder slow
  down on big projects instead of taking over the editor.
- Joining a big project is faster: four files download at once, downloads
  continue while the editor imports, new folders are made all at once, and
  finding a file's bytes no longer goes through every file each time.
- Files no longer stop arriving after a quiet while. A connection the
  server had closed was used again and each file sent over it waited half a
  minute before trying again, so some files never arrived. Now it is opened
  again first.
- Files in folders the editor doesn't list (an add-on's `.bin`, a folder
  with a `.gdignore`) are written right away instead of waiting forever for
  the editor to see the folder.
- A file that never really arrived on a teammate's computer can no longer
  be deleted for everyone from there. It is fetched again instead.
- Loops are stopped. A file imported again and again with the same bytes, a
  file that bounces between two editors, and a `.uid` or `.import` file the
  editor keeps removing are each left alone after a few tries, with a
  message saying which file and why.
- GitHub snapshots: the Team tab in the YHDE panel commits the project and
  pushes it to your repository, with your own commit message, when you click
  or every 30 minutes or 2 hours. `.gitignore` decides what goes in, your
  own Git sign-in is used, and teammates' snapshots never conflict.
- Snapshots credit teammates who changed the project since the last one as
  GitHub co-authors. You tick who to credit. Only people who signed in with
  GitHub and turned on "Credit me in this project's snapshots" can be
  credited, through GitHub's no-reply address, so no real email goes into
  the history.
- "Is this the right folder?" no longer counts build folders and exports.

### Server

- Keeps the GitHub username of people who sign in with GitHub, and who
  allowed credit in which project, for snapshot credit.
- Accepts project folders that start with a dot, except those of one
  computer's own tools, and refuses `~` files, the same rules as the
  add-on.
- Backups no longer fill the disk: the file backup keeps one copy of each
  file, and files from deleted projects leave the backup 14 days after the
  server deletes them.

## v0.7.4 (2026-11-10)

Update the server first: add-ons older than 0.7.4 can still sign in, but
the server refuses their changes until they update.

### Godot add-on

- A file your editor cannot write (a read-only folder, a full disk, a file in
  use, a name Windows cannot store) is no longer deleted for your whole
  team. Before, it was gone for everyone about a second later. Now the
  panel lists it with the reason, YHDE keeps trying, and nothing is sent for
  it from your editor until it is written. "Keep mine" shares your copy
  instead.
- A file your editor could not update is no longer sent back to the team
  with its old content when something touches it.
- Writing a teammate's file no longer removes your copy first, so a failed
  write leaves you with the old file instead of none.
- A deletion that would remove a whole add-on, or a whole top-level folder,
  now waits for you to confirm, however few files it has.
- When Godot closed unexpectedly, the panel says so on the next start and
  offers "Copy report": what YHDE was doing and Godot's last errors.
- Works with Godot 4.7 and 4.8 (tested on 4.7.0, 4.7.2 and 4.8 beta 3).
- Files whose names Windows cannot store (`< > " | ? *`, `CON`, `NUL`,
  `COM1` and the like) are not shared, and you are told why.
- A game opened from an invite link shows one button in the YHDE panel:
  "Join <game>". If you are not signed in, your browser opens first; after
  that the game's files arrive with no more clicks.
- Until a folder is in a project, the panel shows only the next step: sign
  in, pick one of your projects, or "Share this game". Tabs and options
  appear once the folder is live.
- After sharing a game, "Invite people" makes a link to copy: "Can edit" or
  "Can only watch". The same is under People and in a project's menu.
- A missing YHDE file or a server that can't be reached is said in one
  sentence in the panel, with one button to fix it.
- An invite is not lost if Godot closes before you press Join.

### Server

- A file change made against a version of the file that is no longer
  current is refused, so an editor that missed a teammate's change can no
  longer overwrite or delete it. The editor keeps a copy of its version and
  takes the current one.
- Add-ons older than 0.7.4 can still sign in, but their changes are refused
  until they update.
- A project ready for Godot can be opened with Import in Godot's Project
  Manager, picking the zip as it is. Before, Godot left the YHDE add-on out
  of it, so the project opened without YHDE.
- Invite links can let people edit. Each download carries a one-time ticket;
  after signing in, that account joins the project. The owner picks "can
  edit" or "can only watch" when making the link. Links that let people edit
  are offered once the 0.7.4 add-on is uploaded on the admin page.
- Someone in a project can download it ready for Godot, signed in as them.
- The link in the confirmation email signs you in, so you don't sign in a
  second time after making an account.

### Website

- The page an invite link opens says who invited you to which game, and
  whether you can edit or only watch. One button downloads the game; nothing
  downloads by itself any more. Three steps follow: download, open it in
  Godot, press Join.
- A link that no longer works says who to ask for a new one.
- The game ready for Godot no longer names a Godot version, so opening it
  in another version of Godot asks nothing.
- The browser page that confirms a sign-in from Godot also mentions Join.
- With no projects yet, the Projects page shows two things: "Start a
  project" (the beta access code is asked there) and "I was invited" (paste
  the link or type the code).
- A new project's page starts with three steps: download it for Godot, open
  it and press Join, invite people. Each shows when it's done.
- Inviting is in one place under People: "Can edit" or "Can only watch",
  Copy invite link, the code, or an email. Working links are listed with the
  people. The separate View links panel is gone.
- The sign-in page Godot opens says Godot is waiting, and you can make an
  account on the same page. After confirming your email you're back on the
  page that lets Godot in.
- The Docs page has the three ways in, three steps each.

## v0.6.9 (2026-11-02)

### Godot add-on

- Catching up on a long history after a sudden power loss, or on a first
  join, takes seconds instead of half an hour (12301 operations: 1137 s
  before, 10 s now) and no longer damages scenes. Found and fixed by
  @tahakuzgun (#8):
  - YHDE's records survive a power loss: each keeps a backup forced onto the
    disk, so the editor no longer replays the whole history after one.
  - Nothing is applied until the whole history has arrived, so "Is this the
    right folder?" comes first, with the right numbers.
  - A file is no longer written once for every old version of it: a script
    changed 121 times was written and imported 121 times, and the editor
    showed old code with errors meanwhile.
  - A scene that is not open stays loaded while catching up and is saved
    every few seconds, instead of for every few changes.
  - A node deleted and rebuilt with the same name keeps that name, so
    `get_node("Lamp")` no longer returns `null` after catching up.
  - A text edit refused as outdated starts over from the file, instead of
    being sent again forever.
- Teammates' changes applied but not yet saved when the editor crashed are
  applied again on the next start. Before, they were skipped as already
  applied, both in open scenes and (with the change above) in closed ones.
- After YHDE's file record is restored from its backup, files a teammate
  changed just before the crash are no longer sent back over their newer
  versions.
- A node that gets its name late is no longer sent to the team as a rename
  of yours.
- A text file with local edits saved on top of the shared version no longer
  loses them when an edit is refused as outdated.
- An editor that joined a project while it was empty and made its first
  changes offline is no longer asked "Is this the right folder?" after a
  restart, which held its changes back until someone answered.

### Server

- Stored files take less disk space: the hourly clean-up compresses files
  that shrink by at least 10% (scenes, .blend, .tga, .exr, .psd, .wav and
  the like). Already compressed files (PNG, JPEG, WebP, Ogg, zip, mp4) are
  left alone, and editors still download exactly the bytes they uploaded.
  An older server cannot read compressed files: do not downgrade past 0.6.9.
- Catching up no longer gets an editor disconnected: it uses at most a
  quarter of a connection's send queue, so live changes always fit, and its
  pages are smaller (2 MB) so slow connections finish them in time.
- Saving changes is cheaper: three indexes on the change log that nothing
  used are dropped.
- Faster pages: the Project page's contributors come from the hourly summary,
  and checking a signed-in session takes one database query instead of three.

## v0.6.8 (2026-10-23)

### Godot add-on

- Unique names (`%Name`) no longer go missing for teammates. When part of a
  scene was deleted and rebuilt with the same names while that scene was
  closed (or in another tab) on a teammate's editor, the new nodes lost their
  unique name there, and scripts using `%Name` got `null`. Found and fixed
  by @tahakuzgun (#5).
- Theme overrides set on their own (for example by a script or tool calling
  `add_theme_color_override`) now reach teammates. Found and fixed by
  @tahakuzgun (#5).
- A node that uses a teammate's `@tool` script now gets the script once you
  accept the code. Before, the node arrived without it and stayed that way;
  now edits that use held code wait until you accept it. Reported by
  @tahakuzgun (#5).
- The native core builds with newer GCC versions again.

## v0.6.6 (2026-10-11)

### Godot add-on

- Fixes a flood of "Unicode parsing error ... Unexpected NUL character"
  messages while connected (0.6.5 printed one for every project file, every
  second), which could make the editor unresponsive in big projects.

## v0.6.5 (2026-10-10)

A stability release. Update the server and the add-on together: an add-on
older than 0.6.5 can still open projects and download files, but a signed-in
one must update before it can share new files.

### Godot add-on

- No more editor crash after editing a scene that is instanced in another
  open scene. Switching back to that scene's tab, or pressing Play, used
  nodes that had already been freed.
- One entry per teammate: a reconnect no longer leaves a second cursor and
  avatar behind.
- Changes the server could not save for a moment are sent again instead of
  being dropped, and re-syncs after a gap back off instead of all editors
  asking at once.
- Applying a big batch of changes no longer freezes the editor: each frame
  gets a time budget.
- Files that disappeared while the editor was closed (a branch switch, an
  unplugged drive) are only deleted for the team after you confirm, also in
  small projects.
- YHDE's record of your files is written safely and kept with a backup; a
  damaged record no longer makes every file look new.
- File names the server would refuse are reported in the panel instead of
  never syncing. Names that differ only in capitals (Player.gd and
  player.gd) are refused, because Windows and macOS treat them as one file.
- Code from teammates is checked by what a file is, not its name:
  compressed scenes and resources, other resource types (.material, .theme,
  .anim) and every C# spelling of [Tool] are held for your approval. A
  changed autoload in project.godot is pointed out.
- Your sign-in never travels over plain http:// or ws:// to another
  computer, a redirect can no longer sign you out, only the server's own
  pages are opened in the browser, and the sign-in file is readable by you
  only. A starter project that names an unfamiliar server asks first.
- Editor classes are never created from a teammate's change, and oversized
  messages are refused before they use much memory.

### Server and website

- One slow or vanished connection can no longer hold up a whole project:
  each editor has its own send queue, and silent connections are closed
  after 60 seconds.
- Changes committed while someone joins are no longer missed, and undo
  keeps the log's order.
- A malformed request or a short database problem is answered instead of
  closing the connection.
- Files are served and accepted only for the project they belong to, and
  view-only access cannot upload. Uploads count toward the owner's storage
  as they happen, and uploads stop before the disk runs full (the admin page
  warns first). Unused uploads are cleaned up.
- A project import checks the unpacked size and cleans up after itself if
  it fails.
- Limits on new connections per address, a lock around database migrations,
  and the old domain forwards to the site again.

## v0.6.0 (2026-10-04)

YHDE is open source now, and anyone can run their own server
(docs/setup_your_server.md). Everyone in a project should move to this
add-on together: an older add-on misses tiles and layers that a newer one
removes. Then update the server.

### Godot add-on

- TileSets sync properly: new sources, tiles, alternative tiles, collision
  polygons, terrains, custom data, navigation and occlusion all reach your
  teammates, and so do removed and moved tiles, removed layers and patterns.
  Painting on a TileMapLayer no longer bounces back from teammates.
- The old TileMap node syncs added and removed layers and keeps layer names.
- Removed curve points reach teammates.
- Files from teammates that can run code on your computer (plugins, native
  libraries, @tool scripts, build files) wait in the YHDE panel until you
  accept them. "Always trust this project" accepts from then on.
- Add-on updates are installed only when they are signed as a YHDE release,
  whichever server offers them, and never an older version.

### Server and website

- A server you run yourself shows your own name, contact and privacy and
  terms pages, has no plans, prices or limits beyond its disk, and says
  "Powered by YHDE". YHDE's own site sets OFFICIAL_SITE and is unchanged.
- New server settings: OFFICIAL_SITE, OPERATOR_NAME, OPERATOR_EMAIL,
  PRIVACY_URL, TERMS_URL.

## v0.5.0 (2026-09-28)

Update the server before handing out this add-on: it needs the new project
API. The server's database migrates itself (013 and 014) on start; add-on
0.4.3 keeps working with the new server.

### Godot add-on

- The panel shows the people in the project you're connected to. The
  project's owner invites people there and withdraws invitations.
- Your projects and the ones you were invited to are all listed.
- A warning when the project owner's storage is 80 % used, and when it's
  full, new files you add are refused with a clear reason.
- "Copy a view link" (was invite link) is there for projects you own.

### Website

- People belong to projects now, not teams. With a beta access code you can
  make up to three projects and 2 GB, whichever comes first, and invite three
  people into each. Anyone can be in any number of other people's projects,
  without a code. Existing teams became projects with the same people in
  them; nobody was removed.
- Beta tester plan: free, it is the only plan until YHDE 1.0; the paid plans
  and prices show from then on.
- Projects can have an image. Without one they show the YHDE "No image yet"
  picture.
- New Security and Cookies pages. The privacy policy and terms describe the
  beta: nothing is paid, what is stored, for how long, and who processes it.
- The GitHub link goes to the add-on. Discord, YouTube and X say they don't
  exist yet when clicked.
- Your data is never used to train AI: said plainly on the privacy page, in
  the terms, the FAQ and the plan card.
- Signed in, the site's header shows your avatar with Projects,
  Account and Sign out, and the Sign in and Start pages go straight to the
  dashboard. Sign out is in the dashboard on phones too.
- Privacy you can do yourself: "Download my data" now includes the messages
  and comments you wrote and your early-access sign-up; anyone can leave the
  early-access list from the privacy page; deleting an account removes its
  early-access sign-up too.
- Invitations are to a project, and can be accepted from the email's link or
  from the dashboard, where they show on every page (test accounts without a
  real inbox join this way). The link's page shows who sent it and from
  which address. They last 14 days, and can be resent or withdrawn.
- Each project has a People panel: invite, resend, withdraw, set who can
  edit or only view, remove someone, or hand the project to someone else.
  Members can leave a project themselves.
- Emails: the owner hears when an invitation is accepted or declined and
  when someone leaves; people added by staff and new owners are told too.
- View links (were invite links): up to five people per project can watch it
  in Godot without an account, but not change anything. Turning a link off
  cuts off everyone who used it.
- Warnings before limits: the dashboard and the Godot panel say when 80 % of
  your storage is used; when it's full, new files from Godot are refused with
  a clear reason.
- Activity on a project's page can show one person's changes.
- The New project button hides while the new project form is open.
- The account avatar in the header is a plain round avatar.
- The front page explains "separate copies" without a Git merge conflict.

### Admin page

- In the editor: charts per hour, day, week, month, 3 months, year or all
  time, of active people, hours online or changes. Deleted accounts no
  longer show there.
- Owners (was Teams): each owner's projects and who is in them. Staff can add
  an existing account straight into a project, and give free seats (one more
  person in each of the owner's projects).
- Test accounts can be put straight into a project.

## v0.4.3 (2026-09-27)

### New

- The YHDE logo in Godot: on the panel's tab and in the top bar, where it
  also opens the panel. It keeps its colors in light and dark editor themes.

### Server

- Early access: making a team needs an access code, made on the admin page
  (Promo codes, New access code). Invited people join without one. This is
  for the beta only; it goes away when payments start.

## v0.4.2 (2026-09-27)

### New

- Roles: team admins manage projects and people; the owner keeps the plan.
- Access per project: can edit, can view, or no access. View-only people can
  look, chat and comment; the server keeps their changes out.
- Choose which notifications pop up in Godot (the panel's menu: Notify me
  about): direct messages, mentions, comments, "bring everyone here", sync
  info. Warnings and errors always show.
- Installing is one file: in Godot, AssetLib, Import…, pick the zip.

### Server

- Test accounts, made on the admin page (Accounts, New test account).
- Fixed: on a server without a key (development), an editor sign-in was
  treated as the open server instead of the account.

## v0.4.1 (2026-09-27)

### Fixed

- Turning YHDE on no longer disturbs your docks or the 3D view. The panel
  asked Godot for about 1,900 px of height (wrapped text in a dock tab that
  isn't in front is measured at almost no width), so Godot squeezed the other
  docks and stretched the view. It now scrolls inside its dock and needs
  about the same room as Godot's own docks.

### New

- Run your team from Godot: new project from this folder (its files go up),
  copy an invite link, see who is in the team and who is here, invite by
  email, cancel invitations. A Team tab while connected.
- Removed from a team? Your open connection closes at once.

### Server

- Admin page: staff sign-in with your account, Accounts, Teams, Promo codes
  and Audit log screens, and moving projects to teams.
- "Have a code?" on the Billing page.

## v0.4.0 (2026-09-27)

Update the server first (`./yhde update`): this add-on signs in through
the server's new sign-in pages.

### New

- Sign in to YHDE from Godot: press "Sign in with your browser" in the YHDE
  panel, allow it on the website, done. No passwords in Godot.
- Your team's projects as cards in the YHDE panel, with who is in each one.
  Click one to connect; a new, empty project folder gets the game's files.
- No server address or codes to type: YHDE connects to its own server.
- Your name in Godot is your account's name, so nobody can pose as someone
  else. Reopening Godot reconnects on its own.
- Invite links still work: a starter project offers to join with its invite.

### Server

- Sign-in for editors (a code you allow on the website), the project list for
  Godot, and connections that open exactly your team's projects.
- Admin: staff accounts (admin and support), users, teams, audit log and promo
  codes on the server (the admin page screens come next).
- The guide describes the new way in; the dashboard links the Godot add-on.

## v0.3.1 (2026-09-27)

### Fixed

- The editor no longer stutters with YHDE on. Moving, panning and dragging in
  your own editor were jagged, even offline, because YHDE looked through the
  whole editor interface four times a second to place teammates' avatars. It
  now finds those places once. Measured in Godot 4.7.2: frames over 25 ms
  while dragging went from 8 in 240 to 1, the same as without YHDE.

### Server

- Accounts and teams: sign up with email, GitHub or Google; make a team or
  join one you're invited to by email; the dashboard shows your real
  projects, statistics and who is connected.
- Plans Solo, Trio, Team and Studio, extra seats and storage, enforced by the
  server. Nothing is charged during the beta.
- Security: rate limits on every website action and per address, names that
  can't impersonate YHDE or carry links, safer sign-in redirects, security
  headers, invite links and codes can be deleted.
- Your data (GDPR): download it, or delete your account, on the Account page.
- The new website: home page, docs, news, status, privacy and terms, the new
  logo, search engine and link-preview support.

Update the server first (`./yhde update`); this add-on works with both.

## v0.3.0 (2026-09-26)

Invite links and starter projects, projects from a zip, add-on updates from
the YHDE panel, live shaders, "bring everyone here", and the new website,
dashboard and admin page.

## v0.2.0 (2026-09-25)

Projects with invite codes, the admin page, live script editing, project chat
and comments.
