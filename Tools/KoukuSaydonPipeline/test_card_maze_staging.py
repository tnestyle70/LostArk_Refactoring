import copy
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest import mock

from Tools.KoukuSaydonPipeline import project_kouku_saydon_composition as subject


class CardMazeStagingTests(unittest.TestCase):
    # unittest가 각 테스트 직전에 실행한다. 여기서 float도 호출한다.
    def setUp(self):
        self.logic = dict(logicId="koukusaydon.g1.logic.112", displayName="Entry",
            logicType="TRIGGER", triggerKind="CARD_MAZE_STAGE_PLAYERS",
            playerEntryEffectOccurrenceIds=["P.presentation.2", "P.presentation.1"])
        self.box = dict(startMs=0)
        self.resources = {"fx": dict(kind="EFFECT"), "collider": dict(kind="COLLIDER")}
        self.pattern = dict(presentationOccurrences=[dict(occurrenceId=f"P.presentation.{i}",
            resourceId="fx", startMs=3000+i*100, positionOffset=[float(i), 10., 320.],
            anchorKind="MAP", followBoss=False) for i in (1, 2)])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_resolves_ordered_current_effect_positions_without_mutation(self):
        before = copy.deepcopy(self.pattern)
        self.assertEqual([[2.,10.,320.], [1.,10.,320.]], subject._project_card_maze_entry_positions(
            self.pattern, self.box, self.logic, self.resources))
        self.assertEqual(before, self.pattern)
        self.pattern["presentationOccurrences"][1]["positionOffset"][0] = 4.5
        self.assertEqual(4.5, subject._project_card_maze_entry_positions(
            self.pattern, self.box, self.logic, self.resources)[0][0])

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_definition_bounds_and_unrelated_fields(self):
        self.assertEqual("CARD_MAZE_STAGE_PLAYERS", subject._validate_logic_definition(self.logic, "entry", 113)[1]["kind"])
        for ids in ([], ["same", "same"], [str(i) for i in range(5)], [None], ["../bad"]):
            with self.subTest(ids=ids), self.assertRaises(subject.CompositionError):
                subject._validate_logic_definition(dict(self.logic, playerEntryEffectOccurrenceIds=ids), "entry", 113)
        with self.assertRaises(subject.CompositionError):
            subject._validate_logic_definition(dict(self.logic, teleportPosition=[0,0,0]), "entry", 113)

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_rejects_unresolved_moving_or_non_effect_anchors(self):
        for changes in (dict(resourceId="collider"), dict(anchorKind="BOSS"), dict(bone="head"),
                dict(followBoss=True), dict(worldId="world"), dict(worldOccurrenceId="instance"),
                dict(boneTarget="WEAPON"), dict(worldEmissionIndex=1), dict(logicOccurrenceId="logic"),
                dict(positionOffset=[float("nan"),0,0]), dict(startMs=-1), dict(occurrenceId="other")):
            with self.subTest(changes=changes):
                candidate=copy.deepcopy(self.pattern)
                candidate["presentationOccurrences"][0].update(changes)
                with self.assertRaises(subject.CompositionError):
                    subject._project_card_maze_entry_positions(candidate, self.box, self.logic, self.resources)


class BossMotionKeyTests(unittest.TestCase):
    # 대표 호출 위치 · BossMotionKeyTests.test_sampled_xyz_path_and_legacy_constant_height
    # 카드 미로 배치의 1초 이동을 시작·중간·끝 위치와 yaw 각도로 구성해 재배치 검사용 키 트랙을 만든다.
    def fixture(self):
        return dict(startMs=0,endMs=1000,startPosition=[1.,10.,3.],endPosition=[4.,6.,5.],
            yawDegrees=216.5,keys=[dict(timeMs=0,position=[1.,10.,3.]),
                dict(timeMs=500,position=[2.,9.,4.]),dict(timeMs=1000,position=[4.,6.,5.])])

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_sampled_xyz_path_and_legacy_constant_height(self):
        motion=self.fixture(); before=copy.deepcopy(motion)
        subject._validate_boss_motion(motion,1000,"test")
        self.assertEqual(before,motion)
        motion.pop("keys")
        with self.assertRaises(subject.CompositionError):subject._validate_boss_motion(motion,1000,"test")
        motion["endPosition"][1]=10
        subject._validate_boss_motion(motion,1000,"test")

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_rejects_invalid_key_order_count_endpoints_and_coordinates(self):
        changes=(lambda m:m.update(keys=[]),lambda m:m.update(keys=m["keys"][:1]),
            lambda m:m["keys"][0].update(timeMs=1),lambda m:m["keys"][-1].update(timeMs=999),
            lambda m:m["keys"][1].update(timeMs=0),lambda m:m["keys"][1].update(timeMs=1001),
            lambda m:m["keys"][1].update(timeMs=1.5),lambda m:m["keys"][1].update(position=[1,2]),
            lambda m:m["keys"][1].update(position=[1,2,float("inf")]),
            lambda m:m["keys"][0].update(position=[0,0,0]),lambda m:m["keys"][-1].update(position=[0,0,0]),
            lambda m:m["keys"][1].update(yawDegrees=90))
        for change in changes:
            with self.subTest(change=change):
                motion=self.fixture();change(motion)
                with self.assertRaises(subject.CompositionError):subject._validate_boss_motion(motion,1000,"test")


class BossAnimationDonorTests(unittest.TestCase):
    # 대표 호출 위치 · BossAnimationDonorTests.test_rejects_map_donor_before_reading_its_model
    # pattern, catalog, models, calls, root, load 값을 이 순서의 튜플로 돌려준다.
    def fixture(self):
        profile="MN_RPCZ_00"; gate="GATE2"
        placement, archetype=subject.GATE_TARGETS[(gate,profile)]
        pattern=dict(patternId="P",actorProfileId=profile,gateId=gate,targetBossPlacementId=placement)
        body=subject.REFERENCE_MODEL_ASSET_IDS[profile]+".wmodel"
        catalog=dict(bosses=[dict(archetypeId=archetype, bodyModel=body,
            animationSetId="Character/Test/Donor.wmodel",bodyModelPreScale=.01)])
        bone=SimpleNamespace(name="b_root",parent=-1,transform=subject.wmodel_pose.affine_matrix((1,1,1),(0,0,0,1),(0,0,0)))
        # 호출 위치 · BossAnimationDonorTests.fixture
        # 이 단계에서 SimpleNamespace에 전달하고 그 결과를 반환한다.
        def model(name):
            return SimpleNamespace(skeleton_bones=[copy.deepcopy(bone)],animations=[
                SimpleNamespace(name=name,duration_ticks=1000.,ticks_per_second=1000.,channels=[])])
        models={body:model("base"),"Character/Test/Donor.wmodel":model("donor")}
        calls=[]
        root=Path(".").resolve(); resources=root/"Client/Bin/Resources"
        # 본문에서 calls 끝에 원소를 추가한다.
        # 함수 참조 · 이 파일의 BossAnimationDonorTests.fixture에서 이 함수 값을 사용한다.
        def load(path, cache, clips=None):
            calls.append((str(path.relative_to(resources)).replace("\\","/"),clips))
            return models[calls[-1][0]]
        return pattern,catalog,models,calls,root,load

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject._load_bone_bake_actor 호출 경로를 검사한다.
    def test_append_preserves_base_and_samples_donor_keys_from_donor_file(self):
        pattern,catalog,models,calls,root,load=self.fixture()
        with mock.patch.object(subject,"load_json",return_value=catalog), mock.patch.object(subject,"_load_bake_model",side_effect=load):
            actor=subject._load_bone_bake_actor(pattern,root,{})
            self.assertEqual(["base","donor"],[c.name for c in actor["body"].animations])
            self.assertEqual(["base"],[c.name for c in models[catalog["bosses"][0]["bodyModel"]].animations])
            subject._sample_bone_bake_pose(actor,"body","donor",.25,local_only=True)
            self.assertEqual(("Character/Test/Donor.wmodel",{"donor"}),calls[-1])

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_rejects_wrong_skeleton_duplicate_names_and_path_escape(self):
        for mode in ("skeleton","duplicate","escape"):
            pattern,catalog,models,calls,root,load=self.fixture()
            if mode=="skeleton":models["Character/Test/Donor.wmodel"].skeleton_bones[0].name="different"
            if mode=="duplicate":models["Character/Test/Donor.wmodel"].animations[0].name="base"
            if mode=="escape":catalog["bosses"][0]["animationSetId"]="../Donor.wmodel"
            with self.subTest(mode=mode), mock.patch.object(subject,"load_json",return_value=catalog), mock.patch.object(subject,"_load_bake_model",side_effect=load):
                with self.assertRaises(subject.CompositionError):subject._load_bone_bake_actor(pattern,root,{})


    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_rejects_map_donor_before_reading_its_model(self):
        pattern,catalog,models,calls,root,load=self.fixture()
        catalog["bosses"][0]["animationSetId"]="Map/Test/Donor.wmodel"
        with mock.patch.object(subject,"load_json",return_value=catalog), mock.patch.object(subject,"_load_bake_model",side_effect=load):
            with self.assertRaisesRegex(subject.CompositionError,"Character/\\*.wmodel"):
                subject._load_bone_bake_actor(pattern,root,{})
        self.assertEqual([catalog["bosses"][0]["bodyModel"]],[asset for asset,_ in calls])

    # unittest가 이 테스트 메서드를 실행한다. subject.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_rejects_wrong_model_prefix_and_exact_extension_for_every_part(self):
        for field in ("bodyModel","weaponModel","animationSetId"):
            for asset in ("Map/Test/Donor.wmodel", "character/Test/Donor.wmodel",
                    "Character/Test/Donor.WMODEL", "Character/Test/Donor.wmodel.bak"):
                pattern,catalog,models,calls,root,load=self.fixture()
                catalog["bosses"][0][field]=asset
                with self.subTest(field=field,asset=asset), mock.patch.object(subject,"load_json",return_value=catalog), mock.patch.object(subject,"_load_bake_model",side_effect=load):
                    with self.assertRaises(subject.CompositionError):
                        subject._load_bone_bake_actor(pattern,root,{})
                self.assertNotIn(asset,[called for called,_ in calls])


if __name__ == "__main__":
    unittest.main()
