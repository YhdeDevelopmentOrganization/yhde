@tool
extends EditorPlugin
## Takes the guide's screenshots (run.sh) from the editor's own picture: the
## real YHDE panel in each step a new person goes through.

var out := ""
var host # main.gd
var view # ui/first_run.gd


func _enter_tree() -> void:
	out = OS.get_environment("SHOTS_OUT")
	if out != "":
		_run.call_deferred()


func log_line(t: String) -> void:
	print("[shots a %.1f] %s" % [Time.get_ticks_msec() / 1000.0, t])


func wait(s: float) -> void:
	await get_tree().create_timer(s).timeout


func panel_rect() -> Rect2i:
	var r: Rect2 = host.dock.get_global_rect()
	return Rect2i(r.grow(4)).intersection(Rect2i(Vector2i.ZERO, get_viewport().get_visible_rect().size))


func shot(name: String, whole := false) -> void:
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	var img := get_viewport().get_texture().get_image()
	if not whole:
		img = img.get_region(panel_rect())
		img = trim_bottom(img)
	img.save_png(out.path_join(name + ".png"))
	log_line("saved %s (%dx%d)" % [name, img.get_width(), img.get_height()])


## Cuts the empty panel below the last thing drawn, leaving a margin.
func trim_bottom(img: Image) -> Image:
	var bg := img.get_pixel(img.get_width() / 2, img.get_height() - 2)
	var last := 0
	# The footer line at the very bottom (sequence, latency) is left out.
	for y in range(img.get_height() - 48, -1, -1):
		var row_empty := true
		for x in range(8, img.get_width() - 8, 2):
			var c := img.get_pixel(x, y)
			if absf(c.r - bg.r) + absf(c.g - bg.g) + absf(c.b - bg.b) > 0.06:
				row_empty = false
				break
		if not row_empty:
			last = y
			break
	var h := mini(img.get_height(), maxi(last + 28, 160))
	return img.get_region(Rect2i(0, 0, img.get_width(), h))


func redraw() -> void:
	view._last = ""
	view._apply()
	await wait(0.6)


func _run() -> void:
	# The editor only draws when something changes; pictures need every frame.
	OS.low_processor_usage_mode = false
	DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_MAXIMIZED)
	DisplayServer.window_set_size(Vector2i(1920, 1080))
	await wait(3.0)
	var docks := EditorInterface.get_base_control().find_children("*", "VBoxContainer", true, false)
	for d in docks:
		if d.get_script() and str(d.get_script().resource_path).ends_with("first_run.gd"):
			view = d
	if view == null or view.host == null:
		log_line("FAIL no first-run view")
		get_tree().quit(1)
		return
	host = view.host
	EditorInterface.open_scene_from_path("res://levels/sky_island.tscn")
	EditorInterface.set_main_screen_editor("3D")
	host.dock.make_visible()
	await wait(2.0)

	# 1. A new person opens the game: one step, Sign in.
	await shot("editor-signin", true)
	await shot("panel-signin")

	# 2. Opened from an invite link.
	view._join = {"kind": "ticket", "project": "Skyhop", "from": "Alex"}
	await redraw()
	await shot("panel-invite")
	view._join = {}

	# 3. Signing in for real: the code the browser shows (web.py approves it).
	host.account.sign_in()
	var t := 0.0
	while host.account.user_code() == "" and t < 30.0:
		await wait(0.1)
		t += 0.1
	var f := FileAccess.open(OS.get_environment("SHOTS_WORK").path_join("device.json"), FileAccess.WRITE)
	f.store_string(JSON.stringify({"url": host.account._url, "code": host.account.user_code()}))
	f.close()
	await redraw()
	await shot("panel-browser")
	t = 0.0
	while not host.account.signed_in() and t < 120.0:
		await wait(0.2)
		t += 0.2
	if not host.account.signed_in():
		log_line("FAIL the browser never approved the sign-in")
	await wait(3.0)
	await redraw()
	await shot("panel-signed-in")

	# 4. Your projects, or share the game in this folder (two projects shown).
	var real_projects: Array = host.account.projects
	var real_dashboard: Dictionary = host.account.dashboard
	host.account.projects = [{"id": "p1", "name": "Skyhop"}, {"id": "p2", "name": "Night Market"}]
	host.account.dashboard = {"plan": {}}
	await redraw()
	await shot("panel-pick")
	host.account.projects = real_projects
	host.account.dashboard = real_dashboard

	# 5. Connected: files on their way, then in.
	var session = host.session
	var url := OS.get_environment("YHDE_SERVER")
	if OS.get_environment("YHDE_KEY") != "":
		session.set_access_key(url, OS.get_environment("YHDE_KEY"))
	var d: Dictionary = session.get_defaults()
	session.start(url, d.project_id, d.branch_id, "Sam")
	t = 0.0
	while session.get_state() != 3 and t < 60.0:
		await wait(0.1)
		t += 0.1
	await wait(4.0)
	await redraw()
	await shot("panel-done")

	# 6. The panel from then on: who is here, and the team tab.
	view._finish()
	await wait(1.0)
	host.panel._tabs.current_tab = 0
	host.panel._on_tab_changed(0)
	await wait(3.0)
	await shot("panel-people")
	await shot("editor-live", true)
	host._save_setting("project_id", d.project_id)
	host._save_setting("project_name", "Skyhop")
	host.panel.snapshot.account_changed()
	host.panel._tabs.current_tab = 4
	host.panel._on_tab_changed(4)
	await wait(2.0)
	await shot("panel-team")
	# 7. Before a snapshot: the message, and who to credit (three teammates).
	var snap = host.panel.snapshot
	snap._repo.text = "https://github.com/skyhop-team/skyhop.git"
	snap._message.text = "Boss fight first pass"
	snap._show_credits([
		{"name": "Maya", "changes": 412, "credit": true, "github": "maya-dev"},
		{"name": "Lee", "changes": 57, "credit": false, "why": "hasn't allowed it"},
		{"name": "Kim", "changes": 8, "credit": false, "why": "no GitHub linked"},
	])
	snap._status.text = "Changed since the last snapshot. Tick who to credit:"
	await wait(1.0)
	await shot("panel-snapshot")
	session.stop()
	log_line("done")
	get_tree().quit()
