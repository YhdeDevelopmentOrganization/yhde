@tool
extends VBoxContainer
## Snapshots of the project to a GitHub repository (github_snapshots.md).
##
## A snapshot is one Git commit of the project folder as it is now, with the
## message the person writes, pushed to the repository. Git itself decides
## what goes in, so .gitignore (and the Godot defaults written when there is
## none) keep caches, exports and the Android build folder out. It runs the
## git installed on this computer with this person's own Git sign-in; YHDE
## never sees a GitHub password or token.
##
## Teammates who changed the project since the last snapshot can be credited
## as GitHub co-authors: only those who signed in with GitHub and allowed it
## for this project, and only those the person ticks. Each commit records
## where in YHDE's log it was taken (YHDE-Seq), so the next snapshot, by
## anyone, knows who changed things since.
##
## Every snapshot is made on top of what the repository already has, so
## teammates taking snapshots of the same project never conflict.

const Style := preload("style.gd")
const SETTINGS := "res://.godot/yhde/github.cfg"
## Written when the project has no .gitignore yet (Godot's own defaults).
const DEFAULT_IGNORE := "# Godot 4+ specific ignores\n.godot/\n/android/\n"
const INTERVALS := [["Only when I click", 0], ["Every 30 minutes", 30], ["Every 2 hours", 120]]

var host # main.gd: the account and the project this folder is in

var _repo: LineEdit
var _branch: LineEdit
var _every: OptionButton
var _message: LineEdit
var _credit_me: CheckBox
var _credit_hint: Label
var _button: Button
var _credits: VBoxContainer # who to credit, before a snapshot is taken
var _credit_boxes: Array = [] # [CheckBox, person]
var _confirm: HBoxContainer
var _status: Label
var _thread: Thread
var _cfg := ConfigFile.new()
var _next_auto := 0.0
var _pending := {} # the snapshot waiting for "Commit and push"
var _loaded_credit := ""


func _init() -> void:
	add_theme_constant_override("separation", int(Style.px(6)))
	add_child(Style.caption("GitHub snapshots"))
	var about := Style.label("Commits the project as it is now and pushes it to your repository. Files your .gitignore leaves out stay out.", true, Style.small_size())
	about.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(about)
	_repo = LineEdit.new()
	_repo.placeholder_text = "https://github.com/you/your-game.git"
	_repo.tooltip_text = "The repository snapshots are pushed to. Empty: the folder's own origin remote."
	Style.field(_repo)
	_repo.text_changed.connect(func(_t: String) -> void: _save())
	add_child(_repo)
	var line := HBoxContainer.new()
	line.add_theme_constant_override("separation", int(Style.px(6)))
	_branch = LineEdit.new()
	_branch.placeholder_text = "branch"
	_branch.tooltip_text = "The branch snapshots go to. Empty: the folder's current branch (main in a new repository)."
	_branch.custom_minimum_size = Vector2(Style.px(64), 0)
	Style.field(_branch)
	_branch.text_changed.connect(func(_t: String) -> void: _save())
	line.add_child(_branch)
	_every = OptionButton.new()
	for i in INTERVALS.size():
		_every.add_item(INTERVALS[i][0], i)
	_every.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	# As narrow as the dock: the longest item would set its width otherwise.
	_every.fit_to_longest_item = false
	_every.clip_text = true
	_every.item_selected.connect(func(_i: int) -> void:
		_save()
		_schedule())
	line.add_child(_every)
	add_child(line)
	_message = LineEdit.new()
	_message.placeholder_text = "Commit message"
	_message.tooltip_text = "What this snapshot is. Empty: \"Snapshot\" and the date."
	Style.field(_message)
	_message.text_submitted.connect(func(_t: String) -> void: start(false))
	add_child(_message)
	_button = Button.new()
	_button.text = "Snapshot now"
	Style.secondary_button(_button)
	_button.pressed.connect(func() -> void: start(false))
	add_child(_button)
	_status = Style.label("", true, Style.small_size())
	_status.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(_status)
	_credits = VBoxContainer.new()
	_credits.add_theme_constant_override("separation", int(Style.px(2)))
	_credits.visible = false
	add_child(_credits)
	_confirm = HBoxContainer.new()
	_confirm.add_theme_constant_override("separation", int(Style.px(6)))
	_confirm.visible = false
	var go := Button.new()
	go.text = "Commit and push"
	Style.primary_button(go)
	go.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	go.pressed.connect(_commit_pending)
	_confirm.add_child(go)
	var cancel := Button.new()
	cancel.text = "Cancel"
	Style.quiet_button(cancel)
	cancel.pressed.connect(func() -> void:
		_pending = {}
		_show_credits([])
		_button.disabled = false
		_status.text = "")
	_confirm.add_child(cancel)
	add_child(_confirm)
	_credit_me = CheckBox.new()
	_credit_me.text = "Credit me in this project's snapshots"
	_credit_me.tooltip_text = "Teammates' snapshots can then name you as a co-author on GitHub, through your GitHub account."
	_credit_me.add_theme_font_size_override("font_size", Style.small_size())
	_credit_me.toggled.connect(_on_credit_me)
	add_child(_credit_me)
	_credit_hint = Style.label("", true, Style.small_size())
	_credit_hint.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	add_child(_credit_hint)
	visibility_changed.connect(func() -> void:
		if is_visible_in_tree():
			_refresh_credit())


func _ready() -> void:
	_cfg.load(SETTINGS)
	_repo.text = str(_cfg.get_value("github", "repository", ""))
	_branch.text = str(_cfg.get_value("github", "branch", ""))
	var minutes := int(_cfg.get_value("github", "every", 0))
	for i in INTERVALS.size():
		if INTERVALS[i][1] == minutes:
			_every.select(i)
	var last := float(_cfg.get_value("github", "last", 0.0))
	if last > 0.0:
		_status.text = "Last snapshot %s" % Style.relative_time(last)
	_schedule()
	_refresh_credit()


func _exit_tree() -> void:
	if _thread and _thread.is_started():
		_thread.wait_to_finish()


func _process(_delta: float) -> void:
	var minutes: int = INTERVALS[_every.selected][1] if _every.selected >= 0 else 0
	if minutes > 0 and _next_auto > 0.0 and Time.get_unix_time_from_system() >= _next_auto:
		_schedule()
		start(true)


func _schedule() -> void:
	var minutes: int = INTERVALS[_every.selected][1] if _every.selected >= 0 else 0
	_next_auto = Time.get_unix_time_from_system() + minutes * 60.0 if minutes > 0 else 0.0


func _save() -> void:
	_cfg.set_value("github", "repository", _repo.text.strip_edges())
	_cfg.set_value("github", "branch", _branch.text.strip_edges())
	_cfg.set_value("github", "every", INTERVALS[maxi(_every.selected, 0)][1])
	DirAccess.make_dir_recursive_absolute(SETTINGS.get_base_dir())
	_cfg.save(SETTINGS)


# The project in YHDE: credit needs an account and a project.

func _project() -> String:
	if host == null or host.account == null or not host.account.signed_in():
		return ""
	return str(host._folder_project())


func _changes(since: int) -> Dictionary:
	var project := _project()
	if project == "":
		return {}
	var r: Dictionary = await host.account._request(HTTPClient.METHOD_GET, "/api/editor/changes?project=%s&since=%d" % [project.uri_encode(), since], null, true)
	return r.data if r.code == 200 and r.data is Dictionary else {}


## Shows whether this person can be credited, and lets them allow it.
func _refresh_credit() -> void:
	var project := _project()
	_credit_me.visible = project != ""
	_credit_hint.visible = false
	if project == "" or _loaded_credit == project:
		return
	_loaded_credit = project
	var d := await _changes(1 << 50)
	var you: Dictionary = d.get("you", {})
	_credit_me.set_pressed_no_signal(bool(you.get("allowed", false)))
	var github := str(you.get("github", ""))
	_credit_me.disabled = github == ""
	if github == "":
		_credit_hint.text = "To be credited, sign in with GitHub once on the YHDE website (Account, Sign-in methods)."
	else:
		_credit_hint.text = "As %s on GitHub." % github
	_credit_hint.visible = true


## Signed in or out, or another project: look again.
func account_changed() -> void:
	_loaded_credit = ""
	_refresh_credit()


func _on_credit_me(on: bool) -> void:
	var project := _project()
	if project == "":
		return
	var r: Dictionary = await host.account._request(HTTPClient.METHOD_POST, "/api/editor/git-credit", {"project": project, "allowed": on}, true)
	if r.code != 200:
		_credit_me.set_pressed_no_signal(not on)
		_status.text = "Couldn't save that. Try again."


## Takes a snapshot. `quiet`: a timed one: it credits everyone who allowed it,
## and says nothing when there was nothing new.
func start(quiet: bool) -> void:
	if _thread and _thread.is_started():
		if _thread.is_alive():
			return
		_thread.wait_to_finish()
	if not _pending.is_empty() and not quiet:
		return
	_button.disabled = true
	_status.text = "Looking at what changed…"
	var text := _message.text.strip_edges()
	var job := {
		"dir": ProjectSettings.globalize_path("res://"),
		"repo": _repo.text.strip_edges(),
		"branch": _branch.text.strip_edges(),
		"message": text if text != "" else "Snapshot %s" % Time.get_datetime_string_from_system(false, true),
		"quiet": quiet,
		"since": -1,
		"head": -1,
		"credit": [],
	}
	if _project() != "":
		# Where the last snapshot ended, from the repository itself.
		_thread = Thread.new()
		_thread.start(func() -> void:
			var since := _last_seq(job)
			(func() -> void: _prepared(job, since)).call_deferred())
	else:
		_commit(job)


func _prepared(job: Dictionary, since: int) -> void:
	if _thread and _thread.is_started():
		_thread.wait_to_finish()
	var d := await _changes(maxi(since, 0))
	job["head"] = int(d.get("head", -1))
	var people: Array = d.get("people", [])
	if job.quiet:
		for p in people:
			if bool(p.get("credit", false)):
				job.credit.append(p)
		_commit(job)
		return
	if people.is_empty():
		_commit(job)
		return
	_pending = job
	_show_credits(people)
	_status.text = "Changed since the last snapshot. Tick who to credit:" if people.any(func(p) -> bool: return bool(p.get("credit", false))) else "Changed since the last snapshot:"


func _show_credits(people: Array) -> void:
	for c in _credits.get_children():
		c.queue_free()
	_credit_boxes.clear()
	for p in people:
		var person: Dictionary = p
		var what := "%s (%d changes)" % [str(person.get("name", "")), int(person.get("changes", 0))]
		if bool(person.get("credit", false)):
			var box := CheckBox.new()
			box.text = what
			box.button_pressed = true
			box.tooltip_text = "Named as a co-author, as %s on GitHub" % str(person.get("github", ""))
			box.add_theme_font_size_override("font_size", Style.small_size())
			_credits.add_child(box)
			_credit_boxes.append([box, person])
		else:
			var l := Style.label("%s: %s" % [what, str(person.get("why", ""))], true, Style.small_size())
			l.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
			_credits.add_child(l)
	_credits.visible = not people.is_empty()
	_confirm.visible = not people.is_empty()
	_button.visible = people.is_empty()


func _commit_pending() -> void:
	var job := _pending
	_pending = {}
	if job.is_empty():
		return
	for b in _credit_boxes:
		if (b[0] as CheckBox).button_pressed:
			job.credit.append(b[1])
	_show_credits([])
	_commit(job)


func _commit(job: Dictionary) -> void:
	_button.disabled = true
	_status.text = "Taking a snapshot…"
	if _thread and _thread.is_started():
		_thread.wait_to_finish()
	_thread = Thread.new()
	_thread.start(_run.bind(job))


func _finished(result: Dictionary) -> void:
	_button.disabled = false
	_button.visible = true
	if result.get("ok", false):
		if result.get("nothing", false):
			if not result.get("quiet", false):
				_status.text = "Nothing changed since the last snapshot."
			return
		var now := Time.get_unix_time_from_system()
		_cfg.set_value("github", "last", now)
		_save()
		if not result.get("quiet", false):
			_message.text = ""
		var credited: int = result.get("credited", 0)
		_status.text = "Snapshot pushed (%s)%s" % [str(result.get("commit", "")).left(7), ", crediting %d %s" % [credited, "person" if credited == 1 else "people"] if credited > 0 else ""]
	else:
		_status.text = str(result.get("error", "The snapshot failed."))


# Background thread from here on: nothing below touches the scene tree.

static func _git(dir: String, args: Array) -> Dictionary:
	var output := []
	var all := PackedStringArray(["-C", dir])
	for a in args:
		all.append(str(a))
	var code := OS.execute("git", all, output, true)
	return {"code": code, "out": "".join(PackedStringArray(output)).strip_edges()}


func _run(job: Dictionary) -> void:
	var result := _snapshot(job)
	result["quiet"] = job.get("quiet", false)
	_finished.call_deferred(result)


static func _snapshot(job: Dictionary) -> Dictionary:
	var dir: String = job["dir"]
	# A sign-in prompt in a terminal nobody sees would wait forever.
	OS.set_environment("GIT_TERMINAL_PROMPT", "0")
	if _git(dir, ["--version"])["code"] != 0:
		return {"error": "Git is not installed (or not on the PATH). Install it from git-scm.com, then try again."}
	if not DirAccess.dir_exists_absolute(dir.path_join(".git")):
		var init := _git(dir, ["init", "--initial-branch=main"])
		if init["code"] != 0:
			return {"error": "Could not make a Git repository here: " + _short(init["out"])}
	if not FileAccess.file_exists(dir.path_join(".gitignore")):
		var f := FileAccess.open(dir.path_join(".gitignore"), FileAccess.WRITE)
		if f:
			f.store_string(DEFAULT_IGNORE)
			f.close()
	var repo: String = job["repo"]
	var origin := _git(dir, ["remote", "get-url", "origin"])
	if not repo.is_empty() and origin["out"] != repo:
		var remote := _git(dir, ["remote", "set-url" if origin["code"] == 0 else "add", "origin", repo])
		if remote["code"] != 0:
			return {"error": "Could not use that repository address: " + _short(remote["out"])}
	elif repo.is_empty() and origin["code"] != 0:
		return {"error": "Enter the address of your GitHub repository first."}
	var who := _git(dir, ["config", "user.name"])
	if who["code"] != 0 or who["out"].is_empty():
		return {"error": "Git does not know your name yet. Run: git config --global user.name \"Your Name\" and git config --global user.email you@example.com"}
	var branch := _branch_of(dir, job)
	var ref := "refs/heads/" + branch

	# The files go through an index of their own: what the person has staged
	# for their own commits stays as it is.
	var index := dir.path_join(".git").path_join("yhde-snapshot-index")
	for attempt in 2:
		var fetched := _git(dir, ["fetch", "--quiet", "origin", branch])
		var remote_tip := ""
		if fetched["code"] == 0:
			remote_tip = _git(dir, ["rev-parse", "FETCH_HEAD"])["out"]
		elif not _remote_branch_missing(fetched["out"]):
			return {"error": "Could not reach the repository: " + _short(fetched["out"])}
		var local := _git(dir, ["rev-parse", "--verify", "--quiet", ref])
		var local_tip: String = local["out"] if local["code"] == 0 else ""
		# Whether the person's own index follows the branch with nothing staged
		# by hand: then it follows the snapshot too, and git status stays clean.
		var on_branch: bool = _git(dir, ["symbolic-ref", "-q", "HEAD"])["out"] == ref
		var unstaged := false
		if on_branch:
			if local_tip.is_empty():
				unstaged = _git(dir, ["ls-files"])["out"].is_empty()
			else:
				unstaged = _git(dir, ["diff", "--cached", "--quiet", local_tip])["code"] == 0

		OS.set_environment("GIT_INDEX_FILE", index)
		_git(dir, ["read-tree", "--empty"])
		# Godot's ~ copies of loaded native libraries (~libname.dll) are left out,
		# as YHDE never shares them either.
		var added := _git(dir, ["add", "--all", "--", ".", ":(glob,exclude)**/~*"])
		var tree := _git(dir, ["write-tree"])
		OS.unset_environment("GIT_INDEX_FILE")
		DirAccess.remove_absolute(index)
		if added["code"] != 0 or tree["code"] != 0:
			return {"error": "Git could not read the files: " + _short(added["out"] + "\n" + tree["out"])}

		# Built on both this computer's branch and the repository's, whoever
		# made them: nothing is ever dropped, and the push never conflicts.
		var parents := []
		if not local_tip.is_empty() and not remote_tip.is_empty() and local_tip != remote_tip:
			if _git(dir, ["merge-base", "--is-ancestor", local_tip, remote_tip])["code"] == 0:
				parents = [remote_tip]
			elif _git(dir, ["merge-base", "--is-ancestor", remote_tip, local_tip])["code"] == 0:
				parents = [local_tip]
			elif _git(dir, ["merge-base", local_tip, remote_tip])["code"] != 0:
				# No shared history: the repository's history was rewritten (squashed
				# or cleared). The repository's wins; merging the old one back in would
				# undo the rewrite. The files are all in the new tree either way.
				parents = [remote_tip]
			else:
				parents = [local_tip, remote_tip]
		elif not local_tip.is_empty():
			parents = [local_tip]
		elif not remote_tip.is_empty():
			parents = [remote_tip]
		var sha := ""
		if parents.size() == 1 and _git(dir, ["rev-parse", parents[0] + "^{tree}"])["out"] == tree["out"]:
			if parents[0] != local_tip:
				_git(dir, ["update-ref", ref, parents[0]])
				_follow(dir, ref, on_branch and unstaged)
				return {"ok": true, "nothing": true}
			if local_tip == remote_tip:
				return {"ok": true, "nothing": true}
			# The files are already committed here, but the repository does not have
			# that commit yet: push it as it is.
			sha = local_tip
		else:
			var args := ["commit-tree", tree["out"]]
			for parent in parents:
				args.append_array(["-p", parent])
			args.append_array(["-m", _message_of(job)])
			var commit := _git(dir, args)
			if commit["code"] != 0:
				return {"error": "Git could not commit: " + _short(commit["out"])}
			var moved := _git(dir, ["update-ref", ref, commit["out"]] + ([local_tip] if not local_tip.is_empty() else []))
			if moved["code"] != 0:
				return {"error": "The branch changed while the snapshot was made. Try again."}
			_follow(dir, ref, on_branch and unstaged)
			sha = commit["out"]
		var pushed := _git(dir, ["push", "--quiet", "origin", sha + ":" + ref])
		if pushed["code"] == 0:
			return {"ok": true, "commit": sha, "credited": _coauthors(job).size()}
		if attempt == 0 and (pushed["out"].contains("non-fast-forward") or pushed["out"].contains("fetch first") or pushed["out"].contains("rejected")):
			continue # a teammate pushed in between: build on theirs and try once more
		if pushed["out"].contains("Authentication") or pushed["out"].contains("could not read Username") or pushed["out"].contains("Permission"):
			return {"error": "GitHub refused the sign-in. Sign Git in to GitHub on this computer (for example: gh auth login, then gh auth setup-git) and try again."}
		return {"error": "The snapshot is committed here but could not be pushed: " + _short(pushed["out"])}
	return {"error": "Teammates keep pushing at the same time. Try again in a moment."}


static func _branch_of(dir: String, job: Dictionary) -> String:
	var branch: String = job["branch"]
	if branch.is_empty():
		var current := _git(dir, ["symbolic-ref", "--short", "HEAD"])
		branch = current["out"] if current["code"] == 0 and not current["out"].is_empty() else "main"
	return branch


## The message as written, then the trailers: where in YHDE's log the
## snapshot was taken, and the teammates credited as co-authors.
static func _message_of(job: Dictionary) -> String:
	var text: String = str(job["message"]).strip_edges()
	var trailers := PackedStringArray()
	if int(job.get("head", -1)) >= 0:
		trailers.append("YHDE-Seq: %d" % int(job["head"]))
	trailers.append_array(_coauthors(job))
	return text if trailers.is_empty() else text + "\n\n" + "\n".join(trailers)


## The Co-authored-by lines: only GitHub no-reply addresses, on one line each.
static func _coauthors(job: Dictionary) -> PackedStringArray:
	var out := PackedStringArray()
	for p in job.get("credit", []):
		var email := str(p.get("email", ""))
		if not email.ends_with("@users.noreply.github.com") or email.contains("\n") or email.contains(">") or email.contains(" "):
			continue
		var name := str(p.get("name", "")).replace("\n", " ").replace("<", "").replace(">", "").strip_edges()
		out.append("Co-authored-by: %s <%s>" % [name, email])
	return out


## Where in YHDE's log the newest snapshot on this branch was taken (from its
## YHDE-Seq line), here or in the repository; 0 when there is none yet.
static func _last_seq(job: Dictionary) -> int:
	var dir: String = job["dir"]
	OS.set_environment("GIT_TERMINAL_PROMPT", "0")
	if not DirAccess.dir_exists_absolute(dir.path_join(".git")):
		return 0
	var branch := _branch_of(dir, job)
	var tips := PackedStringArray()
	var repo: String = job["repo"]
	var remote := repo if not repo.is_empty() else "origin"
	if _git(dir, ["fetch", "--quiet", remote, branch])["code"] == 0:
		tips.append(_git(dir, ["rev-parse", "FETCH_HEAD"])["out"])
	var local := _git(dir, ["rev-parse", "--verify", "--quiet", "refs/heads/" + branch])
	if local["code"] == 0:
		tips.append(local["out"])
	var best := 0
	var seq_line := RegEx.create_from_string("(?m)^YHDE-Seq: (\\d+)$")
	for tip in tips:
		var body: String = _git(dir, ["log", "-1", "--format=%B", tip])["out"]
		var m := seq_line.search(body)
		if m:
			best = maxi(best, int(m.get_string(1)))
	return best


static func _follow(dir: String, ref: String, index_follows: bool) -> void:
	if not index_follows:
		return
	_git(dir, ["read-tree", ref])
	_git(dir, ["update-index", "-q", "--refresh"])


static func _remote_branch_missing(out: String) -> bool:
	return out.contains("couldn't find remote ref") or out.contains("could not find remote ref")


static func _short(text: String) -> String:
	var lines := text.split("\n", false)
	return lines[lines.size() - 1] if not lines.is_empty() else text
