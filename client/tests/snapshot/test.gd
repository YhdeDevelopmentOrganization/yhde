extends SceneTree
## Snapshot test: what github_snapshot.gd commits and pushes, against a bare
## repository standing in for GitHub. Needs only git. Run through run.sh.

const Snapshot := preload("res://addons/yhde/ui/github_snapshot.gd")

var fails := 0
var checks := 0
var work: String
var proj: String
var remote: String


func ok(cond: bool, label: String) -> void:
	checks += 1
	if not cond:
		fails += 1
		print("FAIL ", label)


func git(dir: String, args: Array) -> String:
	return str(Snapshot._git(dir, args)["out"])


func snap(message: String) -> Dictionary:
	return Snapshot._snapshot({"dir": proj, "repo": remote, "branch": "", "message": message,
			"quiet": false, "since": -1, "head": -1, "credit": []})


func write(file: String, text: String) -> void:
	var f := FileAccess.open(proj.path_join(file), FileAccess.WRITE)
	f.store_string(text)
	f.close()


func remote_tip() -> String:
	return git(remote, ["rev-parse", "--verify", "--quiet", "refs/heads/main"])


func _init() -> void:
	work = OS.get_environment("WORK")
	proj = work.path_join("proj")
	remote = work.path_join("remote.git")
	DirAccess.make_dir_recursive_absolute(proj)
	git(work, ["init", "--bare", "--initial-branch=main", remote])
	git(proj, ["init", "--initial-branch=main"])
	git(proj, ["config", "user.name", "Snapshot Test"])
	git(proj, ["config", "user.email", "test@example.com"])

	# a: the first snapshot to an empty repository commits and pushes.
	write("a.txt", "a\n")
	var r := snap("first")
	ok(r.get("ok", false) and not r.get("nothing", false), "a: first snapshot pushed (%s)" % [r])
	ok(remote_tip() == git(proj, ["rev-parse", "HEAD"]), "a: the repository has the local commit")

	# b: nothing changed and the repository is up to date.
	r = snap("again")
	ok(r.get("nothing", false), "b: nothing to do (%s)" % [r])

	# c: a commit made by hand that the repository does not have yet is pushed,
	# not reported as nothing changed.
	write("c.txt", "c\n")
	git(proj, ["add", "--all"])
	git(proj, ["commit", "-q", "-m", "by hand"])
	var local := git(proj, ["rev-parse", "HEAD"])
	ok(remote_tip() != local, "c: the repository is behind before the snapshot")
	r = snap("after a commit by hand")
	ok(r.get("ok", false) and not r.get("nothing", false), "c: pushed (%s)" % [r])
	ok(remote_tip() == local, "c: the repository has the commit made by hand")
	ok(git(proj, ["rev-parse", "HEAD"]) == local, "c: no extra commit on top")

	# d: an empty repository and a local history made by hand: pushed as it is.
	git(work, ["init", "--bare", "--initial-branch=main", work.path_join("empty.git")])
	remote = work.path_join("empty.git")
	r = snap("to an empty repository")
	ok(r.get("ok", false) and not r.get("nothing", false), "d: pushed to an empty repository (%s)" % [r])
	ok(remote_tip() == local, "d: the empty repository got the local commit")

	# e: a real change still makes a new commit on top.
	write("e.txt", "e\n")
	r = snap("a change")
	ok(r.get("ok", false) and not r.get("nothing", false), "e: change pushed (%s)" % [r])
	ok(git(proj, ["rev-parse", "HEAD^"]) == local, "e: built on the previous commit")
	ok(remote_tip() == git(proj, ["rev-parse", "HEAD"]), "e: the repository has the new commit")

	print("SNAPSHOT ", "OK" if fails == 0 else "FAILED", " (%d of %d checks failed)" % [fails, checks])
	quit(1 if fails else 0)
