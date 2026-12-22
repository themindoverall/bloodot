extends Node2D

@onready var orbiter: BloodOrbiter = $Orbiter
@onready var spring_follower: BloodSpring = $SpringFollower
@onready var hud_label: Label = $HudLayer/HudLabel

var last_lap_event: String = "waiting for first lap..."
var settle_events: int = 0

func _ready() -> void:
	orbiter.lap_completed.connect(_on_lap_completed)
	spring_follower.settled.connect(_on_spring_settled)
	_update_hud()

func _on_lap_completed(lap_count: int, total_distance: float) -> void:
	last_lap_event = "Signal lap_completed(lap=%d, distance=%.1f px)" % [lap_count, total_distance]

func _on_spring_settled(final_pos: Vector2) -> void:
	settle_events += 1
	last_lap_event = "Signal settled #%d at (%.1f, %.1f)" % [settle_events, final_pos.x, final_pos.y]

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventMouseButton and event.pressed:
		if event.button_index == MOUSE_BUTTON_LEFT:
			spring_follower.target = event.position
		elif event.button_index == MOUSE_BUTTON_RIGHT:
			var dir: Vector2 = (event.position - spring_follower.position).normalized()
			spring_follower.apply_impulse(dir * 650.0)
	elif event is InputEventKey and event.pressed and not event.echo:
		if event.keycode == KEY_SPACE:
			orbiter.boost(1.25)
		elif event.keycode == KEY_B:
			orbiter.boost(-1.0)
		elif event.keycode == KEY_R:
			orbiter.reset_orbit()
			orbiter.orbit_speed = 1.6
			spring_follower.target = orbiter.center
			spring_follower.snap_to_target()

func _process(_delta: float) -> void:
	queue_redraw()
	_update_hud()

func _draw() -> void:
	draw_arc(orbiter.center, orbiter.orbit_radius, 0.0, TAU, 96, Color(0.28, 0.55, 0.75, 0.35), 2.0, true)
	draw_line(spring_follower.target, spring_follower.position, Color(0.32, 0.78, 1.0, 0.5), 2.0, true)
	draw_circle(spring_follower.target, 5.0, Color(0.95, 0.35, 0.42, 0.8))

func _update_hud() -> void:
	var vel: Vector2 = spring_follower.get_velocity()
	var ke: float = spring_follower.get_kinetic_energy()
	var settled_str: String = "settled" if spring_follower.is_settled() else "moving"
	hud_label.text = "\n".join([
		"Bloodot — Blood-lang GDExtension on Godot %s" % Engine.get_version_info()["string"],
		orbiter.get_summary(),
		"BloodSpring | state=%s | vel=(%.1f, %.1f) | KE=%.1f" % [settled_str, vel.x, vel.y, ke],
		"Last Blood Signal: %s" % last_lap_event,
		"Controls: [LMB] Set Spring Target  |  [RMB] Impulse  |  [Space] Boost  |  [B] Reverse  |  [R] Reset",
	])
