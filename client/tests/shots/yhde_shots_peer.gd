@tool
extends EditorPlugin
## The teammate in the guide's screenshots (run.sh): connects as Maya, opens
## the level and stays until the pictures are taken.

func _enter_tree() -> void:
	_run.call_deferred()


func _run() -> void:
	await get_tree().create_timer(2.0).timeout
	var session = get_tree().root.find_children("YhdeSession", "", true, false)[0]
	var url := OS.get_environment("YHDE_SERVER")
	if OS.get_environment("YHDE_KEY") != "":
		session.set_access_key(url, OS.get_environment("YHDE_KEY"))
	var d: Dictionary = session.get_defaults()
	session.start(url, d.project_id, d.branch_id, "Maya")
	EditorInterface.open_scene_from_path("res://levels/sky_island.tscn")
	print("[shots b] connecting as Maya")
	var done := OS.get_environment("SHOTS_WORK").path_join("shots.done")
	var t := 0.0
	while not FileAccess.file_exists(done) and t < 360.0:
		await get_tree().create_timer(0.5).timeout
		t += 0.5
	session.stop()
	get_tree().quit()
