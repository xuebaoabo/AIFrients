extends Node3D
## A small, fully three-dimensional costume driven by sampled humanoid joints.
## The animation adapter owns all gait decisions. This module only dresses them.

var skin_color := Color("f4d0bd")
var knit_color := Color("f4e7d5")
var boot_color := Color("eee0cb")

var _parts: Dictionary = {}
var _skin: StandardMaterial3D
var _knit: ShaderMaterial
var _rib: ShaderMaterial
var _boot: StandardMaterial3D
var _sole: StandardMaterial3D
var _bow: StandardMaterial3D
var _built := false

const RADIAL_SEGMENTS := 40
const REST_ANKLE_HEIGHT := 0.1037
const REST_ANKLE_TO_BALL_DROP := 0.0885
const REST_BALL_DISTANCE := 0.149
const KNIT_SHADER := """
shader_type spatial;
render_mode cull_disabled, diffuse_burley, specular_schlick_ggx;
uniform vec4 fabric_color : source_color = vec4(0.95, 0.90, 0.83, 1.0);
uniform bool ribbed = false;
void fragment() {
    // Fine interlocking knit and broad, very shallow cable stitches. The low
    // contrast is intentional: these are fabric fibres, not armour bands.
    vec2 stitch_uv = UV * vec2(112.0, 105.0);
    float stitch = abs(fract(stitch_uv.x + 0.20 * sin(stitch_uv.y * 6.283185)) - 0.5);
    float thread = 1.0 - smoothstep(0.07, 0.19, stitch);
    float cable_u = fract(UV.x * 14.0);
    float cable_line = abs(cable_u - 0.50 - 0.13 * sin(UV.y * 86.0));
    float cable = 1.0 - smoothstep(0.035, 0.09, cable_line);
    float tone = 0.975 + 0.020 * thread + 0.015 * cable;
    if (ribbed) {
        float rib = 0.5 + 0.5 * cos(UV.x * 125.663706);
        tone = 0.965 + 0.035 * rib + 0.008 * thread;
    }
    ALBEDO = fabric_color.rgb * tone;
    ROUGHNESS = 0.93;
    SPECULAR = 0.12;
}
"""


func build() -> void:
    if _built:
        return
    _built = true
    _skin = _plain_material(skin_color, 0.87)
    _boot = _plain_material(boot_color, 0.70)
    _sole = _plain_material(Color("ccbaa5"), 0.95)
    _bow = _plain_material(Color("d8c5af"), 0.80)
    var shader := Shader.new()
    shader.code = KNIT_SHADER
    _knit = ShaderMaterial.new()
    _knit.shader = shader
    _knit.set_shader_parameter("fabric_color", knit_color)
    _knit.set_shader_parameter("ribbed", false)
    _rib = ShaderMaterial.new()
    _rib.shader = shader
    _rib.set_shader_parameter("fabric_color", knit_color * Color(0.97, 0.97, 0.97, 1.0))
    _rib.set_shader_parameter("ribbed", true)
    for part_name in ["bodice", "skirt", "hem", "waist", "collar"]:
        _add_part(part_name, _rib if part_name in ["hem", "waist", "collar"] else _knit)
    _add_part("neck", _skin)
    for side in ["l", "r"]:
        _add_part("sleeve_" + side, _knit)
        _add_part("cuff_" + side, _rib)
        _add_part("palm_" + side, _skin)
        _add_part("leg_" + side, _skin)
        _add_part("boot_" + side, _boot)
        _add_part("sole_" + side, _sole)
        for finger in range(5):
            _add_part("finger_%s_%d" % [side, finger], _skin)
        for detail in ["bow_l", "bow_r", "bow_knot", "seam"]:
            _add_part("%s_%s" % [detail, side], _bow)
    update_pose({}, 0.0)


func update_pose(points: Dictionary, phase: float) -> void:
    if not _built:
        build()
    var hip := _point(points, "hip", Vector3(0.0, 0.91, 0.0))
    var chest := _point(points, "chest", Vector3(0.0, 1.235, 0.0))
    var neck := _point(points, "neck", Vector3(0.0, 1.43, 0.0))
    var shoulder_l := _point(points, "shoulder_l", Vector3(0.18, 1.35, 0.0))
    var shoulder_r := _point(points, "shoulder_r", Vector3(-0.18, 1.35, 0.0))
    var shoulder_center := (shoulder_l + shoulder_r) * 0.5
    var lateral := (shoulder_l - shoulder_r).normalized()
    if lateral.length_squared() < 0.5:
        lateral = Vector3.RIGHT
    var up := (neck - hip).normalized()
    var forward := lateral.cross(up).normalized()
    var body_basis := Basis(lateral, up, forward).orthonormalized()
    var waist := hip.lerp(chest, 0.43)
    var shoulder_width := clampf(shoulder_l.distance_to(shoulder_r) * 0.48, 0.15, 0.185)
    # One soft loft makes the bodice; no exposed mannequin torso or joint balls.
    var torso_centers: Array[Vector3] = [
        hip + up * 0.018,
        waist - up * 0.045,
        waist,
        waist + up * 0.060,
        chest - up * 0.025,
        chest + up * 0.045,
        shoulder_center - up * 0.018,
        neck - up * 0.040,
        neck - up * 0.017,
    ]
    var torso_radii: Array[Vector2] = [
        Vector2(0.163, 0.108), Vector2(0.145, 0.100),
        Vector2(0.136, 0.094), Vector2(0.145, 0.100),
        Vector2(0.161, 0.105), Vector2(0.165, 0.105),
        Vector2(shoulder_width, 0.087), Vector2(0.078, 0.065),
        Vector2(0.066, 0.056),
    ]
    _set_loft("bodice", torso_centers, torso_radii, _repeat_basis(body_basis, torso_centers.size()), 0.004)
    _set_loft("waist", [waist - up * 0.008, waist + up * 0.014],
        [Vector2(0.138, 0.096), Vector2(0.138, 0.096)], _repeat_basis(body_basis, 2))
    _set_loft("collar", [neck - up * 0.042, neck - up * 0.015],
        [Vector2(0.0785, 0.0655), Vector2(0.067, 0.057)], _repeat_basis(body_basis, 2))
    _set_loft("neck", [neck - up * 0.038, neck + up * 0.065],
        [Vector2(0.043, 0.044), Vector2(0.046, 0.044)], _repeat_basis(body_basis, 2))

    # A skirt hangs from the anatomical hips under gravity. The pelvis bone is
    # behind those joints, and using the leaning torso axis for the hem would
    # push it backwards and turn a compensating wide ellipse into a cape.
    var knee_l := _point(points, "knee_l", hip + Vector3(0.078, -0.41, 0.0))
    var knee_r := _point(points, "knee_r", hip + Vector3(-0.078, -0.41, 0.0))
    var thigh_l := _point(points, "hip_l", hip + lateral * 0.072)
    var thigh_r := _point(points, "hip_r", hip - lateral * 0.072)
    var anatomical_hip := (thigh_l + thigh_r) * 0.5
    var knee_center := (knee_l + knee_r) * 0.5
    var skirt_right := Vector3(lateral.x, 0.0, lateral.z).normalized()
    var skirt_up := Vector3.UP
    var skirt_forward := skirt_right.cross(skirt_up).normalized()
    var skirt_basis := Basis(skirt_right, skirt_up, skirt_forward)
    var knee_shift := skirt_forward * clampf((knee_center - anatomical_hip).dot(skirt_forward) * 0.12, -0.015, 0.020)
    var hip_shift := skirt_forward * clampf((anatomical_hip - hip).dot(skirt_forward), 0.0, 0.065)
    var lower_hem := hip + hip_shift - skirt_up * 0.235 + knee_shift
    var forward_leg := maxf(absf((knee_l - anatomical_hip).dot(skirt_forward)), absf((knee_r - anatomical_hip).dot(skirt_forward)))
    var skirt_depth := clampf(0.174 + forward_leg * 0.05, 0.174, 0.193)
    var hem_back := -skirt_depth
    var hem_front := skirt_depth
    var hem_skin_points: Array[Vector2] = []
    # Use the same rounded, clipped leg profile as the visible skin. Its actual
    # top vertices must fit inside the hem ellipse; centre-line intersections
    # alone miss the outer part of a lifted knee. Expand only the needed side.
    for side in ["l", "r"]:
        var side_sign := 1.0 if side == "l" else -1.0
        var thigh := thigh_l if side == "l" else thigh_r
        var knee := knee_l if side == "l" else knee_r
        var ankle := _point(points, "ankle_" + side, Vector3(side_sign * 0.075, REST_ANKLE_HEIGHT, -0.0358))
        var leg_profile := _visible_leg_profile(thigh, knee, ankle, lower_hem, skirt_up)
        var leg_centers: Array[Vector3] = leg_profile["centers"]
        var leg_radii: Array[Vector2] = leg_profile["radii"]
        var leg_bases := _tube_bases(leg_centers, Vector3.RIGHT)
        for ring in range(leg_centers.size()):
            for column in range(RADIAL_SEGMENTS):
                var angle := TAU * float(column) / float(RADIAL_SEGMENTS)
                var vertex := leg_centers[ring] + leg_bases[ring].x * cos(angle) * leg_radii[ring].x
                vertex += leg_bases[ring].z * sin(angle) * leg_radii[ring].y
                if (vertex - lower_hem).dot(skirt_up) >= -0.002:
                    var offset := vertex - lower_hem
                    hem_skin_points.append(Vector2(offset.dot(skirt_right), offset.dot(skirt_forward)))
    for iteration in range(3):
        for point in hem_skin_points:
            # Reserve the subtle fabric folds plus 12 mm of cloth coverage.
            var ellipse_width := sqrt(maxf(0.15, 1.0 - pow(point.x / 0.241, 2.0)))
            hem_front = maxf(hem_front, (2.0 * (point.y + 0.012) - (1.0 - ellipse_width) * hem_back) / (1.0 + ellipse_width))
            hem_back = minf(hem_back, (2.0 * (point.y - 0.012) - (1.0 - ellipse_width) * hem_front) / (1.0 + ellipse_width))
    lower_hem += skirt_forward * ((hem_front + hem_back) * 0.5)
    skirt_depth = (hem_front - hem_back) * 0.5
    var hem := lower_hem + skirt_up * 0.035
    var skirt_centers: Array[Vector3] = []
    var skirt_radii: Array[Vector2] = []
    var skirt_bases: Array[Basis] = []
    for ring in range(11):
        var t := float(ring) / 10.0
        var taper := smoothstep(0.0, 1.0, t)
        skirt_centers.append(lower_hem.lerp(waist - up * 0.008, t))
        skirt_radii.append(Vector2(lerpf(0.248, 0.139, taper), lerpf(skirt_depth, 0.097, taper)))
        skirt_bases.append(skirt_basis.slerp(body_basis, t * t).orthonormalized())
    _set_loft("skirt", skirt_centers, skirt_radii, skirt_bases, 0.018, sin(phase * TAU))
    _set_loft("hem", [lower_hem - skirt_up * 0.002, hem + skirt_up * 0.006],
        [Vector2(0.2495, skirt_depth + 0.0015), Vector2(0.2465, skirt_depth + 0.0005)],
        _repeat_basis(skirt_basis, 2), 0.018, sin(phase * TAU))

    for side in ["l", "r"]:
        var sign_x := 1.0 if side == "l" else -1.0
        var shoulder := shoulder_l if side == "l" else shoulder_r
        var elbow := _point(points, "elbow_" + side, shoulder + Vector3(sign_x * 0.035, -0.235, 0.006))
        var wrist := _point(points, "wrist_" + side, elbow + Vector3(-sign_x * 0.01, -0.215, 0.018))
        var hand := _point(points, "hand_" + side, wrist + Vector3(0.0, -0.074, 0.009))
        var palm_normal := _point(points, "palm_normal_" + side, -lateral * sign_x)
        _update_arm(side, shoulder, elbow, wrist, hand, lateral, forward, sign_x, palm_normal)
        var upper_leg := _point(points, "hip_" + side, hip + lateral * sign_x * 0.072)
        var knee := knee_l if side == "l" else knee_r
        var ankle := _point(points, "ankle_" + side, Vector3(sign_x * 0.075, REST_ANKLE_HEIGHT, -0.0358))
        var toe := _point(points, "toe_" + side, ankle + Vector3(0.0, -REST_ANKLE_TO_BALL_DROP, REST_BALL_DISTANCE))
        var toe_tip := _point(points, "toe_tip_" + side, toe + Vector3(0.0, 0.0, 0.0789))
        _update_leg(side, upper_leg, knee, ankle, toe, toe_tip, lower_hem, skirt_up)


func _update_arm(side: String, shoulder: Vector3, elbow: Vector3, wrist: Vector3,
        hand: Vector3, lateral: Vector3, forward: Vector3, sign_x: float,
        palm_normal: Vector3 = Vector3.ZERO) -> void:
    var cuff_direction := (wrist - elbow).normalized()
    var sleeve_end := wrist - cuff_direction * 0.042
    var centers: Array[Vector3] = []
    var radii: Array[Vector2] = []
    # A rounded polyline keeps the elbow's measured position while avoiding a
    # hard capsule joint or a collapsing quadratic that shortens the sleeve.
    var upper_mid := shoulder.lerp(elbow, 0.80)
    var lower_mid := elbow.lerp(sleeve_end, 0.24)
    centers.append(shoulder - lateral * sign_x * 0.058)
    centers.append(shoulder - lateral * sign_x * 0.030)
    centers.append(shoulder.lerp(elbow, 0.085))
    centers.append(shoulder.lerp(elbow, 0.23))
    centers.append(shoulder.lerp(elbow, 0.51))
    centers.append(upper_mid)
    for step in range(1, 5):
        var t := float(step) / 5.0
        centers.append(_quadratic(upper_mid, elbow, lower_mid, t))
    centers.append(lower_mid)
    centers.append(elbow.lerp(sleeve_end, 0.61))
    centers.append(elbow.lerp(sleeve_end, 0.84))
    centers.append(sleeve_end)
    for index in range(centers.size()):
        var t := float(index) / float(centers.size() - 1)
        var radius := 0.067 + 0.009 * sin(t * PI) - 0.019 * pow(t, 4.0)
        if index == 0:
            radius = 0.006
        elif index == 1:
            radius = 0.040
        radii.append(Vector2(radius, radius * 0.92))
    _set_loft("sleeve_" + side, centers, radii, _tube_bases(centers, lateral), 0.005)
    var cuff_centers: Array[Vector3] = [sleeve_end - cuff_direction * 0.007, wrist + cuff_direction * 0.006]
    _set_loft("cuff_" + side, cuff_centers, [Vector2(0.050, 0.046), Vector2(0.044, 0.041)],
        _tube_bases(cuff_centers, lateral))
    var hand_direction := (hand - wrist).normalized()
    if hand_direction.length_squared() < 0.5:
        hand_direction = cuff_direction
    # During a relaxed walk the palm lies close to the side of the thigh; its
    # thickness, four short fingers, and tucked thumb remain clearly separate.
    var hand_right := forward.cross(hand_direction).normalized()
    if palm_normal.length_squared() > 0.5:
        hand_right = hand_direction.cross(palm_normal).normalized()
    if hand_right.length_squared() < 0.5:
        hand_right = lateral
    var hand_front := hand_right.cross(hand_direction).normalized()
    var hand_basis := Basis(hand_right, hand_direction, hand_front)
    var palm_centers: Array[Vector3] = [
        wrist, wrist + hand_direction * 0.019,
        wrist + hand_direction * 0.043, wrist + hand_direction * 0.054,
    ]
    _set_loft("palm_" + side, palm_centers,
        [Vector2(0.022, 0.015), Vector2(0.026, 0.016), Vector2(0.027, 0.0145), Vector2(0.022, 0.012)],
        _repeat_basis(hand_basis, 4))
    var lengths := [0.031, 0.041, 0.043, 0.036]
    for finger in range(4):
        var offset := (float(finger) - 1.5) * 0.0112
        var start := wrist + hand_direction * 0.049 + hand_right * offset
        var length: float = lengths[finger]
        var middle := start + hand_direction * length * 0.60 + hand_front * 0.003
        var tip := start + hand_direction * length + hand_front * 0.008
        var finger_centers: Array[Vector3] = [start, middle, tip - hand_direction * 0.002, tip]
        _set_loft("finger_%s_%d" % [side, finger], finger_centers,
            [Vector2(0.0063, 0.0062), Vector2(0.0062, 0.0060), Vector2(0.0045, 0.0044), Vector2(0.001, 0.001)],
            _tube_bases(finger_centers, hand_right), 0.0, 0.0, 12)
    var thumb_start := wrist + hand_direction * 0.020 - hand_right * 0.021 * sign_x
    var thumb_middle := thumb_start + hand_direction * 0.020 - hand_right * 0.010 * sign_x + hand_front * 0.005
    var thumb_tip := thumb_middle + hand_direction * 0.017 + hand_right * 0.003 * sign_x + hand_front * 0.004
    var thumb_centers: Array[Vector3] = [thumb_start, thumb_middle, thumb_tip]
    _set_loft("finger_%s_4" % side, thumb_centers,
        [Vector2(0.010, 0.009), Vector2(0.008, 0.0075), Vector2(0.002, 0.002)],
        _tube_bases(thumb_centers, hand_right), 0.0, 0.0, 14)


func _visible_leg_profile(hip: Vector3, knee: Vector3, ankle: Vector3,
        skirt_hem: Vector3, body_up: Vector3) -> Dictionary:
    var centers: Array[Vector3] = [
        hip, hip.lerp(knee, 0.30), hip.lerp(knee, 0.57),
    ]
    var radii: Array[Vector2] = [
        Vector2(0.079, 0.081), Vector2(0.076, 0.079), Vector2(0.065, 0.067),
    ]
    # Seven samples round the skin around the measured knee. The source joint
    # remains the control point, while the surface no longer self-intersects
    # at one abrupt ring when the leg folds during its swing phase.
    var knee_in := knee + (hip - knee).normalized() * minf(0.110, hip.distance_to(knee) * 0.28)
    var knee_out := knee + (ankle - knee).normalized() * minf(0.110, knee.distance_to(ankle) * 0.28)
    for ring in range(7):
        var t := float(ring) / 6.0
        centers.append(_quadratic(knee_in, knee, knee_out, t))
        var radius := 0.051 - 0.005 * sin(t * PI)
        radii.append(Vector2(radius, radius * 1.06))
    centers.append_array([knee.lerp(ankle, 0.46), knee.lerp(ankle, 0.72), ankle])
    radii.append_array([Vector2(0.047, 0.049), Vector2(0.033, 0.036), Vector2(0.026, 0.030)])
    # Clothing hides this section in every view. Omitting the unseen skin above
    # the hem is both cheaper and robust against the skirt's soft drape.
    var visible_centers: Array[Vector3] = []
    var visible_radii: Array[Vector2] = []
    var overlap := 0.010
    for index in range(centers.size()):
        var distance := (centers[index] - skirt_hem).dot(body_up)
        if distance <= overlap:
            if visible_centers.is_empty() and index > 0:
                var previous_distance := (centers[index - 1] - skirt_hem).dot(body_up)
                var blend := clampf((previous_distance - overlap) / maxf(0.001, previous_distance - distance), 0.0, 1.0)
                visible_centers.append(centers[index - 1].lerp(centers[index], blend))
                visible_radii.append(radii[index - 1].lerp(radii[index], blend))
            visible_centers.append(centers[index])
            visible_radii.append(radii[index])
    return {"centers": visible_centers, "radii": visible_radii}


func _update_leg(side: String, hip: Vector3, knee: Vector3, ankle: Vector3,
        toe: Vector3, toe_tip: Vector3, skirt_hem: Vector3, body_up: Vector3) -> void:
    var profile := _visible_leg_profile(hip, knee, ankle, skirt_hem, body_up)
    var visible_centers: Array[Vector3] = profile["centers"]
    var visible_radii: Array[Vector2] = profile["radii"]
    _set_loft("leg_" + side, visible_centers, visible_radii, _tube_bases(visible_centers, Vector3.RIGHT),
        0.0, 0.0, RADIAL_SEGMENTS, {}, {"origin": skirt_hem, "normal": body_up})
    var foot_forward := toe_tip - toe
    if foot_forward.length_squared() < 0.0001:
        foot_forward = toe - ankle + Vector3.UP * REST_ANKLE_TO_BALL_DROP
    foot_forward = foot_forward.normalized()
    var foot_right := Vector3.UP.cross(foot_forward).normalized()
    if foot_right.length_squared() < 0.5:
        foot_right = Vector3.RIGHT
    var foot_up := foot_forward.cross(foot_right).normalized()
    var foot_basis := Basis(foot_right, foot_up, foot_forward)
    # The source metatarsal sits 15.2 mm above the floor. Placing the front of
    # the sole from that actual joint preserves planted contact on every frame.
    var sole_origin := toe - foot_up * 0.0152 - foot_forward * REST_BALL_DISTANCE
    var ankle_shift := ankle - (sole_origin + foot_up * REST_ANKLE_HEIGHT)
    var calf_direction := (knee - ankle).normalized()
    var boot_centers: Array[Vector3] = []
    var boot_levels := [0.011, 0.019, 0.039, 0.057, 0.078]
    var boot_offsets := [0.048, 0.048, 0.042, 0.026, 0.008]
    for index in range(boot_levels.size()):
        boot_centers.append(sole_origin + foot_up * boot_levels[index] + foot_forward * boot_offsets[index])
    var boot_radii: Array[Vector2] = [
        Vector2(0.046, 0.120), Vector2(0.050, 0.123), Vector2(0.047, 0.115),
        Vector2(0.043, 0.088), Vector2(0.038, 0.060),
    ]
    var boot_bases := _repeat_basis(foot_basis, boot_centers.size())
    # The forefoot and ankle can rotate separately during push-off. Keep the
    # planted forefoot fixed, let the actual ankle raise the heel, and connect
    # the vamp to the calf with ONE indexed surface. Separate rigid shells
    # would detach here when the toe remains down while the ankle rises.
    var shaft_centers: Array[Vector3] = [
        ankle - foot_up * 0.004, ankle + calf_direction * 0.025,
        ankle + calf_direction * 0.070, ankle + calf_direction * 0.101,
    ]
    var shaft_bases := _tube_bases(shaft_centers, foot_right)
    shaft_bases[0] = foot_basis.slerp(shaft_bases[0], 0.5).orthonormalized()
    boot_centers.append_array(shaft_centers)
    boot_bases.append_array(shaft_bases)
    boot_radii.append_array([
        Vector2(0.036, 0.047), Vector2(0.041, 0.050),
        Vector2(0.044, 0.045), Vector2(0.041, 0.042),
    ])
    var foot_deformation := {
        "rows": boot_levels.size(), "origin": sole_origin,
        "forward": foot_forward, "up": foot_up, "delta": ankle_shift,
    }
    _set_loft("boot_" + side, boot_centers,
        boot_radii, boot_bases, 0.0, 0.0, 40, foot_deformation)
    var sole_centers: Array[Vector3] = [
        sole_origin + foot_forward * 0.048,
        sole_origin + foot_up * 0.012 + foot_forward * 0.048,
    ]
    _set_loft("sole_" + side, sole_centers, [Vector2(0.048, 0.121), Vector2(0.048, 0.121)],
        _repeat_basis(foot_basis, 2), 0.0, 0.0, 40, foot_deformation)
    var bow_center := sole_origin + foot_up * 0.048 + foot_forward * 0.107
    bow_center += ankle_shift * _heel_follow_weight((bow_center - sole_origin).dot(foot_forward))
    _update_bow(side, bow_center, foot_basis)
    var seam_centers: Array[Vector3] = [ankle + calf_direction * 0.096, ankle + calf_direction * 0.102]
    _set_loft("seam_" + side, seam_centers, [Vector2(0.0418, 0.0428), Vector2(0.0418, 0.0428)],
        _tube_bases(seam_centers, foot_right))


func _update_bow(side: String, center: Vector3, basis: Basis) -> void:
    for bow_side in ["l", "r"]:
        var direction := 1.0 if bow_side == "l" else -1.0
        var loop_centers: Array[Vector3] = []
        var radii: Array[Vector2] = []
        for step in range(17):
            var angle := TAU * float(step) / 16.0
            loop_centers.append(center + basis.x * direction * (0.016 + 0.014 * cos(angle))
                + basis.y * 0.009 * sin(angle) + basis.z * 0.002 * sin(angle))
            radii.append(Vector2(0.0022, 0.0022))
        _set_loft("bow_%s_%s" % [bow_side, side], loop_centers, radii,
            _tube_bases(loop_centers, basis.z), 0.0, 0.0, 8)
    _set_loft("bow_knot_" + side, [center - basis.y * 0.004, center + basis.y * 0.004],
        [Vector2(0.005, 0.004), Vector2(0.005, 0.004)], _repeat_basis(basis, 2), 0.0, 0.0, 16)


func _plain_material(color: Color, roughness: float) -> StandardMaterial3D:
    var material := StandardMaterial3D.new()
    material.albedo_color = color
    material.roughness = roughness
    material.metallic_specular = 0.18
    material.cull_mode = BaseMaterial3D.CULL_DISABLED
    return material


func _add_part(part_name: String, material: Material) -> void:
    var instance := MeshInstance3D.new()
    instance.name = part_name
    instance.material_override = material
    add_child(instance)
    _parts[part_name] = instance


func _point(points: Dictionary, key: String, fallback: Vector3) -> Vector3:
    var value: Variant = points.get(key, fallback)
    return value if value is Vector3 else fallback


func _quadratic(a: Vector3, control: Vector3, b: Vector3, t: float) -> Vector3:
    return a.lerp(control, t).lerp(control.lerp(b, t), t)


func _heel_follow_weight(forward_distance: float) -> float:
    # The source ball is at 149 mm. Its entire contact region (>=140 mm) must
    # keep its authored trajectory; the heel follows the measured ankle.
    return 1.0 - smoothstep(0.005, 0.140, forward_distance)


func _repeat_basis(basis: Basis, count: int) -> Array[Basis]:
    var result: Array[Basis] = []
    for index in range(count):
        result.append(basis)
    return result


func _tube_bases(centers: Array[Vector3], preferred_right: Vector3) -> Array[Basis]:
    var result: Array[Basis] = []
    for index in range(centers.size()):
        var previous := centers[maxi(0, index - 1)]
        var following := centers[mini(centers.size() - 1, index + 1)]
        var axis := (following - previous).normalized()
        if axis.length_squared() < 0.5:
            axis = Vector3.UP
        var right := preferred_right - axis * preferred_right.dot(axis)
        if right.length_squared() < 0.001:
            right = Vector3.FORWARD.cross(axis)
        right = right.normalized()
        result.append(Basis(right, axis, right.cross(axis).normalized()))
    return result


func _set_loft(part_name: String, centers: Array[Vector3], radii: Array[Vector2],
        bases: Array[Basis], fold: float = 0.0, fold_phase: float = 0.0,
        radial: int = RADIAL_SEGMENTS, foot_deformation: Dictionary = {},
        hem_clip: Dictionary = {}) -> void:
    var vertices := PackedVector3Array()
    var normals := PackedVector3Array()
    var uvs := PackedVector2Array()
    var indices := PackedInt32Array()
    var rows := centers.size()
    var columns := radial + 1
    var deform_rows := int(foot_deformation.get("rows", 0))
    var deform_origin: Vector3 = foot_deformation.get("origin", Vector3.ZERO)
    var deform_forward: Vector3 = foot_deformation.get("forward", Vector3.FORWARD)
    var deform_up: Vector3 = foot_deformation.get("up", Vector3.UP)
    var deform_delta: Vector3 = foot_deformation.get("delta", Vector3.ZERO)
    var clip_origin: Vector3 = hem_clip.get("origin", Vector3.ZERO)
    var clip_normal: Vector3 = hem_clip.get("normal", Vector3.UP)
    for row in range(rows):
        for column in range(columns):
            var u := float(column) / float(radial)
            var angle := u * TAU
            var ripple := 1.0 + fold * (0.75 * sin(angle * 12.0 + fold_phase * 0.14)
                + 0.25 * sin(angle * 7.0 - fold_phase * 0.1))
            var local := bases[row].x * cos(angle) * radii[row].x * ripple
            local += bases[row].z * sin(angle) * radii[row].y * ripple
            var vertex := centers[row] + local
            if row < deform_rows:
                # The ankle is near the anatomical heel. Compress only the
                # shoe's rear extension (73 -> 33 mm), so a heel strike does
                # not drive an oversized heel below the original floor plane.
                var forward_distance := (vertex - deform_origin).dot(deform_forward)
                if forward_distance < 0.0:
                    vertex += deform_forward * (-forward_distance * 0.55)
                    # A small rounded rear bevel removes the remaining heel
                    # corner penetration without moving any animation joint.
                    vertex += deform_up * (0.0075 * smoothstep(0.0, 0.033, -forward_distance * 0.45))
                vertex += deform_delta * _heel_follow_weight((vertex - deform_origin).dot(deform_forward))
            if not hem_clip.is_empty():
                # Clip the actual ring surface, not only its centre: a tilted
                # thigh ring must not leave a skin tip above the dress edge.
                var above_hem := (vertex - clip_origin).dot(clip_normal) + 0.001
                if above_hem > 0.0:
                    vertex -= clip_normal * above_hem
            vertices.append(vertex)
            normals.append(local.normalized())
            uvs.append(Vector2(u, float(row) / float(rows - 1)))
    # Finite differences include the slope of flared fabric and rounded boots.
    for row in range(rows):
        for column in range(columns):
            var current := row * columns + column
            var before := row * columns + ((column - 1 + radial) % radial)
            var after := row * columns + ((column + 1) % radial)
            var lower := maxi(0, row - 1) * columns + column
            var upper := mini(rows - 1, row + 1) * columns + column
            var normal := (vertices[upper] - vertices[lower]).cross(vertices[after] - vertices[before]).normalized()
            if normal.length_squared() > 0.5:
                if normal.dot(normals[current]) < 0.0:
                    normal = -normal
                normals[current] = normal
    for row in range(rows - 1):
        for column in range(radial):
            var a := row * columns + column
            var b := a + 1
            var c := a + columns
            var d := c + 1
            indices.append_array(PackedInt32Array([a, c, b, b, c, d]))
    var arrays := []
    arrays.resize(Mesh.ARRAY_MAX)
    arrays[Mesh.ARRAY_VERTEX] = vertices
    arrays[Mesh.ARRAY_NORMAL] = normals
    arrays[Mesh.ARRAY_TEX_UV] = uvs
    arrays[Mesh.ARRAY_INDEX] = indices
    var mesh := ArrayMesh.new()
    mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
    var instance: MeshInstance3D = _parts[part_name]
    instance.mesh = mesh
