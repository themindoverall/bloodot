extends SceneTree
# Checks what the runtime promises when Blood code misbehaves. The errors it prints are expected.

var failures := 0
var pings: Array = []
var counts_seen: Array = []

func expect(cond: bool, msg: String) -> void:
	print(("  PASS: " if cond else "  FAIL: ") + msg)
	if not cond:
		failures += 1

func new_probe() -> Node2D:
	var probe: Node2D = ClassDB.instantiate("BloodProbe")
	root.add_child(probe)
	return probe

func _initialize() -> void:
	call_deferred("run")

func run() -> void:
	# Signals wait until the state is committed, so a listener may call back in.
	var a := new_probe()
	a.connect("pinged", func(count: int, label: String):
		pings.append([count, label])
		counts_seen.append(a.call("get_count")))
	a.set("label", "héllo")
	a.call("ping_twice")
	expect(pings == [[1, "héllo"], [2, "héllo"]], "signals arrive in order with their arguments")
	expect(counts_seen == [2, 2], "listeners can call back in and see committed state")

	# State owns ordinary Blood data across calls.
	a.call("remember", "x")
	expect(a.call("remember", "yy") == "x|yy", "an owned Vec<str> survives between calls")

	# Bad arguments are refused before Blood runs.
	expect(a.callv("remember", []) == null, "a missing argument is refused")
	expect(a.callv("remember", [5]) == null, "a wrongly typed argument is refused")
	expect(a.call("get_count") == 2, "refused calls leave the node working")

	# A trap drops the call's signals and disables only that node.
	pings.clear()
	var b := new_probe()
	b.connect("pinged", func(count: int, label: String): pings.append([count, label]))
	b.call("emit_then_trap")
	expect(pings.is_empty(), "signals emitted before a trap are discarded")
	expect(b.call("get_count") == null, "a trapped node refuses later calls")
	expect(a.call("get_count") == 2, "other nodes keep running after a trap")
	b.free()
	expect(a.call("remember", "z") == "x|yy|z", "freeing a trapped node is safe")

	# A listener may delete the emitter while its signals are being sent.
	pings.clear()
	var c := new_probe()
	var relay := func(count: int, _label: String): pings.append(count)
	c.connect("pinged", relay)
	c.connect("pinged", func(_count: int, _label: String): c.queue_free())
	c.call("ping_twice")
	await process_frame
	expect(pings == [1, 2] and not is_instance_valid(c), "a listener may queue_free the emitter")

	# std.hot has 65,536 slots: this only finishes if freeing a node releases its state.
	var made := 0
	for i in range(70000):
		var n: Object = ClassDB.instantiate("BloodProbe")
		if n.call("get_count") == 0:
			made += 1
		n.free()
	expect(made == 70000, "70,000 nodes created and freed in turn all get state")

	a.free()
	print("=== RUNTIME TESTS %s ===" % ("PASSED" if failures == 0 else "FAILED (%d)" % failures))
	quit(0 if failures == 0 else 1)
