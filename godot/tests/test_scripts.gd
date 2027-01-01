extends Node
## Loads each script. A script with a warning of GDScript is then an error in the log: `debug/gdscript/warnings` in project.godot.
## A folder with a .gdignore is not a part of the project.


func _ready() -> void:
	_load_scripts("res://")
	get_tree().quit()


func _load_scripts(folder: String) -> void:
	if FileAccess.file_exists(folder.path_join(".gdignore")):
		return
	for file: String in DirAccess.get_files_at(folder):
		if file.get_extension() == "gd":
			load(folder.path_join(file))
	for child: String in DirAccess.get_directories_at(folder):
		_load_scripts(folder.path_join(child))
