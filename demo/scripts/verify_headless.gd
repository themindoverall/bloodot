extends SceneTree

var failures: Array[String] = []
var lap_signals: Array = []
var settled_signals: Array = []

func expect(cond: bool, msg: String) -> void:
	if not cond:
		failures.append(msg)
		push_error("FAIL: " + msg)
	else:
		print("  PASS: " + msg)

func _on_lap(lap_count: int, total_distance: float) -> void:
	lap_signals.append([lap_count, total_distance])

func _on_settled(final_pos: Vector2) -> void:
	settled_signals.append(final_pos)

func _initialize() -> void:
	call_deferred("_run_suite")

func _run_suite() -> void:
	print("=== Bloodot Godot 4.8 Headless Integration Test ===")

	# 1. Verify ClassDB registration and inheritance
	expect(ClassDB.class_exists("BloodOrbiter"), "ClassDB has BloodOrbiter")
	expect(ClassDB.class_exists("BloodSpring"), "ClassDB has BloodSpring")
	expect(ClassDB.is_parent_class("BloodOrbiter", "Node2D"), "BloodOrbiter inherits Node2D")
	expect(ClassDB.is_parent_class("BloodSpring", "Node2D"), "BloodSpring inherits Node2D")

	# 2. Load and mount main.tscn
	var packed: PackedScene = load("res://scenes/main.tscn")
	expect(packed != null, "Loaded res://scenes/main.tscn")
	var main_node: Node = packed.instantiate()
	root.add_child(main_node)
	await process_frame

	var orbiter: Node2D = main_node.get_node("Orbiter")
	var spring_node: Node2D = main_node.get_node("SpringFollower")
	expect(orbiter != null and orbiter.get_class() == "BloodOrbiter", "Scene Orbiter is BloodOrbiter")
	expect(spring_node != null and spring_node.get_class() == "BloodSpring", "Scene SpringFollower is BloodSpring")

	spring_node.connect("settled", Callable(self, "_on_settled"))
	for _i in range(5):
		await physics_frame
	expect(settled_signals.is_empty(), "BloodSpring placed on its target stays settled")

	# 3. Verify property read/write
	orbiter.set("orbit_radius", 120.0)
	expect(is_equal_approx(float(orbiter.get("orbit_radius")), 120.0), "BloodOrbiter orbit_radius get/set")
	orbiter.set("center", Vector2(300.0, 200.0))
	expect(orbiter.get("center").is_equal_approx(Vector2(300.0, 200.0)), "BloodOrbiter center Vector2 get/set")
	orbiter.set("pulse_amplitude", 15.0)
	expect(is_equal_approx(float(orbiter.get("pulse_amplitude")), 15.0), "BloodOrbiter pulse_amplitude get/set")

	# 4. Verify bound methods + signals on BloodOrbiter
	orbiter.call("reset_orbit")
	orbiter.set("orbit_speed", 10.0)
	var boosted: float = float(orbiter.call("boost", 1.1))
	expect(is_equal_approx(boosted, 11.0), "BloodOrbiter.boost(1.1) returns 11.0")

	orbiter.connect("lap_completed", Callable(self, "_on_lap"))
	var start_pos: Vector2 = orbiter.position
	for _i in range(90):
		await process_frame
		if lap_signals.size() > 0:
			break

	expect(orbiter.position.distance_to(start_pos) > 1.0, "BloodOrbiter moved in _process")
	expect(int(orbiter.call("get_lap_count")) >= 1, "BloodOrbiter completed at least 1 lap")
	expect(float(orbiter.call("get_total_distance")) > 100.0, "BloodOrbiter accumulated travel distance")
	expect(lap_signals.size() >= 1, "BloodOrbiter emitted lap_completed signal to GDScript")
	var summary: String = String(orbiter.call("get_summary"))
	expect(summary.begins_with("BloodOrbiter | laps="), "BloodOrbiter.get_summary() returned Blood string: " + summary)

	# 5. Verify BloodSpring properties, methods, _physics_process, and settled signal
	spring_node.set("stiffness", 220.0)
	spring_node.set("damping", 26.0)
	var dest := Vector2(640.0, 360.0)
	spring_node.set("target", dest)
	spring_node.call("apply_impulse", Vector2(180.0, -90.0))
	expect(not bool(spring_node.call("is_settled")), "BloodSpring wakes on apply_impulse")
	expect(float(spring_node.call("get_kinetic_energy")) > 10000.0, "BloodSpring kinetic energy reflects impulse")
	var vel: Vector2 = spring_node.call("get_velocity")
	expect(vel.length() > 150.0, "BloodSpring.get_velocity() returns Vector2")

	for _i in range(240):
		await physics_frame
		if settled_signals.size() > 0:
			break

	expect(bool(spring_node.call("is_settled")), "BloodSpring settled after physics frames")
	expect(spring_node.position.distance_to(dest) < 1.0, "BloodSpring converged to target position")
	expect(settled_signals.size() >= 1, "BloodSpring emitted settled(Vector2) signal to GDScript")
	if settled_signals.size() >= 1:
		var sig_pos: Vector2 = settled_signals[0]
		expect(sig_pos.distance_to(dest) < 1.0, "settled signal payload matches target position")

	# Clean up mounted scene before quitting
	main_node.queue_free()
	await process_frame

	if failures.is_empty():
		print("=== ALL BLOODOT GODOT 4.8 INTEGRATION TESTS PASSED ===")
		quit(0)
	else:
		print("=== FAILED (%d failures) ===" % failures.size())
		quit(1)
