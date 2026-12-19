import copy
import json
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from Tools.KoukuSaydonPipeline import world_object_collider as subject


class ObjectColliderTests(unittest.TestCase):
    # 대표 호출 위치 · ObjectColliderTests.test_window_budget_is_bounded
    # sequences, worlds, boxes 값을 이 순서의 튜플로 돌려준다.
    def fixture(self, behavior="DAMAGE"):
        row={"colliderTrackId":"collider.tip","slotId":"object","startMs":0,"durationMs":600,
             "positionOffset":[0,0,0],"halfExtents":[.5,.2,1],"yawDegrees":0,"behavior":behavior,
             "damagePercent":20 if behavior=="DAMAGE" else 0,"gripLocalOffset":[0,0,0]}
        keys=[{"timeMs":t,"positionOffset":[0,0,0],"rotationQuaternion":[0,0,0,1],"scaleMultiplier":[1,1,1],"visible":True} for t in (0,1000)]
        sequence={"sequenceId":"sequence.test","durationMs":1000,"interpolation":"LINEAR",
                  "tracks":[{"slotId":"object","keys":keys}],"colliderTracks":[row],"objectMotion":{"velocity":[2,0,0]}}
        instance={"instanceId":"motion.test","templateId":"sequence.test","anchorKind":"WORLD","position":[10,0,0],"bindings":[{"slotId":"object","targetKind":"OBJECT_RESOURCE","targetId":"object.test"}]}
        sequences={"templates":[sequence],"instances":[instance],"objectResources":[{"objectId":"object.test","modelAssetId":"unused.wmodel","scale":[1,1,1]}]}
        worlds={"world.test":{"worldId":"world.test","sequenceInstanceId":"motion.test"}}
        boxes=[{"occurrenceId":"world.occurrence","worldId":"world.test","startMs":0,"durationMs":3000,"playbackSpeed":1}]
        return sequences,worlds,boxes

    # 대표 호출 위치 · ObjectColliderTests.test_window_budget_is_bounded
    # 이 단계에서 subject.bake_windows에 전달하고 그 결과를 반환한다.
    def bake(self, fixture, **kwargs):
        # bake에서 subject.bake_windows에 함수로 전달한다. 호출 즉시 AssertionError 예외를 발생시킨다.
        def no_model(*args): raise AssertionError("Unattached collider should not load a model")
        return subject.bake_windows(*fixture,no_model,**kwargs)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_linear_blade_and_no_collider_compatibility(self):
        f=self.fixture();rows=self.bake(f)
        self.assertEqual(len(rows),1)
        self.assertEqual(rows[0]["region"]["worldTrack"]["keys"][0]["positionOffset"],[10,0,0])
        self.assertAlmostEqual(rows[0]["region"]["worldTrack"]["keys"][-1]["positionOffset"][0],11.2)
        del f[0]["templates"][0]["colliderTracks"]
        self.assertEqual(self.bake(f),[])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 f[0]['instances'][0].update의 동작을 시험한다.
    def test_finite_loop_and_unscaled_delay(self):
        f=self.fixture();f[0]["instances"][0].update(motionEnd="LOOP",startDelayMs=100,playbackSpeed=2)
        rows=self.bake(f)
        self.assertEqual([r["startMs"] for r in rows],[100,600,1100,1600,2100,2600])
        self.assertEqual([r["durationMs"] for r in rows],[300]*6)
        self.assertEqual(len({r["occurrenceId"] for r in rows}),6)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_group_members_bake_independent_emission_damage(self):
        f = self.fixture()
        first = f[0]["instances"][0]
        second = {**first, "instanceId": "motion.second", "position": [30, 0, 0], "startDelayMs": 100}
        f[0]["instances"].append(second)
        f[0]["objectResources"].append({"objectId": "group.test", "motionInstanceIds": ["motion.test", "motion.second"]})
        f[1]["world.test"]["sequenceInstanceId"] = "group.test"
        before = copy.deepcopy(f)
        rows = self.bake(f)
        self.assertEqual([0, 100], [r["startMs"] for r in rows])
        self.assertEqual([10, 30], [r["region"]["worldTrack"]["keys"][0]["positionOffset"][0] for r in rows])
        self.assertEqual(2, len({r["occurrenceId"] for r in rows}))
        self.assertEqual(before, f)

    # unittest가 이 테스트 메서드를 실행한다. subject.ColliderBakeError 예외를 기대하는 경로를 확인한다.
    def test_group_member_requires_single_object_binding(self):
        for invalid in ({"bindings": []}, {"instanceId": "missing"}):
            f = self.fixture()
            f[0]["objectResources"].append({"objectId": "group.test", "motionInstanceIds": ["motion.test"]})
            f[1]["world.test"]["sequenceInstanceId"] = "group.test"
            f[0]["instances"][0].update(invalid)
            with self.subTest(invalid=invalid), self.assertRaises(subject.ColliderBakeError):
                self.bake(f)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_disabled_group_member_does_not_publish_damage(self):
        f = self.fixture()
        f[0]["objectResources"].append({"objectId": "group.test", "motionInstanceIds": ["motion.test"]})
        f[1]["world.test"]["sequenceInstanceId"] = "group.test"
        f[0]["instances"][0]["enabled"] = False
        self.assertEqual([], self.bake(f))

    # unittest가 이 테스트 메서드를 실행한다. rows[1]['durationMs']의 기댓값은 600이다.
    def test_emission_delay_and_visible_span_clock(self):
        f=self.fixture();s=f[0]["templates"][0]
        s["effectTracks"]=[{}]
        s["objectMotion"]["emissions"]=[{"positionOffset":[0,0,0],"yawDegrees":0,"startDelayMs":0},
            {"positionOffset":[5,0,0],"yawDegrees":90,"startDelayMs":700}]
        rows=self.bake(f)
        self.assertEqual([r["startMs"] for r in rows],[0,700])
        self.assertEqual(rows[1]["durationMs"],600)
        self.assertEqual(rows[1]["region"]["yawDegrees"],90)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 row.update 호출 경로를 검사한다.
    def test_cylinder_percent_damage_keeps_overlapping_emissions_independent(self):
        f = self.fixture()
        sequence = f[0]["templates"][0]
        sequence["effectTracks"] = [{}]
        sequence["objectMotion"].update(velocity=[0, 0, 0], emissions=[
            dict(positionOffset=[0, 0, 0], yawDegrees=0, startDelayMs=0),
            dict(positionOffset=[0, 0, 0], yawDegrees=0, startDelayMs=0)])
        row = sequence["colliderTracks"][0]
        row.update(shape="CYLINDER", halfExtents=[.75, .2, .75], damagePercent=10)
        f[0]["objectResources"][0]["scale"] = [2, 3, 4]
        f[2][0]["placement"] = dict(position=[7, 8, 9], rotationDegrees=[0, 0, 0], scale=[3, 5, 2])
        before = copy.deepcopy(f)
        rows = self.bake(f)
        self.assertEqual(2, len(rows))
        self.assertEqual(2, len({r["occurrenceId"] for r in rows}))
        self.assertEqual(2, len({r["region"]["regionId"] for r in rows}))
        self.assertTrue(all(r["damagePercent"] == 10 for r in rows))
        for result in rows:
            self.assertEqual("CYLINDER", result["region"]["shape"])
            self.assertEqual(.75, result["region"]["radiusM"])
            self.assertEqual([.75, .2, .75], result["region"]["halfExtents"])
            # Existing circular WORLD tracks need equal radial keys, while the
            # original max(X,Z) radius, Y height and sampled center stay intact.
            key = result["region"]["worldTrack"]["keys"][0]
            self.assertEqual([8, 15, 8], key["scaleMultiplier"])
            self.assertEqual([7, 8, 9], key["positionOffset"])
            self.assertEqual(0, result["startMs"])
            self.assertEqual(600, result["durationMs"])
        self.assertEqual(rows[0]["region"]["worldTrack"], rows[1]["region"]["worldTrack"])
        self.assertEqual(before, f)

    # unittest가 이 테스트 메서드를 실행한다. 'BOX'와 after[0]['region']['shape']의 일치를 확인한다.
    def test_explicit_legacy_defaults_preserve_baked_bytes(self):
        f = self.fixture()
        f[0]["templates"][0]["colliderTracks"][0]["damagePercent"] = 10
        before = self.bake(f)
        f[0]["templates"][0]["colliderTracks"][0].update(shape="BOX")
        after = self.bake(f)
        self.assertEqual(json.dumps(before), json.dumps(after))
        self.assertEqual("BOX", after[0]["region"]["shape"])
        self.assertEqual(10, after[0]["damagePercent"])

    # unittest가 이 테스트 메서드를 실행한다. subject.ColliderBakeError 예외를 기대하는 경로를 확인한다.
    def test_cylinder_rejects_invalid_schema_and_hook_shape(self):
        changes = (
            dict(shape="SPHERE"), dict(shape=[]), dict(shape="CYLINDER"),
            dict(behavior="HOOK_CAPTURE", damagePercent=0, shape="CYLINDER", halfExtents=[1, 1, 1]))
        for change in changes:
            f = self.fixture()
            f[0]["templates"][0]["colliderTracks"][0].update(change)
            with self.subTest(change=change), self.assertRaises(subject.ColliderBakeError):
                self.bake(f)

    # unittest가 이 테스트 메서드를 실행한다. rows[0]['durationMs']의 기댓값은 600이다.
    def test_hook_capture_and_carry_are_distinct(self):
        rows=self.bake(self.fixture("HOOK_CAPTURE"))
        self.assertEqual(rows[0]["durationMs"],600)
        self.assertEqual(rows[0]["region"]["worldTrack"]["durationMs"],1000)
        self.assertIn("gripPosition",rows[0]["region"]["worldTrack"]["keys"][0])

    # unittest가 이 테스트 메서드를 실행한다. first[0]['occurrenceId']와 moved[0]['occurrenceId']의 일치를 확인한다.
    def test_hook_last_bit_drift_has_stable_bytes_but_retains_movement(self):
        # 호출 위치 · ObjectColliderTests.test_hook_last_bit_drift_has_stable_bytes_but_retains_movement
        # f[0]['instances'][0]['position']에 [position, -1e-14, 0] 값을 기록한다.
        def bake_at(position):
            f = self.fixture("HOOK_CAPTURE")
            f[0]["templates"][0]["objectMotion"]["velocity"] = [0, 0, 0]
            f[0]["instances"][0]["position"] = [position, -1e-14, 0]
            before = copy.deepcopy(f)
            result = self.bake(f)
            self.assertEqual(before, f)
            return result
        # This pair was observed in the committed P33 hook position and grip.
        first = bake_at(-0.21475658548803747)
        second = bake_at(-0.21475658548803744)
        self.assertEqual(json.dumps(first), json.dumps(second))
        self.assertNotIn("-0.0", json.dumps(first))
        moved = bake_at(-0.21375658548803747)
        self.assertNotEqual(json.dumps(first), json.dumps(moved))
        self.assertEqual(first[0]["occurrenceId"], moved[0]["occurrenceId"])
        first_keys = first[0]["region"]["worldTrack"]["keys"]
        moved_keys = moved[0]["region"]["worldTrack"]["keys"]
        self.assertEqual([(key["timeMs"], key["visible"]) for key in first_keys],
                         [(key["timeMs"], key["visible"]) for key in moved_keys])
        self.assertTrue(all(key["positionOffset"] == key["gripPosition"] for key in first_keys))

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_generated_position_precision_preserves_positive_tiny_scale(self):
        f = self.fixture("HOOK_CAPTURE")
        f[0]["objectResources"][0]["scale"] = [1e-10, 1, 1]
        before = copy.deepcopy(f)
        keys = self.bake(f)[0]["region"]["worldTrack"]["keys"]
        self.assertTrue(all(key["scaleMultiplier"] == [1e-10, 1, 1] for key in keys))
        self.assertEqual(before, f)

    # unittest가 이 테스트 메서드를 실행한다. subject.ColliderBakeError 예외를 기대하는 경로를 확인한다.
    def test_object_bake_rejects_raw_invalid_coordinates_before_rounding(self):
        for value in (float("nan"), float("inf"), 100000.0000000001):
            f = self.fixture("HOOK_CAPTURE")
            f[0]["instances"][0]["position"] = [value, 0, 0]
            with self.subTest(value=value), self.assertRaises(subject.ColliderBakeError):
                self.bake(f)

    # unittest가 이 테스트 메서드를 실행한다. rows[0]['occurrenceId']와 rows[1]['occurrenceId']가 다른지 확인한다.
    def test_hide_then_reappear_creates_independent_capture(self):
        f=self.fixture("HOOK_CAPTURE");s=f[0]["templates"][0];s["colliderTracks"][0]["durationMs"]=1000
        base=s["tracks"][0]["keys"][0]
        s["tracks"][0]["keys"]=[{**base,"timeMs":t,"visible":visible} for t,visible in [(0,True),(400,False),(401,True),(1000,False)]]
        rows=self.bake(f)
        self.assertEqual([(r["startMs"],r["durationMs"]) for r in rows],[(0,400),(401,599)])
        self.assertNotEqual(rows[0]["occurrenceId"],rows[1]["occurrenceId"])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.rotation 호출 경로를 검사한다.
    def test_floor_offset_ignores_visual_spin(self):
        f=self.fixture();s=f[0]["templates"][0];s["colliderTracks"][0]["positionOffset"]=[1,0,0]
        baseline=self.bake(f)
        s["objectMotion"]["angularVelocityDegrees"]=[1440,0,0]
        for key in s["tracks"][0]["keys"]:key["rotationQuaternion"]=subject.rotation([0,0,90])
        actual=self.bake(f)
        self.assertEqual(actual,baseline)

    # unittest가 이 테스트 메서드를 실행한다. subject.ColliderBakeError 예외를 기대하는 경로를 확인한다.
    def test_unsupported_random_spread_is_explicit(self):
        f=self.fixture();f[0]["templates"][0]["objectMotion"]["spreadDegrees"]=20
        with self.assertRaisesRegex(subject.ColliderBakeError,"zero spread"):self.bake(f)

    # unittest가 이 테스트 메서드를 실행한다. subject.ColliderBakeError 예외를 기대하는 경로를 확인한다.
    def test_invalid_rows_are_rejected(self):
        for change in ({"damagePercent":20.5},{"halfExtents":[0,1,1]},{"durationMs":1001},{"attachmentBone":"b_hook"},{"slotId":"missing"}):
            f=self.fixture();f[0]["templates"][0]["colliderTracks"][0].update(change)
            with self.subTest(change=change),self.assertRaises(subject.ColliderBakeError):self.bake(f)

    # unittest가 이 테스트 메서드를 실행한다. subject.ColliderBakeError 예외를 기대하는 경로를 확인한다.
    def test_window_budget_is_bounded(self):
        f=self.fixture();f[0]["templates"][0]["objectMotion"].update(count=129)
        with self.assertRaisesRegex(subject.ColliderBakeError,"128-window"):self.bake(f)

    # unittest가 이 테스트 메서드를 실행한다. row['startMs']의 기댓값은 80이다.
    def test_non_tick_aligned_birth_samples_actual_server_time(self):
        f=self.fixture();f[0]["templates"][0]["colliderTracks"][0]["startMs"]=80
        row=self.bake(f)[0]
        self.assertEqual(row["startMs"],80)
        self.assertAlmostEqual(row["region"]["worldTrack"]["keys"][0]["positionOffset"][0],10.2)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 initial.update 호출 경로를 검사한다.
    def test_next_motion_retains_initial_object_binding_and_position(self):
        f=self.fixture();initial=f[0]["instances"][0]
        initial.update(motionEnd="NEXT",nextMotionId="motion.next")
        f[0]["instances"].append({**initial,"instanceId":"motion.next","position":[999,0,0],"motionEnd":"STOP"})
        rows=self.bake(f)
        self.assertEqual([r["startMs"] for r in rows],[0,1000])
        self.assertEqual(rows[1]["region"]["worldTrack"]["keys"][0]["positionOffset"],[10,0,0])

    # unittest가 이 테스트 메서드를 실행한다.
    def test_born_object_with_effects_completes_after_world_birth_deadline(self):
        for end in ("STOP","HOLD"):
            f=self.fixture();s=f[0]["templates"][0];s["effectTracks"]=[{}];s["colliderTracks"][0]["durationMs"]=1000
            f[0]["instances"][0]["motionEnd"]=end;f[2][0]["durationMs"]=500
            with self.subTest(end=end):self.assertEqual(self.bake(f)[0]["durationMs"],1000)

    # unittest가 이 테스트 메서드를 실행한다. track['durationMs']의 기댓값은 600이다.
    def test_pattern_end_closes_effect_tail_damage_and_hook_carry(self):
        for behavior in ("DAMAGE", "HOOK_CAPTURE"):
            for end in ("STOP", "HOLD", "LOOP"):
                with self.subTest(behavior=behavior, end=end):
                    f=self.fixture(behavior);s=f[0]["templates"][0]
                    s["effectTracks"]=[{}];s["colliderTracks"][0]["durationMs"]=1000
                    f[0]["instances"][0]["motionEnd"]=end
                    f[2][0].update(startMs=200,durationMs=500)
                    rows=self.bake(f,pattern_end_ms=800)
                    self.assertEqual([(r["startMs"],r["durationMs"]) for r in rows],[(200,600)])
                    track=rows[0]["region"]["worldTrack"]
                    self.assertEqual(track["durationMs"],600)
                    self.assertEqual(track["keys"][-1]["timeMs"],600)
                    self.assertFalse(track["keys"][-1]["visible"])
                    self.assertEqual(self.bake(f,pattern_end_ms=200),[])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.rotation 호출 경로를 검사한다.
    def test_hook_empty_bone_uses_full_visual_root_basis(self):
        f=self.fixture("HOOK_CAPTURE");s=f[0]["templates"][0];s["colliderTracks"][0]["gripLocalOffset"]=[1,0,0]
        for key in s["tracks"][0]["keys"]:key["rotationQuaternion"]=subject.rotation([0,90,0])
        grip=self.bake(f)[0]["region"]["worldTrack"]["keys"][0]["gripPosition"]
        self.assertAlmostEqual(grip[0],10);self.assertAlmostEqual(grip[2],-1)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.matrix 호출 경로를 검사한다.
    def test_native_source_out_controls_baked_bone_loop_hold_and_next_clip(self):
        channel = SimpleNamespace(bone_index=0, scale_keys=[], rotation_keys=[],
                                  position_keys=[(0, 0, 0, 0), (100, 100, 0, 0)])
        model = SimpleNamespace(skeleton_bones=[SimpleNamespace(name="b_tip", parent=-1,
            transform=subject.matrix())], animations=[SimpleNamespace(name="clip", ticks_per_second=100,
                duration_ticks=100, channels=[channel])])
        track = dict(slotId="object", clipName="clip", startMs=100, sourceStartMs=200,
                     sourceEndMs=600, playbackRate=2, loop=True, holdLastFrame=True)
        sequence = dict(durationMs=1000, animationTracks=[track])
        resource = dict(modelAssetId="unused.wmodel", modelPreScale=1)
        load = lambda asset, clips: model
        # 호출 위치 · ObjectColliderTests.test_native_source_out_controls_baked_bone_loop_hold_and_next_clip
        # 전달받은 age 값을 subject.sample_bone 호출에 넘겨 하위 처리를 수행한다.
        def position(age):
            return subject.sample_bone(sequence, resource, "object", age, "b_tip", load)[12]
        for age, expected in ((0, 20), (99, 20), (100, 20), (200, 40), (300, 20), (999, 39.8), (1000, 60)):
            with self.subTest(age=age): self.assertAlmostEqual(expected, position(age))
        track["loop"] = False
        self.assertAlmostEqual(60, position(900))
        track["holdLastFrame"] = False
        self.assertAlmostEqual(20, position(900))
        sequence["animationTracks"].append(dict(track, startMs=500, sourceStartMs=700, sourceEndMs=900))
        self.assertAlmostEqual(70, position(500))
        before = copy.deepcopy(sequence)
        position(550)
        self.assertEqual(before, sequence)

    # unittest가 이 테스트 메서드를 실행한다. subject.ColliderBakeError 예외를 기대하는 경로를 확인한다.
    def test_native_source_out_legacy_and_invalid_range(self):
        channel = SimpleNamespace(bone_index=0, scale_keys=[], rotation_keys=[],
                                  position_keys=[(0, 0, 0, 0), (100, 100, 0, 0)])
        model = SimpleNamespace(skeleton_bones=[SimpleNamespace(name="b_tip", parent=-1,
            transform=subject.matrix())], animations=[SimpleNamespace(name="clip", ticks_per_second=100,
                duration_ticks=100, channels=[channel])])
        track = dict(slotId="object", clipName="clip", sourceStartMs=200, playbackRate=1,
                     loop=True, holdLastFrame=True)
        sequence = dict(durationMs=2000, animationTracks=[track])
        resource = dict(modelAssetId="unused.wmodel", modelPreScale=1)
        load = lambda asset, clips: model
        sample = lambda age: subject.sample_bone(sequence, resource, "object", age, "b_tip", load)
        baseline = [sample(age) for age in (0, 400, 800, 1999, 2000)]
        track["sourceEndMs"] = 0
        self.assertEqual(baseline, [sample(age) for age in (0, 400, 800, 1999, 2000)])
        track["sourceEndMs"] = 1001
        self.assertEqual(100, sample(2000)[12])
        for end in (199, 200, 1002):
            track["sourceEndMs"] = end
            with self.subTest(source_end=end), self.assertRaises(subject.ColliderBakeError): sample(0)

    # unittest가 이 테스트 메서드를 실행한다. subject.ColliderBakeError 예외를 기대하는 경로를 확인한다.
    def test_hook_model_selection_is_reused_only_within_one_bake(self):
        fixture = self.fixture("HOOK_CAPTURE")
        fixture[0]["templates"][0]["colliderTracks"][0]["attachmentBone"] = "b_tip"
        model = SimpleNamespace(skeleton_bones=[SimpleNamespace(name="b_tip", parent=-1,
            transform=subject.matrix(position=(0, 0, 100)))], animations=[])
        calls = []
        # test_hook_model_selection_is_reused_only_within_one_bake에서 subject.bake_windows에 함수로 전달한다. 본문에서 calls 끝에 원소를 추가한다.
        def load(asset, clips):
            calls.append((asset, tuple(clips)))
            return model
        first = subject.bake_windows(*fixture, load)
        self.assertEqual([("unused.wmodel", ())], calls)
        self.assertEqual([10, 0, 1], first[0]["region"]["worldTrack"]["keys"][0]["gripPosition"])
        self.assertEqual(first, subject.bake_windows(*fixture, load))
        self.assertEqual(2, len(calls))
        model.skeleton_bones[0].name = "missing"
        with self.assertRaisesRegex(subject.ColliderBakeError, "absent or ambiguous"):
            subject.bake_windows(*fixture, load)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.matrix 호출 경로를 검사한다.
    def test_shared_snapshot_reuses_poses_without_aliasing_other_sequences(self):
        fixture = self.fixture("HOOK_CAPTURE")
        fixture[0]["templates"][0]["colliderTracks"][0]["attachmentBone"] = "b_tip"
        model = SimpleNamespace(skeleton_bones=[SimpleNamespace(name="b_tip", parent=-1,
            transform=subject.matrix(position=(0, 0, 100)))], animations=[])
        calls = []
        # test_shared_snapshot_reuses_poses_without_aliasing_other_sequences에서 subject.bake_windows에 함수로 전달한다. 본문에서 calls 끝에 원소를 추가한다.
        def load(asset, clips):
            calls.append((asset, tuple(clips)))
            return model
        cache = {}
        with patch.object(subject.wm, "combined_transforms", wraps=subject.wm.combined_transforms) as poses:
            first = subject.bake_windows(*fixture, load, sampling_cache=cache)
            count = poses.call_count
            self.assertGreater(count, 0)
            self.assertEqual(first, subject.bake_windows(*fixture, load, sampling_cache=cache))
            self.assertEqual(count, poses.call_count)
            other = copy.deepcopy(fixture)
            self.assertEqual(first, subject.bake_windows(*other, load, sampling_cache=cache))
            self.assertGreater(poses.call_count, count)
            self.assertEqual(1, len(calls))
            self.assertIs(fixture[0], cache["sequences"][id(fixture[0])])


if __name__=="__main__":unittest.main()
