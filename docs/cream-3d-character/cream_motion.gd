extends RefCounted
## Samples the already evaluated Quaternius UAL skeleton into character joints.
## Coordinates are metres in skeleton space: +Y up, +Z forward, +X anatomical left.
## No gait or foot-lift curve is generated here. The authored Walk_Loop / Idle_Loop
## supplies every sample, including ankle, forefoot, knee and hip contact motion.

const BONES := {
    "hip": "pelvis", "spine": "spine_01", "chest": "spine_03",
    "neck": "neck_01", "head": "Head",
    "shoulder_l": "upperarm_l", "elbow_l": "lowerarm_l", "wrist_l": "hand_l",
    "finger_l": "middle_01_l", "shoulder_r": "upperarm_r", "elbow_r": "lowerarm_r",
    "wrist_r": "hand_r", "finger_r": "middle_01_r",
    "hip_l": "thigh_l", "knee_l": "calf_l", "ankle_l": "foot_l",
    "toe_l": "ball_l", "toe_tip_l": "ball_leaf_l",
    "hip_r": "thigh_r", "knee_r": "calf_r", "ankle_r": "foot_r",
    "toe_r": "ball_r", "toe_tip_r": "ball_leaf_r"
}

const LEG_WIDTH_SCALE := 0.85
const TORSO_HEIGHT_SCALE := 0.90
const TORSO_SWAY_SCALE := 0.65
const SHOULDER_WIDTH_SCALE := 0.78
const UPPER_ARM_LENGTH_SCALE := 0.90
const FOREARM_LENGTH_SCALE := 0.88
const HAND_LENGTH_SCALE := 0.62
const HEAD_CENTER_ABOVE_NECK := 0.145

var _skeleton_id: int = 0
var _indices: Dictionary = {}
var _rest: Dictionary = {}

func _calibrate(skeleton: Skeleton3D) -> void:
    if _skeleton_id == skeleton.get_instance_id():
        return
    _skeleton_id = skeleton.get_instance_id()
    _indices.clear()
    _rest.clear()
    for key: String in BONES:
        var index := skeleton.find_bone(BONES[key])
        assert(index >= 0, "Required UAL bone missing: " + BONES[key])
        _indices[key] = index
        _rest[key] = skeleton.get_bone_global_rest(index).origin
    # This GLB is already authored in metres. Refuse a silently rescaled source
    # instead of inferring frame-by-frame bounds and changing ground contact.
    var rest_hip: Vector3 = _rest["hip"]
    assert(absf(rest_hip.y - 0.9167) < 0.002, "Expected the calibrated metre-scale UAL skeleton")

func _point(skeleton: Skeleton3D, key: String) -> Vector3:
    return skeleton.get_bone_global_pose(int(_indices[key])).origin

func _leg(point: Vector3) -> Vector3:
    # One constant lateral mapping; sagittal-plane lengths and foot trajectories
    # are retained. There is no per-frame floor clamp, IK or joint replacement.
    return Vector3(point.x * LEG_WIDTH_SCALE, point.y, point.z)

func _torso(point: Vector3, source_hip: Vector3, mapped_hip: Vector3) -> Vector3:
    var delta := point - source_hip
    return mapped_hip + Vector3(delta.x * TORSO_SWAY_SCALE,
        delta.y * TORSO_HEIGHT_SCALE, delta.z * 0.75)

func _arm_direction(vector: Vector3, swing_scale: float) -> Vector3:
    # Reducing X / Z direction components relaxes the swing without shortening
    # the segment at different phases. Segment lengths come from bind rest.
    return Vector3(vector.x * 0.55, vector.y, vector.z * swing_scale).normalized()

func sample(skeleton: Skeleton3D, _phase: float) -> Dictionary:
    _calibrate(skeleton)
    skeleton.force_update_all_bone_transforms()
    var source_hip := _point(skeleton, "hip")
    var hip := _leg(source_hip)
    var points: Dictionary = {"hip": hip}
    for key: String in ["hip_l", "knee_l", "ankle_l", "toe_l", "toe_tip_l",
            "hip_r", "knee_r", "ankle_r", "toe_r", "toe_tip_r"]:
        points[key] = _leg(_point(skeleton, key))
    for key: String in ["spine", "chest", "neck"]:
        points[key] = _torso(_point(skeleton, key), source_hip, hip)
    var source_chest := _point(skeleton, "chest")
    var mapped_chest: Vector3 = points["chest"]
    for side: String in ["l", "r"]:
        var shoulder_key := "shoulder_" + side
        var elbow_key := "elbow_" + side
        var wrist_key := "wrist_" + side
        var finger_key := "finger_" + side
        var source_shoulder := _point(skeleton, shoulder_key)
        var source_elbow := _point(skeleton, elbow_key)
        var source_wrist := _point(skeleton, wrist_key)
        var source_finger := _point(skeleton, finger_key)
        var shoulder_delta := source_shoulder - source_chest
        var shoulder := mapped_chest + Vector3(shoulder_delta.x * SHOULDER_WIDTH_SCALE,
            shoulder_delta.y * TORSO_HEIGHT_SCALE, shoulder_delta.z * 0.65)
        var rest_shoulder: Vector3 = _rest[shoulder_key]
        var rest_elbow: Vector3 = _rest[elbow_key]
        var rest_wrist: Vector3 = _rest[wrist_key]
        var rest_finger: Vector3 = _rest[finger_key]
        var upper_length := rest_shoulder.distance_to(rest_elbow) * UPPER_ARM_LENGTH_SCALE
        var lower_length := rest_elbow.distance_to(rest_wrist) * FOREARM_LENGTH_SCALE
        var hand_length := rest_wrist.distance_to(rest_finger) * HAND_LENGTH_SCALE
        var elbow := shoulder + _arm_direction(source_elbow - source_shoulder, 0.75) * upper_length
        var wrist := elbow + _arm_direction(source_wrist - source_elbow, 0.65) * lower_length
        var hand := wrist + _arm_direction(source_finger - source_wrist, 0.70) * hand_length
        points[shoulder_key] = shoulder
        points[elbow_key] = elbow
        points[wrist_key] = wrist
        # Distal hand endpoint; a palm mesh can be centred between wrist / hand.
        points["hand_" + side] = hand
    var neck: Vector3 = points["neck"]
    # The new head is independent of the mannequin's skull and its head rotation.
    # Keep the sampled neck translation, with an upright head for a quieter pose.
    points["head_center"] = neck + Vector3(0.0, HEAD_CENTER_ABOVE_NECK, 0.018)
    points["head_yaw"] = 0.0
    points["foot_rest_ankle_y"] = Vector3(_rest["ankle_l"]).y
    points["foot_rest_toe_y"] = Vector3(_rest["toe_l"]).y
    points["foot_rest_toe_tip_y"] = Vector3(_rest["toe_tip_l"]).y
    return points

func neutral_stand(skeleton: Skeleton3D) -> Dictionary:
    ## An authored static appearance pose, not a sample of Idle_Loop. Keep the
    ## source bind-rest legs and their level ground contacts, replacing only the
    ## T-pose arms with relaxed hanging arms of the same calibrated lengths.
    _calibrate(skeleton)
    var source_hip: Vector3 = _rest["hip"]
    var hip := _leg(source_hip)
    var points: Dictionary = {"hip": hip}
    for key: String in ["hip_l", "knee_l", "ankle_l", "toe_l", "toe_tip_l",
            "hip_r", "knee_r", "ankle_r", "toe_r", "toe_tip_r"]:
        points[key] = _leg(_rest[key])
    for key: String in ["spine", "chest", "neck"]:
        points[key] = _torso(_rest[key], source_hip, hip)
    var source_chest: Vector3 = _rest["chest"]
    var mapped_chest: Vector3 = points["chest"]
    for side: String in ["l", "r"]:
        var sign_x := 1.0 if side == "l" else -1.0
        var rest_shoulder: Vector3 = _rest["shoulder_" + side]
        var rest_elbow: Vector3 = _rest["elbow_" + side]
        var rest_wrist: Vector3 = _rest["wrist_" + side]
        var rest_finger: Vector3 = _rest["finger_" + side]
        var shoulder_delta := rest_shoulder - source_chest
        var shoulder := mapped_chest + Vector3(shoulder_delta.x * SHOULDER_WIDTH_SCALE,
            shoulder_delta.y * TORSO_HEIGHT_SCALE, shoulder_delta.z * 0.65)
        var upper_length := rest_shoulder.distance_to(rest_elbow) * UPPER_ARM_LENGTH_SCALE
        var lower_length := rest_elbow.distance_to(rest_wrist) * FOREARM_LENGTH_SCALE
        var hand_length := rest_wrist.distance_to(rest_finger) * HAND_LENGTH_SCALE
        # A small arm-to-torso gap and a slight forward forearm bend. Normalising
        # the directions keeps exact bind-derived segment lengths in this pose.
        var elbow := shoulder + Vector3(sign_x * 0.10, -1.0, -0.035).normalized() * upper_length
        var wrist := elbow + Vector3(sign_x * 0.07, -1.0, 0.14).normalized() * lower_length
        var hand := wrist + Vector3(sign_x * 0.025, -1.0, 0.08).normalized() * hand_length
        points["shoulder_" + side] = shoulder
        points["elbow_" + side] = elbow
        points["wrist_" + side] = wrist
        points["hand_" + side] = hand
        # Optional surface normal for the palm: each palm faces its own thigh.
        points["palm_normal_" + side] = Vector3(-sign_x, 0.0, 0.0)
    var neck: Vector3 = points["neck"]
    points["head_center"] = neck + Vector3(0.0, HEAD_CENTER_ABOVE_NECK, 0.018)
    points["head_yaw"] = 0.0
    points["foot_rest_ankle_y"] = Vector3(_rest["ankle_l"]).y
    points["foot_rest_toe_y"] = Vector3(_rest["toe_l"]).y
    points["foot_rest_toe_tip_y"] = Vector3(_rest["toe_tip_l"]).y
    return points

func calibration(skeleton: Skeleton3D) -> Dictionary:
    _calibrate(skeleton)
    return {"source": "Quaternius UAL1_Standard.glb", "coordinates": "+Y up, +Z front, +X anatomical left",
        "units": "metres", "source_rest": _rest.duplicate(),
        "leg_width_scale": LEG_WIDTH_SCALE, "torso_height_scale": TORSO_HEIGHT_SCALE,
        "shoulder_width_scale": SHOULDER_WIDTH_SCALE,
        "upper_arm_length_scale": UPPER_ARM_LENGTH_SCALE,
        "forearm_length_scale": FOREARM_LENGTH_SCALE,
        "foot_yz_unchanged": true, "procedural_gait": false}
