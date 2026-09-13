extends SceneTree
## Offline real 3D character preview, driven by sampled source walk bones.

const DIRECTIONS := {"front": 0.0, "front_right": 45.0, "right": 90.0}
var options: Dictionary = {}
var source_skeleton: Skeleton3D
var animation_player: AnimationPlayer
var body: Node3D
var head: Node3D
var motion: RefCounted
var viewport: SubViewport
var avatar: Node3D
var metadata: Dictionary

func _initialize() -> void:
	call_deferred("_run")

func _fail(message: String) -> void:
	push_error(message)
	quit(2)

func _find_source(node: Node) -> void:
	if node is Skeleton3D:
		source_skeleton = node
	if node is AnimationPlayer:
		animation_player = node
	for child in node.get_children():
		_find_source(child)

func _write_json(path: String, value: Dictionary) -> void:
	var file := FileAccess.open(path, FileAccess.WRITE)
	assert(file != null, "Cannot write " + path)
	file.store_string(JSON.stringify(value, "  "))

func _straight_alpha(image: Image) -> Image:
	image.convert(Image.FORMAT_RGBA8)
	var data := image.get_data()
	for offset in range(3, data.size(), 4):
		var alpha := int(data[offset])
		if alpha > 0 and alpha < 255:
			for channel in range(offset - 3, offset):
				data[channel] = mini(255, int(round(float(data[channel]) * 255.0 / float(alpha))))
	return Image.create_from_data(image.get_width(), image.get_height(), false, Image.FORMAT_RGBA8, data)

func _point_record(points: Dictionary) -> Dictionary:
	var result: Dictionary = {}
	for key in points:
		var value: Variant = points[key]
		if value is Vector3:
			result[key] = [value.x, value.y, value.z]
		elif value is float or value is int or value is String:
			result[key] = value
	return result

func _set_owner_recursive(node: Node, owner_node: Node) -> void:
	for child in node.get_children():
		child.owner = owner_node
		_set_owner_recursive(child, owner_node)

func _save_static_scene(out_path: String) -> void:
	# Native duplicate without scripts is a standalone static mesh inspection scene.
	var snapshot := avatar.duplicate(0)
	snapshot.name = "CreamKnitAppearancePrototype"
	snapshot.rotation = Vector3.ZERO
	_set_owner_recursive(snapshot, snapshot)
	var scene := PackedScene.new()
	assert(scene.pack(snapshot) == OK)
	assert(ResourceSaver.save(scene, out_path.path_join("cream_knit_static.tscn")) == OK)
	snapshot.free()

func _sample(clip_name: String, sample_time: float, phase: float) -> Dictionary:
	animation_player.play(clip_name)
	animation_player.seek(sample_time, true, true)
	animation_player.pause()
	source_skeleton.force_update_all_bone_transforms()
	var points: Dictionary = motion.sample(source_skeleton, phase)
	body.update_pose(points, phase)
	head.position = points["head_center"]
	head.rotation = Vector3(0.0, float(points.get("head_yaw", 0.0)), 0.0)
	return points

func _capture(out_path: String, filename: String, clip: String, direction: String, index: int, sample_time: float, points: Dictionary) -> void:
	await process_frame
	RenderingServer.force_draw(false)
	var image := viewport.get_texture().get_image()
	assert(image != null and not image.is_empty(), "Real GPU rendering is required.")
	image = _straight_alpha(image)
	var file_path := out_path.path_join(filename)
	assert(image.save_png(file_path) == OK)
	metadata["image_frames"].append({"filename": filename, "animation": clip, "direction": direction,
		"sample_index": index, "time_seconds": sample_time, "points": _point_record(points),
		"png_sha256": FileAccess.get_sha256(file_path)})
	print("FRAME ", filename)

func _run() -> void:
	root.mode = Window.MODE_MINIMIZED
	var args := OS.get_cmdline_user_args()
	for i in range(0, args.size(), 2):
		if i + 1 >= args.size():
			_fail("Expected option and value")
			return
		options[args[i].trim_prefix("--")] = args[i + 1]
	if not options.has("model") or not options.has("out"):
		_fail("--model and --out are required")
		return
	var out_path: String = options["out"]
	assert(DirAccess.make_dir_recursive_absolute(out_path) == OK)
	var width := int(options.get("width", "768"))
	var height := int(options.get("height", "1152"))
	var frames := int(options.get("frames", "24"))
	var still_only: bool = options.get("stills-only", "false") == "true"
	viewport = SubViewport.new()
	viewport.size = Vector2i(width, height)
	viewport.transparent_bg = true
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	viewport.msaa_3d = Viewport.MSAA_4X
	root.add_child(viewport)
	var world := Node3D.new()
	viewport.add_child(world)
	var document := GLTFDocument.new()
	var state := GLTFState.new()
	assert(document.append_from_file(options["model"], state) == OK)
	var source := document.generate_scene(state)
	world.add_child(source)
	_find_source(source)
	assert(source_skeleton != null and animation_player != null)
	source.visible = false
	animation_player.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
	animation_player.pause()
	var head_script: Script = load("res://cream_head.gd")
	var body_script: Script = load("res://cream_body.gd")
	var motion_script: Script = load("res://cream_motion.gd")
	assert(head_script != null and body_script != null and motion_script != null)
	avatar = Node3D.new()
	avatar.name = "CreamKnitPrototype"
	world.add_child(avatar)
	body = body_script.new()
	body.name = "BodyAndKnitDress"
	avatar.add_child(body)
	body.build()
	head = head_script.new()
	head.name = "FaceAndLongHair"
	avatar.add_child(head)
	head.build()
	motion = motion_script.new()
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.keep_aspect = Camera3D.KEEP_HEIGHT
	camera.size = 1.94
	camera.position = Vector3(0.0, camera.size * 0.46, 6.0)
	world.add_child(camera)
	camera.look_at(Vector3(0, camera.position.y, 0), Vector3.UP)
	camera.current = true
	var environment := WorldEnvironment.new()
	var settings := Environment.new()
	settings.background_mode = Environment.BG_CLEAR_COLOR
	settings.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	settings.ambient_light_color = Color("fff5e9")
	settings.ambient_light_energy = 0.75
	settings.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	environment.environment = settings
	world.add_child(environment)
	var key := DirectionalLight3D.new()
	key.rotation_degrees = Vector3(-25, -25, 0)
	key.light_color = Color("fff6ec")
	key.light_energy = 0.65
	world.add_child(key)
	var fill := DirectionalLight3D.new()
	fill.rotation_degrees = Vector3(-15, 145, 0)
	fill.light_color = Color("ebeeff")
	fill.light_energy = 0.3
	world.add_child(fill)
	var duration := animation_player.get_animation("Walk_Loop").length
	metadata = {"schema_version": 1, "status": "appearance_prototype_not_runtime_approved",
		"engine": Engine.get_version_info(), "source_model_sha256": FileAccess.get_sha256(options["model"]),
		"source_animation": "Walk_Loop", "static_pose": "NeutralStand: new relaxed arm pose with source-rest leg joints",
		"cycle_seconds": duration, "frames_per_direction": frames,
		"canvas": [width, height], "camera_ortho_size": camera.size,
		"alpha_encoding": "straight RGBA8", "per_frame_recenter": false,
		"geometry": "New procedural three-dimensional face, hair, dress and body; sampled source skeleton motion",
		"renderer_sources": {}, "image_frames": []}
	for script_name in ["render_character.gd", "cream_head.gd", "cream_body.gd", "cream_motion.gd"]:
		metadata["renderer_sources"][script_name] = FileAccess.get_sha256("res://" + script_name)
	await process_frame
	var idle_points: Dictionary = motion.neutral_stand(source_skeleton)
	body.update_pose(idle_points, 0.0)
	head.position = idle_points["head_center"]
	head.rotation = Vector3.ZERO
	await process_frame
	_save_static_scene(out_path)
	for direction in DIRECTIONS:
		avatar.rotation.y = deg_to_rad(DIRECTIONS[direction])
		await _capture(out_path, "idle_%s.png" % direction, "NeutralStand", direction, 0, 0.0, idle_points)
	if not still_only:
		for direction in ["front", "right"]:
			avatar.rotation.y = deg_to_rad(DIRECTIONS[direction])
			for index in range(frames):
				var phase := float(index) / float(frames)
				var sample_time := duration * phase
				var points := _sample("Walk_Loop", sample_time, phase)
				await _capture(out_path, "walk_%s_%02d.png" % [direction, index + 1], "Walk_Loop", direction, index, sample_time, points)
	_write_json(out_path.path_join("render_manifest.json"), metadata)
	print("CHARACTER_RENDER_COMPLETE ", metadata["image_frames"].size())
	quit(0)
