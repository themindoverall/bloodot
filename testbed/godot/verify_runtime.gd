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

	# A node of one Blood class reads and changes the state of another.
	var hub: Node2D = ClassDB.instantiate("BloodHub")
	var drawn: Array = []
	hub.connect("drawn", func(seen: int): drawn.append(seen))
	root.add_child(hub)
	var other := new_probe()
	other.name = "Other"
	expect(hub.call("bump", "../Other") == 10 and other.call("get_count") == 10, "a peer's state can be changed and read")
	expect(hub.call("bump", "../Nobody") == -1, "a node of another class is no peer")
	expect(hub.call("bump", "/root") == -1, "a node that is not Blood's is no peer")
	expect(hub.call("read_self") == false, "a node cannot borrow the state its own call has")
	expect(hub.call("bump_twice", "../Other") and hub.call("bump", "../Other") == 20, "a state is lent once at a time")

	# Input and drawing.
	var click := InputEventMouseButton.new()
	click.button_index = MOUSE_BUTTON_LEFT
	click.pressed = true
	click.position = Vector2(12, 34)
	root.push_input(click)
	var seen: String = hub.call("get_seen")
	expect(seen.begins_with("input Left Mouse Button") and seen.ends_with("|click 12.0 34.0"), "input hooks receive the event: " + seen)
	await process_frame
	await process_frame
	expect(drawn.size() == 1, "draw runs once")
	hub.queue_redraw()
	await process_frame
	await process_frame
	expect(drawn.size() == 2 and drawn[1] == 2, "draw runs again when asked, with the state of now")

	# A trap while a peer is borrowed loses its state, so both nodes stop.
	expect(hub.call("trap_in", "../Other") == null and hub.call("get_seen") == null, "a trap in a peer disables the caller")
	expect(other.call("get_count") == null, "a trap in a peer disables the peer")
	expect(a.call("get_count") == 2, "a trap in a peer leaves other nodes alone")
	other.free()
	hub.free()

	a.free()
	print("=== RUNTIME TESTS %s ===" % ("PASSED" if failures == 0 else "FAILED (%d)" % failures))
	quit(0 if failures == 0 else 1)
