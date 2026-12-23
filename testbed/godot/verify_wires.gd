extends SceneTree
# Checks signals, calls between Blood and GDScript, and every kind of argument. The errors it
# prints are expected.

class Enemy extends Node2D:
	signal custom(n: int, note: String)
	var armor := 0
	var hitter: Node = null
	var answers: Array = []
	func hit(damage: int, by: Node) -> int:
		hitter = by
		return 100 - damage + armor
	func call_back(to: Node) -> void:
		to.clear()
		to.note("called back")
		answers.append(to.get_log())
	func end(node: Node) -> void:
		node.free()

var failures := 0

func expect(cond: bool, msg: String) -> void:
	print(("  PASS: " if cond else "  FAIL: ") + msg)
	if not cond:
		failures += 1

func same(got: Variant, want: Variant, msg: String) -> void:
	expect(typeof(got) == typeof(want) and got == want, msg if typeof(got) == typeof(want) and got == want else "%s: got %s, want %s" % [msg, got, want])

func new_wires() -> Node2D:
	var w: Node2D = ClassDB.instantiate("BloodWires")
	root.add_child(w)
	return w

func _initialize() -> void:
	call_deferred("run")

func run() -> void:
	var w := new_wires()
	var enemy := Enemy.new()
	root.add_child(enemy)

	# Engine and script signals call typed Blood methods.
	w.call("wire", enemy)
	w.hide()
	var kid := Sprite2D.new()
	kid.name = "Kid"
	w.add_child(kid)
	enemy.custom.emit(7, "hé")
	enemy.custom.emit(8, "one shot, so this one is not heard")
	same(w.call("get_log"), ["connected true", "visible false", "child Kid", "custom 7 hé"], "Blood methods hear engine and script signals")
	w.call("clear")
	w.call("vanish")
	same(w.call("get_log"), ["vanished"], "hiding a hidden node sends nothing")
	w.show()
	w.call("clear")
	w.call("vanish")
	same(w.call("get_log"), ["vanished", "visible false"], "a node hears a signal it caused itself, after its call")
	w.call("unwire")
	w.show()
	same(w.call("get_log").size(), 2, "a disconnected method hears nothing")

	# A Blood signal with objects and containers.
	var met: Array = []
	w.connect("met", func(who, tags, info, extra): met.append_array([who, tags, info, extra]))
	enemy.position = Vector2(3, 4)
	w.call("meet", enemy)
	same(met, [enemy, ["a", "b"], {"hp": 5}, Vector2(3, 4)], "a Blood signal carries objects and containers")
	var declared: Dictionary = w.get_signal_list().filter(func(s): return s.name == "met")[0]
	expect(declared.args[0].class_name == &"Node2D" and declared.args[3].type == TYPE_NIL, "Godot knows the signal's argument types")

	# Blood calls GDScript.
	same(w.call("ask", enemy), 93, "Blood calls a GDScript method and reads the result")
	expect(enemy.hitter == w and enemy.armor == 3, "GDScript got the arguments, and Blood set a property")

	# A call that arrives while the node is busy waits if it returns nothing, and is refused if not.
	w.call("clear")
	w.call("call_back", enemy)
	same(w.call("get_log"), ["called back"], "calls to a busy node run in order after its own")
	same(enemy.answers, [null], "a busy node cannot answer")

	# Arguments and results.
	same(w.call("describe", kid), "Kid", "an object argument")
	same(w.call("describe", null), "nobody", "null for an optional object")
	same(w.call("names", [kid, enemy]).size(), 2, "an array of objects")
	same(w.call("first_child"), kid, "an object result")
	same(w.call("maybe", null), null, "null for an optional int")
	same(w.call("maybe", 4), 5, "an optional int")
	same(w.call("sum", [1, 2.5]), 3.5, "an array of numbers")
	same(w.call("sum", PackedFloat32Array([1, 0.5])), 1.5, "a packed array where an Array is declared")
	same(w.call("area", Rect2(1, 2, 3, 4)), Rect2(1, 2, 6, 8), "a math type")
	var values := [
		null, true, -3, 1.25, "héllo", Vector2(1, 2), Vector2i(-1, 2), Rect2(1, 2, 3, 4), Rect2i(1, 2, 3, 4),
		Vector3(1, 2, 3), Vector3i(1, -2, 3), Transform2D(1.0, Vector2(2, 3)), Vector4(1, 2, 3, 4), Vector4i(1, 2, 3, 4),
		Plane(1, 0, 0, 4), Quaternion(0, 1, 0, 0), AABB(Vector3(1, 2, 3), Vector3(4, 5, 6)), Basis(Vector3(1, 2, 3), Vector3(4, 5, 6), Vector3(7, 8, 9)),
		Transform3D(Basis.IDENTITY, Vector3(1, 2, 3)), Projection(Vector4(1, 2, 3, 4), Vector4(5, 6, 7, 8), Vector4(9, 1, 2, 3), Vector4(4, 5, 6, 7)),
		Color(0.1, 0.2, 0.3, 0.4), kid, Callable(kid, "queue_free"), Signal(enemy, "custom"), {"a": [1, {"b": null}], 2: "c"}, [1, "x", [null]],
		PackedByteArray([1, 255]), PackedInt32Array([-1, 2]), PackedInt64Array([-1, 2]), PackedFloat32Array([0.5]), PackedFloat64Array([0.1]),
		PackedStringArray(["a", "é"]), PackedVector2Array([Vector2(1, 2)]), PackedVector3Array([Vector3(1, 2, 3)]), PackedColorArray([Color.RED]),
		PackedVector4Array([Vector4(1, 2, 3, 4)]), [], {}, PackedByteArray(), "",
	]
	for v in values:
		same(w.call("echo", v), v, "echo %s" % type_string(typeof(v)))
	same(w.call("echo", ^"a/b"), "a/b", "a NodePath arrives as text")
	var loop: Array = []
	loop.append(loop)
	expect(w.call("echo", loop) is Array, "an array that holds itself ends")
	loop.clear()

	# What does not fit is refused before Blood runs.
	expect(w.callv("describe", [enemy]) == null, "an object of the wrong class is refused")
	expect(w.callv("names", [[kid, null]]) == null, "a null in an array of objects is refused")
	expect(w.callv("names", [[kid, self]]) == null, "a wrong object in an array of objects is refused")
	expect(w.callv("on_child", [null]) == null, "null is refused where an object is required")
	var typed: BoxedCall = BoxedCall.new()
	expect(typed.wrong_class(w, enemy) == null, "a typed call checks the class too")
	same(w.call("describe", kid), "Kid", "refused calls leave the node working")

	# Exported objects.
	w.set("target", enemy)
	same(w.get("target"), enemy, "an exported field holds an object")
	w.set("target", null)
	same(w.get("target"), null, "and null")

	# References.
	var res := Resource.new()
	var before := res.get_reference_count()
	same(w.call("count_refs", {"res": res}), before + 3, "Blood holds a reference while it uses the resource")
	same(res.get_reference_count(), before, "and lets go of every one")
	same(w.call("count_refs", {}), -1, "a missing object is None")

	# Trouble.
	w.call("clear")
	w.call("ask_nobody", enemy)
	expect(w.call("get_log") == null, "calling a method that does not exist traps")
	var x := new_wires()
	x.call("call_back_then_trap", enemy)
	expect(x.call("get_log") == null, "calls waiting for a call that trapped are dropped")
	var y := new_wires()
	y.set("target", enemy)
	root.push_input(InputEventAction.new())
	expect(not is_instance_valid(y), "a node may be freed during its own hook")
	var z := new_wires()
	z.call("leave")
	same(z.call("get_log"), ["leaving", "left"], "a hook that arrives during a call runs after it")
	z.free()
	w.free()
	x.free()
	enemy.free()

	print("=== WIRES TESTS %s ===" % ("PASSED" if failures == 0 else "FAILED (%d)" % failures))
	quit(0 if failures == 0 else 1)

class BoxedCall:
	func wrong_class(w: Object, who: Object) -> Variant:
		return w.call("describe", who)
