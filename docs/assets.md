# Files

How project files (textures, models, audio, scripts, scenes, `project.godot`)
are stored and shared. The decision behind it is
[ADR 0005](adr/0005-asset-versioning.md).

Server: `server/src/YHDE.Server/Assets/`. Editor:
`client/gdextension/src/assets/`. Tested by the two-editor end-to-end test
(phase 7, and phase 8 for `.blend`).

## 1. Log and Bytes Are Separate

| | Carries | Over |
|---|---|---|
| The log | Which content each file path has | WebSocket, as operations |
| The blob store | The file contents | HTTPS |

Operations never carry file bytes, so the log stays small and fast to replay.

## 2. How a File Is Known

A file is known by its project path (`res://...`). Its content is known by
the SHA-256 of the bytes. A new version of a file is simply a new hash for the
same path, recorded by an `UpdateAsset` operation, so every change of a file
is in the log with who made it.

## 3. The Blob Store

A blob's name is the hex SHA-256 of its bytes
([BlobStore.cs](../server/src/YHDE.Server/Assets/BlobStore.cs)). So:

- Identical bytes are stored once, however many files or projects use them.
- A stored blob never changes.
- Any blob can be checked by hashing it again.

Uploads can be resumed. Bytes are appended to a part file at the offset the
client gives, and the part becomes a blob only when its hash matches the name
it was uploaded under. Each uploader (a person, an invite code, the server
key) has their own part file, so wrong bytes sent by one never reset
another's progress. One uploader may have at most 64 unfinished uploads, and
parts nobody continued for a week are removed every hour.

### Which project holds a file

The store is shared, but a project only sees the files it holds
(`project_blobs`, [016_project_blobs.sql](../server/src/YHDE.Server/Persistence/Migrations/016_project_blobs.sql)).
A project holds a file once someone who may edit it uploaded the whole file
there, or once its log refers to it. Knowing a hash is never enough: when the
store already has the bytes for another project, the upload still has to send
all of them, and they are checked before the project gets the file (the copy
on disk stays one). A file a project does not hold looks exactly like a file
that does not exist: 404 on `GET` and `HEAD`, and listed by `/assets/missing`.

An upload that no operation uses yet is *pending*. Pending uploads count
toward the project owner's storage from the moment they finish, and the quota
is checked before an upload starts (507 when it would not fit), so bytes
cannot pile up outside the log. A pending upload that no operation used within
two days is forgotten, and its bytes are removed when no project holds them
and they were not touched within a day (`BlobJanitor`). Uploads also stop
while the disk has less than `Yhde:MinFreeDiskBytes` free (2 GiB by default);
the admin page warns before that.

Blobs no operation refers to any more (after a project is deleted) are removed
by a sweep. Blobs younger than a day are kept, because an upload in progress
is not in the log yet; a blob asked for again is touched, so it counts as young.

## 4. Sharing a File

1. The editor hashes the file.
2. It asks the server which hashes are missing (`POST /assets/missing`).
3. It uploads only those, in chunks (`PATCH /assets/blobs/{hash}`).
4. It sends `RegisterAsset` or `UpdateAsset`. The server accepts the
   operation only if the project holds the blob (otherwise `AssetMissing`,
   and the editor uploads it again and resends).

Receiving is the reverse: the operation arrives, the editor downloads the hash
if it doesn't have it, checks the hash and writes the file. The routes are in
[network_protocol.md](network_protocol.md) §5.

## 5. What the Editor Does

- Order. A file goes into the log after its `.uid` and `.import` files and
  after the project files it depends on (`"d"` in the payload). A receiver
  holds a file until those are written, has the editor import each batch
  before scene edits that use it are applied, and lets the editor scan a new
  folder before writing into it. A new importable file is shared once the
  editor has imported it, so its uid is the same for everyone
  ([ADR 0009](adr/0009-shared-imports-and-dependencies.md)).
- Edits that use a new file wait until that file's registration has gone out.
- Files imported with an outside tool. For `.blend` (and FBX set to
  FBX2glTF), the import result in `.godot/imported/` (`dest_files` and the
  `.md5`) is shared with the source, and receivers use it instead of importing
  again. Teammates don't need Blender. These are the only `.godot` files the
  server accepts. A file whose `.import` says `importer="keep"` or `"skip"`
  (the godot-xr-tools hand `.blend` files) is never imported, waited for or
  imported again.
- What is shared. Folders that only hold one computer's tools and caches are
  never shared: `.godot`, `.import`, `.mono`, `.git`, `.svn`, `.hg`, `.bzr`,
  `.jj`, `.vs`, `.vscode`, `.idea`, `.fleet`, `.gradle`, `.cache`, `.venv`,
  `.yhde` and the system trash folders. Other folders that start with a dot
  are shared like any other (add-ons such as OpenXR Vendors keep their
  libraries in `.bin/`). Files whose name starts with `~` are never shared:
  on Windows the editor loads a copy of each GDExtension library named
  `~name.dll` next to it.
- `.gitignore`. What the project's `.gitignore` files leave out (the root one
  and those in folders below it) is not shared and not written: exports,
  `/android/`, build output. A `.yhdeignore` next to a `.gitignore` uses the
  same rules and is read after it, so it can leave out more or bring back
  (`!`) what git leaves out. `project.godot`, the ignore files themselves and
  shared import results are never ignored. Files the log already has that are
  ignored here are simply left alone; nobody's copy is deleted.
- Open scenes and resources travel as operations. Their bytes are shared when
  they first appear and when they change outside the editor. Files the engine
  writes itself are taken in, never sent again.
- The YHDE add-on folder (`addons/yhde/`, any letter case) is never shared or
  touched. Names Windows cannot store are not shared either, and the sender
  is told once: `< > " | ? *`, the device names (`CON`, `NUL`, `COM1`...)
  with any extension, a name ending in a space or a dot. Names that differ
  only in capitals are refused by the server. Godot 4.7 and newer write
  paths longer than 260 characters on Windows, so long paths are not
  refused. `project.godot` can change but can't be deleted or moved; the
  editor and the server both refuse that.
- A file is deleted for the team only when this editor had it with the
  log's bytes (or made it) and it then disappeared
  ([ADR 0018](adr/0018-deletions-need-proof.md)). A file written here from
  the log counts as had only once a scan has found it on disk at least two
  seconds after the write: the editor removes some files right after they
  appear (an orphaned `.import` or `.uid`), and a file that vanished before
  any scan saw it never really arrived. It is fetched again instead. A file the editor could not
  write (a read-only folder, a full disk, a locked file) is "not written
  here": the panel lists it with the reason, the editor tries again, and
  nothing is sent for it from this editor until the log's version is written
  or the person chooses "Keep mine". A file the log has that is missing here
  for no known reason is fetched again.
- When 20 or more known files disappear in one scan, or more than a fifth of
  a small project, or all of an add-on or of a top-level folder (a folder
  deleted by mistake, a wrong checkout), nothing is deleted for the team. The
  panel asks whether to restore them or delete them for everyone. Files a
  teammate deletes go to this computer's trash.
- Writing a teammate's file never removes this computer's copy first: the
  old file stays until the new one is in place.
- Registering bytes the log already has for that path is answered
  `AlreadyCurrent` and not logged.
- A change names the bytes it replaces (`o`). The server refuses with
  `Outdated` an update, move or deletion whose `o` is not what the path holds
  now, and a registration of a path another file already has. The editor
  keeps its copy in `.godot/yhde/replaced/` and takes the current version.
- Each editor remembers the last file operation it applied per file, and skips
  ones delivered again after a re-sync, so old bytes never overwrite newer
  work. A received `.uid` or `.import` waits up to 30 seconds for its file's
  operation, and a sidecar the editor removes because its file is missing is
  never shared as a deletion.
- If the log is ahead of what an editor applied and nothing is waiting, the
  editor re-syncs after a few seconds.
- `project.godot`. A teammate's version is applied setting by setting.
  Which add-ons are enabled, and whether Blender and FBX2glTF import is on,
  stay as they are on each computer (an editor without Blender offers to turn
  `.blend` import off, which must not turn it off for everyone). Settings the
  editor reads only when it starts (XR, renderer, rendering driver, physics
  engine, autoloads) are applied and the person is told to restart. The
  main scene, the icon and the autoload scripts go into the log before
  `project.godot` (`"d"`), so no editor points at a file it lacks.
- Loop guards. A file YHDE asked the editor to import more than three times a
  minute with the same bytes is left alone for the rest of that minute, with
  a notice. A file
  that changes again each time a teammate's version arrives (an import, a
  tool script or another program rewrites it) is sent back at most three
  times a minute, then not for two minutes, with a notice. The editor is
  asked to rescan the project at most every two seconds.
- Cost. A scan pass takes at most 1.5 ms of each frame and waits four times
  as long as it took before the next pass (1 to 10 seconds). Files are
  looked up by hash through an index, not by going through every file.
  Four transfers run side by side.

## 6. Checks

- Every transfer is checked against its hash; a mismatch is thrown away (422).
- File routes need the same secret as the WebSocket and are rate limited
  ([security.md](security.md)).
- A person with view access can't change files: their file operations are
  refused like any other edit.

## 7. Rules

1. File bytes never go over the operation stream.
2. Identical bytes are stored once, compressed on disk (Brotli) when that saves at least 10 %.
   Files that are compressed already (PNG, JPEG, Ogg, zip...) stay as they are; readers always
   get the original bytes. `Yhde:CompressBlobs=false` stops new compression. A server older
   than this change cannot read the compressed `<hash>.br` files, so don't downgrade past it.
3. A stored blob never changes, so old history always finds its files.
4. Every transfer is hash checked.
5. Every file change is an operation in the log.

## See Also

- [operation_system.md](operation_system.md) §3, [network_protocol.md](network_protocol.md) §5,
  [database.md](database.md), [versioning.md](versioning.md),
  [ADR 0005](adr/0005-asset-versioning.md)
