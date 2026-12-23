extends SceneTree
# Runs the generated calls in Blood, then checks their effect from GDScript.

var failures := 0

func expect(cond: bool, msg: String) -> void:
	print(("  PASS: " if cond else "  FAIL: ") + msg)
	if not cond:
		failures += 1

func _initialize() -> void:
	call_deferred("run")

func run() -> void:
	var probe: Node2D = ClassDB.instantiate("GdProbe")
	root.add_child(probe)
	var result = probe.call("run")
	expect(str(result).begins_with("ok "), "Blood's own checks: %s" % result)

	expect(probe.name == &"Probe", "name")
	expect(probe.z_index == -7 and not probe.visible, "int and bool")
	expect(probe.modulate == Color(0.25, 0.5, 0.75, 1.0), "Color")
	expect(probe.process_mode == Node.PROCESS_MODE_ALWAYS, "enum")
	expect(probe.is_in_group(&"héroes"), "group")
	expect(probe.transform == Transform2D(Vector2(0, 2), Vector2(-3, 0), Vector2(12.5, -3.25)), "Transform2D")
	expect(probe.get_node("Title").text == "héllo, a string too long to be stored inline", "String")
	expect(probe.get_node("Title").size_flags_horizontal == Control.SIZE_EXPAND | Control.SIZE_SHRINK_END, "flags")
	var spatial: Node3D = probe.get_node("Spatial")
	expect(spatial.transform == Transform3D(Vector3(1, 0, 0), Vector3(2, 4, 0), Vector3(3, 5, 6), Vector3(7, 8, 9)), "Transform3D")
	var texture: Texture2D = probe.get_node("Sprite").texture
	expect(texture.get_image().get_pixel(3, 1) == Color.RED, "object argument and pixel")
	expect(texture.get_reference_count() == 2, "Blood released every reference it took")
	expect(Engine.physics_ticks_per_second == 75, "singleton")

	if OS.get_cmdline_user_args().has("--timing"):
		print("TIMING ", probe.call("timing"))

	var before := Performance.get_monitor(Performance.OBJECT_COUNT)
	expect(probe.call("use_after_free") == null, "a dead handle traps instead of crashing")
	expect(probe.name.begins_with("Probe") and probe.name != &"unreachable", "nothing after the trap ran")
	expect(Performance.get_monitor(Performance.OBJECT_COUNT) == before, "no object leaked")

	# A trap disables its node, so each of these needs its own.
	var plain: Node2D = ClassDB.instantiate("GdProbe")
	root.add_child(plain)
	expect(plain.call("plain_after_free") == null and is_equal_approx(plain.rotation, 0.25), "a plain call on a dead handle traps too")
	var reader: Node2D = ClassDB.instantiate("GdProbe")
	root.add_child(reader)
	expect(reader.call("plain_read_after_free") == null and is_equal_approx(reader.rotation, 0.25), "and so does a plain read")

	var healthy: Node2D = ClassDB.instantiate("GdProbe")
	root.add_child(healthy)
	expect(healthy.call("after_a_trap") == "still works", "a refused call does not break the next node's call")

	expect(healthy.call("recorded") == "Recorded", "a layer that records calls sees both paths")

	print("GD TESTS PASSED" if failures == 0 else "GD TESTS FAILED: %d" % failures)
	quit(0 if failures == 0 else 1)
