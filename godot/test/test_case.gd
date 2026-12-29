extends SceneTree
## What the tests of the addon share, except test_pitaya_client.gd: a test is a script with the function `run()`.
## No class name of the addon is in a test: a script loads the addon here, thus the parser does not know it.

var failures := 0


func _initialize() -> void:
	if GDExtensionManager.load_extension("res://addons/pitaya/pitaya.gdextension") != GDExtensionManager.LOAD_STATUS_OK:
		quit(1)
		return
	@warning_ignore("redundant_await")
	await run()
	print("%d failures" % failures)
	quit(mini(failures, 1))


func run() -> void:
	pass


func check(what: String, result: Variant, expected: Variant) -> void:
	if typeof(result) != typeof(expected) or result != expected:
		failures += 1
		printerr("%s: %s, expected %s" % [what, result, expected])


## A static function of the class.
func call_static(function: StringName, ...arguments: Array) -> Variant:
	return Callable(ClassDB, &"class_call_static").callv([&"PitayaClient", function] + arguments)


func constant(name: StringName) -> int:
	return ClassDB.class_get_integer_constant(&"PitayaClient", name)
