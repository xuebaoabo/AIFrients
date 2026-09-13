extends Node3D
## Procedural, fully three-dimensional cream-knit character head study.
## Metres; origin is head centre, +Y is up, +Z is the face direction.
## build() can be called again. No source illustration is used as a billboard.

var _skin: StandardMaterial3D
var _hair: StandardMaterial3D
var _dark: StandardMaterial3D
var _white: StandardMaterial3D
var _built := false


func build() -> void:
	if _built:
		for child in get_children():
			remove_child(child)
			child.queue_free()
	_built = true
	_skin = _material(Color("f4cbb5"), false)
	_hair = _material(Color.WHITE, false, true)
	_dark = _material(Color("38271f"), true)
	_white = _material(Color("fff8ed"), true)
	_build_face()
	_build_ears()
	_build_eye(-1.0)
	_build_eye(1.0)
	_build_mouth()
	_build_hair()


func _material(color: Color, unlit: bool = false, vertex_colors: bool = false) -> StandardMaterial3D:
	var material := StandardMaterial3D.new()
	material.albedo_color = color
	material.roughness = 0.88
	material.metallic_specular = 0.12
	material.cull_mode = BaseMaterial3D.CULL_DISABLED
	material.vertex_color_use_as_albedo = vertex_colors
	if unlit:
		material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	else:
		material.diffuse_mode = BaseMaterial3D.DIFFUSE_LAMBERT_WRAP
	return material


func _mesh_node(label: String, vertices: PackedVector3Array, normals: PackedVector3Array,
		indices: PackedInt32Array, material: Material, colors: PackedColorArray = PackedColorArray()) -> MeshInstance3D:
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_INDEX] = indices
	if not colors.is_empty():
		arrays[Mesh.ARRAY_COLOR] = colors
	var geometry := ArrayMesh.new()
	geometry.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var instance := MeshInstance3D.new()
	instance.name = label
	instance.mesh = geometry
	instance.material_override = material
	add_child(instance)
	return instance


func _head_width(y: float) -> float:
	# Mature face proportions: broad temples, soft cheeks, narrow rounded chin.
	var ring := sqrt(maxf(0.0, 1.0 - pow(y / 0.151, 2.0)))
	var jaw := smoothstep(0.018, 0.148, -y)
	return ring * 0.1275 * (1.0 - jaw * 0.135)


func _surface_z(x: float, y: float) -> float:
	var ring := sqrt(maxf(0.0001, 1.0 - pow(clampf(y / 0.151, -0.999, 0.999), 2.0)))
	var width := maxf(_head_width(y), 0.0001)
	var frontal := pow(maxf(0.0, 1.0 - pow(clampf(x / width, -1.0, 1.0), 2.0)), 0.24)
	var z := 0.114 * ring * frontal
	# The bridge, nose tip and cheeks belong to the same smooth face surface.
	z += 0.0125 * exp(-pow(x / 0.013, 2.0) - pow((y + 0.036) / 0.019, 2.0))
	z += 0.0030 * exp(-pow(x / 0.011, 2.0) - pow((y + 0.008) / 0.040, 2.0))
	z += 0.0020 * exp(-pow((absf(x) - 0.073) / 0.030, 2.0) - pow((y + 0.038) / 0.027, 2.0))
	return z


func _face_normal(x: float, y: float) -> Vector3:
	var e := 0.00025
	var dx := (_surface_z(x + e, y) - _surface_z(x - e, y)) / (2.0 * e)
	var dy := (_surface_z(x, y + e) - _surface_z(x, y - e)) / (2.0 * e)
	return Vector3(-dx, -dy, 1.0).normalized()


func _build_face() -> void:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	var rings := 72
	var sectors := 112
	for row in range(rings + 1):
		var phi := PI * clampf(float(row) / rings, 0.0001, 0.9999)
		var y := 0.151 * cos(phi)
		var width := _head_width(y)
		for col in range(sectors + 1):
			var theta := TAU * float(col) / sectors
			var x := width * sin(theta)
			var front := cos(theta) >= 0.0
			var z: float
			var normal: Vector3
			if front:
				z = _surface_z(x, y)
				normal = _face_normal(x, y)
			else:
				z = 0.120 * sin(phi) * cos(theta)
				normal = Vector3(x / 0.1275, y / 0.151, z / 0.116).normalized()
			vertices.append(Vector3(x, y, z))
			normals.append(normal)
			var blush := 0.0
			if front:
				blush = 0.22 * exp(-pow((absf(x) - 0.077) / 0.024, 2.0) - pow((y + 0.038) / 0.013, 2.0))
			colors.append(Color("f8d5be").lerp(Color("e89588"), blush))
	for row in range(rings):
		for col in range(sectors):
			var a := row * (sectors + 1) + col
			indices.append_array(PackedInt32Array([a, a + 1, a + sectors + 1, a + 1, a + sectors + 2, a + sectors + 1]))
	_mesh_node("ContinuousFace", vertices, normals, indices, _material(Color.WHITE, false, true), colors)


func _ellipsoid(label: String, center: Vector3, size: Vector3, material: Material) -> MeshInstance3D:
	var instance := MeshInstance3D.new()
	instance.name = label
	var sphere := SphereMesh.new()
	sphere.radius = 1.0
	sphere.height = 2.0
	sphere.radial_segments = 36
	sphere.rings = 20
	instance.mesh = sphere
	instance.scale = size
	instance.position = center
	instance.material_override = material
	add_child(instance)
	return instance


func _build_ears() -> void:
	for sign_value in [-1.0, 1.0]:
		_ellipsoid("Ear", Vector3(sign_value * 0.122, -0.027, -0.005), Vector3(0.015, 0.030, 0.019), _skin)
		_ellipsoid("EarFold", Vector3(sign_value * 0.129, -0.028, 0.006), Vector3(0.007, 0.020, 0.010), _material(Color("e7b199")))


func _eye_outline(sign_value: float, t: float, upper: bool) -> Vector2:
	var x := sign_value * (0.0155 + t * 0.080)
	var baseline := -0.006 + t * 0.004
	var height := pow(maxf(0.0, sin(PI * t)), 0.78)
	return Vector2(x, baseline + height * (0.022 if upper else -0.0155))


func _eye_surface_z(x: float, y: float, sign_value: float) -> float:
	var u := (x * sign_value - 0.0555) / 0.041
	var v := (y + 0.004) / 0.025
	return _surface_z(x, y) + 0.0018 + 0.0040 * maxf(0.0, 1.0 - u * u - v * v)


func _eye_patch(sign_value: float) -> void:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var indices := PackedInt32Array()
	var segments := 48
	var rows := 10
	for row in range(rows + 1):
		var f := float(row) / rows
		for col in range(segments + 1):
			var t := float(col) / segments
			var p := _eye_outline(sign_value, t, false).lerp(_eye_outline(sign_value, t, true), f)
			vertices.append(Vector3(p.x, p.y, _eye_surface_z(p.x, p.y, sign_value)))
			normals.append(_face_normal(p.x, p.y))
	for row in range(rows):
		for col in range(segments):
			var a := row * (segments + 1) + col
			indices.append_array(PackedInt32Array([a, a + segments + 1, a + 1, a + 1, a + segments + 1, a + segments + 2]))
	_mesh_node("AlmondEyeWhite", vertices, normals, indices, _white)


func _iris_patch(sign_value: float) -> void:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	var center := Vector2(sign_value * 0.0555, -0.0005)
	var rings := 14
	var segments := 64
	for row in range(rings + 1):
		var r := maxf(0.0001, float(row) / rings)
		for col in range(segments + 1):
			var angle := TAU * float(col) / segments
			var p := center + Vector2(cos(angle) * 0.0165, sin(angle) * 0.0220) * r
			var lid_t := clampf((p.x * sign_value - 0.0155) / 0.080, 0.0, 1.0)
			p.y = clampf(p.y, _eye_outline(sign_value, lid_t, false).y + 0.0003,
				_eye_outline(sign_value, lid_t, true).y - 0.0003)
			var z := _eye_surface_z(p.x, p.y, sign_value) + 0.0007
			vertices.append(Vector3(p.x, p.y, z))
			normals.append(_face_normal(p.x, p.y))
			var color := Color("63402c")
			if r < 0.46:
				color = Color("1c1716")
			elif r > 0.86:
				color = Color("2d211b").lerp(Color("593d2c"), (1.0 - r) / 0.14)
			else:
				var lit := clampf((-sin(angle) + 1.0) * 0.5, 0.0, 1.0)
				color = Color("493025").lerp(Color("ac7c50"), lit * 0.72)
				color *= 0.96 + 0.04 * sin(angle * 23.0 + r * 3.0)
			colors.append(color)
	for row in range(rings):
		for col in range(segments):
			var a := row * (segments + 1) + col
			indices.append_array(PackedInt32Array([a, a + 1, a + segments + 1, a + 1, a + segments + 2, a + segments + 1]))
	_mesh_node("WarmBrownIris", vertices, normals, indices, _material(Color.WHITE, true, true), colors)
	var highlight := Vector2(center.x - 0.0050, center.y + 0.0070)
	_ellipsoid("EyeCatchlight", Vector3(highlight.x, highlight.y, _eye_surface_z(highlight.x, highlight.y, sign_value) + 0.0014), Vector3(0.0038, 0.0044, 0.0006), _white)
	var pin := Vector2(center.x + 0.0060, center.y - 0.009)
	_ellipsoid("EyeLowerGlint", Vector3(pin.x, pin.y, _eye_surface_z(pin.x, pin.y, sign_value) + 0.0014), Vector3(0.0013, 0.0015, 0.0005), _white)


func _tube(label: String, points: PackedVector3Array, radii: PackedFloat32Array, material: Material) -> void:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var indices := PackedInt32Array()
	var sides := 8
	for row in range(points.size()):
		var tangent: Vector3
		if row == 0:
			tangent = (points[1] - points[0]).normalized()
		elif row == points.size() - 1:
			tangent = (points[row] - points[row - 1]).normalized()
		else:
			tangent = (points[row + 1] - points[row - 1]).normalized()
		var axis := tangent.cross(Vector3.FORWARD).normalized()
		if axis.length_squared() < 0.01:
			axis = Vector3.RIGHT
		var other := tangent.cross(axis).normalized()
		for col in range(sides + 1):
			var angle := TAU * float(col) / sides
			var normal := axis * cos(angle) + other * sin(angle)
			vertices.append(points[row] + normal * radii[row])
			normals.append(normal)
	for row in range(points.size() - 1):
		for col in range(sides):
			var a := row * (sides + 1) + col
			indices.append_array(PackedInt32Array([a, a + sides + 1, a + 1, a + 1, a + sides + 1, a + sides + 2]))
	_mesh_node(label, vertices, normals, indices, material)


func _build_eye(sign_value: float) -> void:
	_eye_patch(sign_value)
	_iris_patch(sign_value)
	for upper in [true, false]:
		var points := PackedVector3Array()
		var radii := PackedFloat32Array()
		for i in range(33):
			var t := float(i) / 32.0
			var p := _eye_outline(sign_value, t, upper)
			points.append(Vector3(p.x, p.y, _eye_surface_z(p.x, p.y, sign_value) + 0.0011))
			radii.append((0.00080 + 0.00205 * pow(sin(PI * t), 0.65)) if upper else (0.0003 + 0.00030 * sin(PI * t)))
		_tube("UpperLash" if upper else "LowerLid", points, radii, _dark if upper else _material(Color("a67562"), true))
	# Two modest tapered outer eyelashes, without a heavy mascara fan.
	for lash in range(2):
		var p := _eye_outline(sign_value, 0.83 + lash * 0.085, true)
		var points := PackedVector3Array()
		var radii := PackedFloat32Array()
		for i in range(7):
			var t := float(i) / 6.0
			var q := p + Vector2(sign_value * 0.0080 * t, 0.0038 * t)
			points.append(Vector3(q.x, q.y, _surface_z(q.x, q.y) + 0.003))
			radii.append(lerpf(0.0014, 0.00008, t))
		_tube("OuterEyelash", points, radii, _dark)
	var brow_points := PackedVector3Array()
	var brow_radii := PackedFloat32Array()
	for i in range(25):
		var t := float(i) / 24.0
		var x := sign_value * (0.028 + 0.058 * t)
		var y := 0.033 + sin(PI * t) * 0.006 - t * 0.002
		brow_points.append(Vector3(x, y, _surface_z(x, y) + 0.0010))
		brow_radii.append(0.0004 + sin(PI * t) * 0.0011)
	_tube("SoftEyebrow", brow_points, brow_radii, _material(Color("624638"), true))


func _build_mouth() -> void:
	var points := PackedVector3Array()
	var radii := PackedFloat32Array()
	for i in range(33):
		var t := float(i) / 32.0
		var x := lerpf(-0.0195, 0.0195, t)
		var y := -0.086 + 0.0060 * pow(2.0 * t - 1.0, 2.0)
		points.append(Vector3(x, y, _surface_z(x, y) + 0.0009))
		radii.append(0.00035 + 0.00050 * sin(PI * t))
	_tube("GentleSmile", points, radii, _material(Color("a96e5e"), true))
	var lip_points := PackedVector3Array()
	var lip_radii := PackedFloat32Array()
	for i in range(17):
		var t := float(i) / 16.0
		var x := lerpf(-0.010, 0.010, t)
		var y := -0.0905 + 0.0017 * pow(2.0 * t - 1.0, 2.0)
		lip_points.append(Vector3(x, y, _surface_z(x, y) + 0.001))
		lip_radii.append(0.0002 + 0.0007 * sin(PI * t))
	_tube("LowerLipGlow", lip_points, lip_radii, _material(Color("e5ad99"), true))


func _hair_color(t: float, across: float, variant: float) -> Color:
	var base := Color("513b30").lerp(Color("755442"), variant)
	var ridge := exp(-pow((across + 0.25) / 0.16, 2.0)) * 0.18
	var fine := sin(across * 32.0 + sin(t * 7.0) * 0.25) * 0.021
	var crown_glow := exp(-pow((t - 0.20) / 0.12, 2.0)) * 0.09
	var edge := pow(absf(across), 3.0) * 0.17
	return base * (1.0 + ridge + fine + crown_glow - edge)


func _build_hair_cap() -> void:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	var rings := 40
	var sectors := 96
	for row in range(rings + 1):
		var t := maxf(0.0001, float(row) / rings)
		for col in range(sectors + 1):
			var theta := TAU * float(col) / sectors
			var frontness := (cos(theta) + 1.0) * 0.5
			var end_phi := lerpf(2.40, 1.02, pow(frontness, 2.5))
			var phi := t * end_phi
			var groove := 1.0 + 0.005 * cos(theta * 35.0 + phi * 1.5)
			var p := Vector3(0.138 * sin(phi) * sin(theta), 0.165 * cos(phi), 0.132 * sin(phi) * cos(theta) - 0.007) * groove
			vertices.append(p)
			normals.append(Vector3(p.x / 0.138, p.y / 0.165, (p.z + 0.007) / 0.132).normalized())
			colors.append(Color("533c30") * (1.0 + 0.08 * sin(theta * 19.0) + 0.07 * exp(-pow((phi - 0.6) / 0.16, 2.0))))
	for row in range(rings):
		for col in range(sectors):
			var a := row * (sectors + 1) + col
			indices.append_array(PackedInt32Array([a, a + 1, a + sectors + 1, a + 1, a + sectors + 2, a + sectors + 1]))
	_mesh_node("PartedHairCrown", vertices, normals, indices, _hair, colors)


func _build_hair_volume() -> void:
	# A continuous curved inner mass supports the individual surface locks.
	# It wraps behind the skull and shoulders; its lens thickness remains visible
	# from a strict side view, unlike stacked flat hair cards.
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	var rows := 60
	var columns := 72
	for face in range(2):
		for row in range(rows + 1):
			var t := float(row) / rows
			var drape_t := clampf((t - 0.16) / 0.84, 0.0, 1.0)
			var cap_phi := lerpf(0.015, acos(0.073 / 0.165), clampf(t / 0.16, 0.0, 1.0))
			var is_crown := t < 0.16
			var radius_x := 0.1238 + sin(PI * drape_t) * 0.060 - 0.004 * drape_t
			var radius_z := 0.1184 - 0.0724 * smoothstep(0.0, 0.48, drape_t)
			var center_z := -0.007 - 0.101 * smoothstep(0.03, 0.43, drape_t)
			var base_y := 0.073 - drape_t * 0.775
			if is_crown:
				radius_x = 0.138 * sin(cap_phi)
				radius_z = 0.132 * sin(cap_phi)
				base_y = 0.165 * cos(cap_phi)
			for col in range(columns + 1):
				var theta := lerpf(0.84, TAU - 0.84, float(col) / columns)
				var wave := sin(drape_t * PI * 3.2 + theta * 1.7) * 0.006 * sin(PI * drape_t)
				var y := base_y + pow(drape_t, 7.0) * (0.018 * cos(theta * 6.0) + 0.009 * sin(theta * 11.0))
				var normal := Vector3(sin(theta) * 0.6, 0.0, cos(theta)).normalized()
				if is_crown:
					normal = Vector3(sin(theta) * sin(cap_phi), cos(cap_phi), cos(theta) * sin(cap_phi)).normalized()
				var p := Vector3(sin(theta) * radius_x + wave, y, center_z + cos(theta) * radius_z)
				var thickness := 0.008 * (0.65 + 0.35 * sin(PI * drape_t))
				if is_crown:
					thickness *= sin(cap_phi)
				p += normal * (thickness if face == 0 else -thickness)
				vertices.append(p)
				normals.append(normal if face == 0 else -normal)
				colors.append(Color("533c30").lerp(Color("4c382d"), smoothstep(0.09, 0.33, t)) * (0.97 + 0.045 * sin(theta * 19.0 + t * 2.0)))
	var plane_size := (rows + 1) * (columns + 1)
	for face in range(2):
		for row in range(rows):
			for col in range(columns):
				var a := face * plane_size + row * (columns + 1) + col
				indices.append_array(PackedInt32Array([a, a + 1, a + columns + 1, a + 1, a + columns + 2, a + columns + 1]))
	for row in range(rows):
		for col: int in [0, columns]:
			var a := row * (columns + 1) + col
			var b := (row + 1) * (columns + 1) + col
			indices.append_array(PackedInt32Array([a, b, a + plane_size, b, b + plane_size, a + plane_size]))
	for col in range(columns):
		var a := rows * (columns + 1) + col
		indices.append_array(PackedInt32Array([a, a + 1, a + plane_size, a + 1, a + plane_size + 1, a + plane_size]))
	_mesh_node("ContinuousLongHairVolume", vertices, normals, indices, _hair, colors)


func _sample_curve(controls: Array[Vector3], t: float) -> Vector3:
	var f := clampf(t, 0.0, 0.99999) * float(controls.size() - 1)
	var segment := int(floor(f))
	var local_t := f - segment
	var a := controls[maxi(0, segment - 1)]
	var b := controls[segment]
	var c := controls[mini(controls.size() - 1, segment + 1)]
	var d := controls[mini(controls.size() - 1, segment + 2)]
	return b.cubic_interpolate(c, a, d, local_t)


func _lock(label: String, controls: Array[Vector3], half_width: float,
		outward: Vector3, variant: float, fullness: float = 1.0) -> void:
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	var steps := 48
	var slices := 12
	# Each lock has a convex front and a thin back: tapered solid curved ribbons.
	for face in range(2):
		for row in range(steps + 1):
			var t := float(row) / steps
			var center := _sample_curve(controls, t)
			var tangent := (_sample_curve(controls, minf(1.0, t + 0.002)) - _sample_curve(controls, maxf(0.0, t - 0.002))).normalized()
			var across_axis := tangent.cross(outward).normalized()
			var face_normal := across_axis.cross(tangent).normalized()
			var taper := pow(maxf(0.001, 1.0 - t), 0.42) * (0.42 + 0.90 * sin(PI * t * 0.78))
			var width := half_width * taper
			for col in range(slices + 1):
				var s := float(col) / slices * 2.0 - 1.0
				var dome := sqrt(maxf(0.0, 1.0 - s * s))
				var thickness := width * 0.43 * fullness * dome + 0.0004
				var offset := thickness if face == 0 else -thickness * 0.68
				vertices.append(center + across_axis * s * width + face_normal * offset)
				normals.append((face_normal * (dome if face == 0 else -dome) + across_axis * s * 0.65).normalized())
				colors.append(_hair_color(t, s, variant) * (1.0 if face == 0 else 0.90))
	var plane_size := (steps + 1) * (slices + 1)
	for face in range(2):
		for row in range(steps):
			for col in range(slices):
				var a := face * plane_size + row * (slices + 1) + col
				indices.append_array(PackedInt32Array([a, a + 1, a + slices + 1, a + 1, a + slices + 2, a + slices + 1]))
	# Join both long edges so side and rear views never reveal paper-thin cards.
	for row in range(steps):
		for col in [0, slices]:
			var a: int = row * (slices + 1) + col
			var b: int = (row + 1) * (slices + 1) + col
			indices.append_array(PackedInt32Array([a, b, a + plane_size, b, b + plane_size, a + plane_size]))
	_mesh_node(label, vertices, normals, indices, _hair, colors)


func _build_hair() -> void:
	_build_hair_cap()
	_build_hair_volume()
	# Rear layers fan gently around the shoulders, then separate into soft waves.
	for layer in range(2):
		var count := 15 if layer == 0 else 12
		for i in range(count):
			var angle := lerpf(0.96, TAU - 0.96, float(i) / float(count - 1))
			var radial := Vector3(sin(angle), 0.0, cos(angle))
			var side := sin(angle)
			var phase := float(i) * 1.7 + layer * 2.3
			var length := 0.68 + 0.08 * (0.5 + 0.5 * sin(phase)) - layer * 0.055
			var outside := 0.009 * layer
			var controls: Array[Vector3] = [
				Vector3(side * (0.083 + outside), 0.120 - layer * 0.025, cos(angle) * 0.095 - 0.008),
				Vector3(side * (0.141 + outside), 0.020, cos(angle) * 0.112 - 0.020 - outside),
				Vector3(side * (0.161 + outside), -0.145, cos(angle) * 0.078 - 0.073 - outside),
				Vector3(side * (0.184 + outside) + sin(phase) * 0.011, -0.310, cos(angle) * 0.060 - 0.113 - outside),
				Vector3(side * (0.173 + outside) - sin(phase) * 0.012, -0.475, cos(angle) * 0.053 - 0.115 - outside),
				Vector3(side * (0.164 + outside) + sin(phase) * 0.014, -0.600, cos(angle) * 0.050 - 0.111 - outside),
				Vector3(side * (0.130 + outside), -length, cos(angle) * 0.046 - 0.105 - outside)
			]
			_lock("RearWave_%d_%02d" % [layer, i], controls, 0.027 if layer == 0 else 0.022, Vector3(radial.x * 0.65, 0.0, radial.z).normalized(), 0.12 + float((i * 7) % 9) / 18.0)
	# Side locks frame the cheek and collar without hiding both eyes.
	for sign_value in [-1.0, 1.0]:
		for strand in range(3):
			var offset := float(strand) * 0.013
			var controls: Array[Vector3] = [
				Vector3(sign_value * (0.060 + offset), 0.141, 0.047),
				Vector3(sign_value * (0.115 + offset * 0.5), 0.055, 0.085 - offset * 0.5),
				Vector3(sign_value * (0.114 + offset), -0.077, 0.079 - offset * 0.3),
				Vector3(sign_value * (0.111 + offset), -0.155, 0.106 - offset * 0.3),
				Vector3(sign_value * (0.111 + offset), -0.205, 0.135 - offset * 0.3),
				Vector3(sign_value * (0.126 + offset), -0.325, 0.140 - offset * 0.3),
				Vector3(sign_value * (0.112 + offset), -0.400 - offset, 0.133 - offset * 0.3),
				Vector3(sign_value * (0.084 + offset), -0.423 - offset, 0.130 - offset * 0.3)
			]
			_lock("CheekFrame_%d_%d" % [int(sign_value), strand], controls, 0.020 + strand * 0.002, Vector3(sign_value * 0.5, 0.0, 1.0).normalized(), 0.25 + strand * 0.11)
	# A softly asymmetric parted fringe, broken into tapered overlapping locks.
	var bang_controls: Array = [
		[Vector3(-0.006, 0.161, 0.019), Vector3(-0.047, 0.139, 0.082), Vector3(-0.076, 0.088, 0.113), Vector3(-0.091, 0.032, 0.105)],
		[Vector3(-0.003, 0.162, 0.026), Vector3(-0.025, 0.137, 0.099), Vector3(-0.032, 0.080, 0.128), Vector3(-0.012, 0.035, 0.124)],
		[Vector3(0.007, 0.162, 0.022), Vector3(0.009, 0.130, 0.108), Vector3(0.018, 0.073, 0.132), Vector3(0.037, 0.040, 0.120)],
		[Vector3(0.011, 0.159, 0.021), Vector3(0.051, 0.137, 0.087), Vector3(0.075, 0.085, 0.117), Vector3(0.089, 0.029, 0.107)]
	]
	for i in range(bang_controls.size()):
		var controls: Array[Vector3] = []
		for p in bang_controls[i]:
			controls.append(p)
		_lock("PartedFringe_%d" % i, controls, 0.020 if i == 1 or i == 2 else 0.023, Vector3(0.0, 0.3, 1.0).normalized(), 0.22 + i * 0.08, 0.65)
