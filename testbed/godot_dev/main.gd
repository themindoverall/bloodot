extends Node2D
# The scene `testbed/bridge_check` drives. It counts callbacks itself, so the check does not have
# to take the bridge's word for how far the game went.

var physics_calls := 0
var process_calls := 0
var table := {"a": [1, 2.5], 3: Vector2i(4, 5)}

func _ready() -> void:
	print("ready: ", $Ticker.get_class(), ", bridge class: ", ClassDB.class_exists("BloodotBridge"))

func _physics_process(_delta: float) -> void:
	physics_calls += 1

func _process(_delta: float) -> void:
	process_calls += 1

func echo(value: Variant) -> Variant:
	return value

func warn(text: String) -> void:
	push_warning(text)

func say(text: String) -> void:
	print(text)
