extends SceneTree
## Real GLB animation sampling. No pose generation or per-frame recentering.

const DIRECTIONS := {
    "front": 0.0, "front_right": 45.0, "right": 90.0,
    "back_right": 135.0, "back": 180.0, "back_left": 225.0,
    "left": 270.0, "front_left": 315.0
}
var options: Dictionary = {}
var skeletons: Array[Skeleton3D] = []
var players: Array[AnimationPlayer] = []
var meshes: Array[MeshInstance3D] = []

func _initialize() -> void:
    call_deferred("_run")

func _fail(message: String) -> void:
    push_error(message)
    quit(2)

func _parse() -> bool:
    var args := OS.get_cmdline_user_args()
    var i := 0
    while i < args.size():
        var key := args[i].trim_prefix("--")
        if key in ["probe", "inspect", "fullsize"]:
            options[key] = true
            i += 1
        elif not args[i].begins_with("--") or i + 1 >= args.size():
            _fail("Expected --option value; got " + args[i])
            return false
        else:
            options[key] = args[i + 1]
            i += 2
    for required in ["model", "out"]:
        if not options.has(required):
            _fail("Missing --" + required)
            return false
    return true

func _collect(node: Node) -> void:
    if node is Skeleton3D:
        skeletons.append(node)
    if node is AnimationPlayer:
        players.append(node)
    if node is MeshInstance3D and node.mesh != null:
        meshes.append(node)
    for child in node.get_children():
        _collect(child)

func _vector(value: Vector3) -> Array:
    return [value.x, value.y, value.z]

func _bone_records() -> Array:
    var records: Array = []
    for skeleton in skeletons:
        skeleton.force_update_all_bone_transforms()
        for index in range(skeleton.get_bone_count()):
            var name := skeleton.get_bone_name(index)
            var lower := name.to_lower()
            if "foot" in lower or "toe" in lower or "ball" in lower or "ankle" in lower or "hip" in lower or "pelvis" in lower or "root" in lower:
                var pose := skeleton.get_bone_global_pose(index)
                records.append({"skeleton": str(skeleton.get_path()), "bone": name,
                    "index": index, "parent": skeleton.get_bone_parent(index),
                    "world_position": _vector(skeleton.to_global(pose.origin))})
    return records

func _write_json(path: String, data: Dictionary) -> void:
    var file := FileAccess.open(path, FileAccess.WRITE)
    if file == null:
        _fail("Cannot write metadata: " + path)
        return
    file.store_string(JSON.stringify(data, "  "))

func _straight_alpha(image: Image) -> Image:
    # Compatibility SubViewport readback is premultiplied (verified with MSAA
    # edge pixels). PNG consumers expect straight RGB and will premultiply again.
    image.convert(Image.FORMAT_RGBA8)
    var pixels := image.get_data()
    for offset in range(3, pixels.size(), 4):
        var alpha := int(pixels[offset])
        if alpha > 0 and alpha < 255:
            for channel in range(offset - 3, offset):
                pixels[channel] = mini(255, int(round(float(pixels[channel]) * 255.0 / float(alpha))))
    return Image.create_from_data(image.get_width(), image.get_height(), false, Image.FORMAT_RGBA8, pixels)

func _run() -> void:
    root.mode = Window.MODE_MINIMIZED
    if not _parse():
        return
    var model_path: String = options["model"]
    var out_path: String = options["out"]
    if not FileAccess.file_exists(model_path):
        _fail("Model not found: " + model_path)
        return
    if DirAccess.make_dir_recursive_absolute(out_path) != OK:
        _fail("Cannot create output directory: " + out_path)
        return
    var width := int(options.get("width", "512"))
    var height := int(options.get("height", "768"))
    if options.get("fullsize", false):
        width = 1024
        height = 1536
    var count := int(options.get("frames", "24"))
    if width < 16 or height < 16 or count < 1 or count > 1000:
        _fail("Invalid dimensions or frame count")
        return
    var viewport := SubViewport.new()
    viewport.size = Vector2i(width, height)
    viewport.transparent_bg = true
    viewport.own_world_3d = true
    viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
    viewport.msaa_3d = Viewport.MSAA_4X
    root.add_child(viewport)
    var world := Node3D.new()
    viewport.add_child(world)
    var turntable := Node3D.new()
    turntable.name = "Facing"
    world.add_child(turntable)
    var normalizer := Node3D.new()
    normalizer.name = "FixedCalibration"
    turntable.add_child(normalizer)

    var document := GLTFDocument.new()
    var state := GLTFState.new()
    var import_error := document.append_from_file(model_path, state)
    if import_error != OK:
        _fail("GLB import failed: " + str(import_error))
        return
    var model := document.generate_scene(state)
    if model == null:
        _fail("GLB produced no scene")
        return
    normalizer.add_child(model)
    _collect(model)
    var clips: Array = []
    var selected_player: AnimationPlayer = null
    var requested: String = options.get("animation", "")
    for player in players:
        player.callback_mode_process = AnimationMixer.ANIMATION_CALLBACK_MODE_PROCESS_MANUAL
        player.pause()
        for name in player.get_animation_list():
            var animation := player.get_animation(name)
            clips.append({"player": str(player.get_path()), "name": name, "length_seconds": animation.length,
                "loop_mode": animation.loop_mode, "track_count": animation.get_track_count()})
            if str(name) == requested:
                selected_player = player
    var skeleton_info: Array = []
    for skeleton in skeletons:
        var bones: Array = []
        for index in range(skeleton.get_bone_count()):
            bones.append({"index": index, "name": skeleton.get_bone_name(index), "parent": skeleton.get_bone_parent(index)})
        skeleton_info.append({"path": str(skeleton.get_path()), "bones": bones})
    var metadata := {"schema_version": 1, "model_path": model_path,
        "model_sha256": FileAccess.get_sha256(model_path), "engine": Engine.get_version_info(),
        "display_driver": DisplayServer.get_name(), "rendering_method": RenderingServer.get_current_rendering_method(),
        "clips": clips, "skeletons": skeleton_info, "mesh_count": meshes.size(),
        "source_geometry_modified": false, "per_frame_bbox_alignment": false,
        "root_motion_removed": false, "image_frames": [],
        "alpha_encoding": "straight RGBA8; unpremultiplied from Godot SubViewport readback"}
    if options.get("inspect", false):
        _write_json(out_path.path_join("model_inspection.json"), metadata)
        print("INSPECTION_COMPLETE ", out_path)
        quit(0)
        return
    if selected_player == null:
        _write_json(out_path.path_join("model_inspection.json"), metadata)
        _fail("Animation not found: " + requested + "; see model_inspection.json")
        return
    if meshes.is_empty():
        _fail("GLB contains no visible mesh")
        return
    var clip := selected_player.get_animation(requested)
    var start := float(options.get("start", "0"))
    var duration := float(options.get("duration", str(clip.length - start)))
    if duration <= 0.0 or start < 0.0 or start + duration > clip.length + 0.00001:
        _fail("Invalid --start / --duration for the animation length")
        return
    selected_player.play(requested)
    selected_player.seek(start, true, true)
    selected_player.pause()
    await process_frame
    for skeleton in skeletons:
        skeleton.force_update_all_bone_transforms()

    # Bind-mesh bounds are used ONCE for safe initial framing. No image bounds
    # or bone positions are used to translate/recenter individual frames.
    var bounds := meshes[0].global_transform * meshes[0].get_aabb()
    for mesh in meshes.slice(1):
        bounds = bounds.merge(mesh.global_transform * mesh.get_aabb())
    if bounds.size.y <= 0.000001:
        _fail("Model has no measurable height")
        return
    var figure_height := float(options.get("figure-height", "1.8"))
    var scale_value := figure_height / bounds.size.y
    var floor_y := float(options.get("floor-y", str(bounds.position.y)))
    # Keep the GLB ground origin's X/Z fixed; do not cancel hip sway or strides.
    normalizer.scale = Vector3.ONE * scale_value
    normalizer.position.y = -floor_y * scale_value
    var aspect := float(width) / float(height)
    var horizontal_radius := maxf(absf(bounds.position.x), absf(bounds.end.x))
    horizontal_radius = maxf(horizontal_radius, maxf(absf(bounds.position.z), absf(bounds.end.z)))
    var safe_diameter := horizontal_radius * 2.0 * sqrt(2.0) * scale_value
    var default_size := maxf(figure_height / 0.90, safe_diameter * 1.05 / aspect)
    var ortho_size := float(options.get("ortho-size", str(default_size)))
    var ground_y_ratio := float(options.get("ground-y-ratio", str(1510.0 / 1536.0)))
    var camera_center_y := ortho_size * (ground_y_ratio - 0.5)
    var camera := Camera3D.new()
    camera.projection = Camera3D.PROJECTION_ORTHOGONAL
    camera.keep_aspect = Camera3D.KEEP_HEIGHT
    camera.size = ortho_size
    camera.near = 0.01
    camera.far = 100.0
    camera.position = Vector3(0, camera_center_y, 10)
    world.add_child(camera)
    camera.look_at(Vector3(0, camera_center_y, 0), Vector3.UP)
    camera.current = true
    var environment := WorldEnvironment.new()
    var settings := Environment.new()
    settings.background_mode = Environment.BG_CLEAR_COLOR
    settings.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
    settings.ambient_light_color = Color.WHITE
    settings.ambient_light_energy = 0.75
    settings.tonemap_mode = Environment.TONE_MAPPER_LINEAR
    environment.environment = settings
    world.add_child(environment)
    var key_light := DirectionalLight3D.new()
    key_light.rotation_degrees = Vector3(-30, -30, 0)
    key_light.light_energy = 0.8
    key_light.shadow_enabled = false
    world.add_child(key_light)
    var fill := DirectionalLight3D.new()
    fill.rotation_degrees = Vector3(-15, 150, 0)
    fill.light_energy = 0.35
    fill.shadow_enabled = false
    world.add_child(fill)

    var directions: Array = DIRECTIONS.keys()
    if options.has("directions"):
        directions = str(options["directions"]).split(",")
    for direction in directions:
        if not DIRECTIONS.has(direction):
            _fail("Unknown direction: " + str(direction))
            return
    var offset := float(options.get("front-yaw", "0"))
    metadata.merge({"animation": requested, "clip_length_seconds": clip.length,
        "sampling_start_seconds": start, "sampling_duration_seconds": duration,
        "frames_per_direction": count, "endpoint_frame_repeated": false,
        "width": width, "height": height, "sample_fps": float(count) / duration,
        "calibration": {"source_bind_bounds_origin": _vector(bounds.position), "source_bind_bounds_size": _vector(bounds.size),
            "uniform_scale": scale_value, "source_floor_y": floor_y, "ortho_size": ortho_size,
            "projection": "orthographic", "camera_elevation_degrees": 0.0,
            "pixels_per_world_meter": float(height) / ortho_size,
            "pixels_per_source_meter": float(height) / ortho_size * scale_value,
            "camera_position": _vector(camera.position), "ground_anchor_pixels": [width * 0.5, height * ground_y_ratio],
            "front_yaw_offset_degrees": offset, "canonical_facing": "+Z faces camera; +Y up; +X screen right"},
        "directions_degrees": DIRECTIONS, "probe_only": options.get("probe", false)}, true)
    print("RENDER_BEGIN clip=", requested, " duration=", duration, " count=", count,
          " size=", width, "x", height, " ortho=", ortho_size)
    await process_frame
    for direction in directions:
        turntable.rotation.y = deg_to_rad(float(DIRECTIONS[direction]) + offset)
        for index in range(count):
            var sample_time := start + duration * float(index) / float(count)
            selected_player.seek(sample_time, true, true)
            selected_player.pause()
            await process_frame
            var bone_points := _bone_records()
            RenderingServer.force_draw(false)
            var image := viewport.get_texture().get_image()
            if image == null or image.is_empty():
                _fail("Viewport did not render an image; do not use --headless for PNG rendering")
                return
            image = _straight_alpha(image)
            var filename := "walk_%s_%02d.png" % [direction, index + 1]
            var output_path := out_path.path_join(filename)
            var save_error := image.save_png(output_path)
            if save_error != OK:
                _fail("PNG save failed: " + output_path)
                return
            metadata["image_frames"].append({"filename": filename, "direction": direction,
                "sample_index": index, "time_seconds": sample_time, "bones": bone_points,
                "png_sha256": FileAccess.get_sha256(output_path), "image_format": image.get_format()})
            print("FRAME ", filename, " time=", sample_time)
            if options.get("probe", false):
                break
        if options.get("probe", false):
            break
    _write_json(out_path.path_join("render_manifest.json"), metadata)
    print("RENDER_COMPLETE ", metadata["image_frames"].size(), " PNGs in ", out_path)
    quit(0)
