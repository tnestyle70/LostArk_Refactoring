#!/usr/bin/env python3
"""Battle Patterns가 기존 저장·선택 계약 안에서만 역할을 바꾸는 회귀 검증."""
import copy
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'Tools/ValtanPipeline'))
sys.path.insert(0, str(ROOT))
import valtan_tuning_pipeline as p


class BattlePatternsTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 p.read_json도 호출한다.
    @classmethod
    def setUpClass(cls):
        cls.docs = {path: p.read_json(ROOT / path) for path in
                    [p.GAMEPLAY_AUTHORING_REL, p.PRESENTATION_AUTHORING_REL, p.WORLD_SET_REL,
                     p.COMBAT_AUTHORING_REL, p.BOSS_PROFILES_REL, p.DAMAGE_REL, p.LEGACY_REL]}
        cls.master = p.join_v2_authoring(cls.docs[p.GAMEPLAY_AUTHORING_REL], cls.docs[p.PRESENTATION_AUTHORING_REL],
                                        cls.docs[p.WORLD_SET_REL], cls.docs[p.COMBAT_AUTHORING_REL])

    # 대표 호출 위치 · BattlePatternsTests.test_same_hp_order_is_preserved
    # 현재 decisionModel의 선택 집합과 HP 선택 창에서 SET_BATTLE_PATTERNS 편집 입력을 만든다.
    def operation(self):
        decision = self.master['decisionModel']
        return dict(op='SET_BATTLE_PATTERNS',
                    selectionSets=[{k: copy.deepcopy(row[k]) for k in ['selectionSetId', 'patternIds']} for row in decision['selectionSets']],
                    selectionWindows=[{k: row[k] for k in ['windowId', 'maximumHealthBarInclusive', 'minimumHealthBarExclusive']} for row in decision['selectionWindows']],
                    mechanics=[dict(mechanicId=row['mechanicId'], patternId=row['patternId'], healthBar=row['trigger']['healthBar'], triggerOrder=row['triggerOrder']) for row in decision['mechanics']])

    # 대표 호출 위치 · BattlePatternsTests.test_same_hp_order_is_preserved
    # 원래 master를 복사해 둔 상태에서 연산 하나를 담은 draft patch를 적용하고 편집 결과를 검사한다.
    def apply(self, operation):
        before = copy.deepcopy(self.master)
        patch = dict(schema=p.DRAFT_PATCH_SCHEMA, formatVersion=1, sourceRevision='a' * 64, operations=[operation])
        try:
            result = p.apply_draft_patch(self.master, self.docs[p.BOSS_PROFILES_REL], self.docs[p.DAMAGE_REL],
                    patch, 'a' * 64, self.docs[p.WORLD_SET_REL], self.docs[p.COMBAT_AUTHORING_REL],
                    repository_root=ROOT, require_runtime_resources=False)[0]
        finally:
            self.assertEqual(before, self.master, 'caller source changed')
        return result

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 ids.append 호출 경로를 검사한다.
    def test_reorder_and_duplicate_preserve_pattern_bodies(self):
        operation = self.operation()
        ids = operation['selectionSets'][0]['patternIds']
        ids[0], ids[1] = ids[1], ids[0]
        ids.append(ids[0])
        result = self.apply(operation)
        self.assertEqual(self.master['patterns'], result['patterns'])
        self.assertEqual(ids, p._compile_rotations(result, self.docs[p.LEGACY_REL])[0]['patternIds'])
        self.assertEqual(self.master['decisionModel']['scriptedSequence'], result['decisionModel']['scriptedSequence'])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 p.split_v2_authoring 호출 경로를 검사한다.
    def test_unchanged_configuration_is_exact_and_split_join_roundtrips(self):
        result = self.apply(self.operation())
        self.assertEqual(self.master, result)
        gameplay, presentation = p.split_v2_authoring(result, self.docs[p.WORLD_SET_REL], self.docs[p.COMBAT_AUTHORING_REL])
        self.assertEqual(result, p.join_v2_authoring(gameplay, presentation, self.docs[p.WORLD_SET_REL], self.docs[p.COMBAT_AUTHORING_REL]))

    # unittest가 이 테스트 메서드를 실행한다.
    def test_same_hp_order_is_preserved(self):
        operation = self.operation()
        operation['mechanics'].append(dict(mechanicId='mechanic.battle.VALTAN_THREE', patternId='VALTAN_THREE', healthBar=105, triggerOrder=2))
        result = self.apply(operation)
        mechanics = [row for row in result['decisionModel']['mechanics'] if row['trigger']['healthBar'] == 105]
        self.assertEqual(['VALTAN_SIX_PIZZA_106', 'VALTAN_THREE'], [row['patternId'] for row in mechanics])
        operation['mechanics'][2]['triggerOrder'] = 2
        operation['mechanics'][-1]['triggerOrder'] = 1
        result = self.apply(operation)
        mechanics = [row for row in result['decisionModel']['mechanics'] if row['trigger']['healthBar'] == 105]
        self.assertEqual(['VALTAN_THREE', 'VALTAN_SIX_PIZZA_106'], [row['patternId'] for row in mechanics])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 p.compile_pattern_product 호출 경로를 검사한다.
    def test_saved_manual_pattern_can_become_repeat_and_return_to_manual(self):
        operation = self.operation()
        operation['selectionSets'][2]['patternIds'].append('VALTAN_THREE')
        result = self.apply(operation)
        pattern = next(row for row in result['patterns'] if row['patternId'] == 'VALTAN_THREE')
        self.assertEqual('NORMAL', p.compile_pattern_product(result, pattern)['selectionMode'])
        old_master = self.master
        self.master = result
        try:
            reverse = self.operation()
            reverse['selectionSets'][2]['patternIds'].remove('VALTAN_THREE')
            restored = self.apply(reverse)
            row = next(row for row in restored['decisionModel']['manualAuditions'] if row['patternId'] == 'VALTAN_THREE')
            self.assertEqual('three', row['sourceChainId'])
        finally:
            self.master = old_master

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 p.compile_pattern_product 호출 경로를 검사한다.
    def test_repeat_can_become_hp_then_dormant(self):
        operation = self.operation()
        for row in operation['selectionSets']:
            row['patternIds'] = [pid for pid in row['patternIds'] if pid != 'VALTAN_CROSS']
        operation['mechanics'].append(dict(mechanicId='mechanic.valtan.battle.cross', patternId='VALTAN_CROSS', healthBar=120, triggerOrder=1))
        result = self.apply(operation)
        pattern = next(row for row in result['patterns'] if row['patternId'] == 'VALTAN_CROSS')
        product = p.compile_pattern_product(result, pattern)
        self.assertEqual(('HEALTH_BAR', 120), (product['selectionMode'], product['triggerHealthBar']))
        old_master = self.master
        self.master = result
        try:
            remove = self.operation()
            remove['mechanics'] = [row for row in remove['mechanics'] if row['patternId'] != 'VALTAN_CROSS']
            result = self.apply(remove)
            pattern = next(row for row in result['patterns'] if row['patternId'] == 'VALTAN_CROSS')
            self.assertEqual('AUDITION_ONLY', p.compile_pattern_product(result, pattern)['selectionMode'])
        finally:
            self.master = old_master

    # unittest가 이 테스트 메서드를 실행한다.
    def test_hp_boundary_updates_adjacent_bands(self):
        operation = self.operation()
        operation['mechanics'][0]['healthBar'] = 125
        for window in operation['selectionWindows']:
            for key in ['minimumHealthBarExclusive', 'maximumHealthBarInclusive']:
                if window[key] == 130:
                    window[key] = 125
        result = self.apply(operation)
        self.assertEqual(125, result['decisionModel']['mechanics'][0]['trigger']['healthBar'])

    # 대표 호출 위치 · BattlePatternsTests.test_arena_phase_boundary_moves_atomically_and_compiles_original_stage
    # mechanic['healthBar']에 health_bar 값을 기록한다.
    def move_phase_boundary(self, operation, pattern_id, health_bar):
        mechanic = next(row for row in operation['mechanics'] if row['patternId'] == pattern_id)
        previous_bar = mechanic['healthBar']
        mechanic['healthBar'] = health_bar
        phases = {row['windowId']: row['gameplayPhase'] for row in self.master['decisionModel']['selectionWindows']}
        for window in operation['selectionWindows']:
            if phases[window['windowId']] == 3:
                continue
            for key in ['minimumHealthBarExclusive', 'maximumHealthBarInclusive']:
                if window[key] == previous_bar:
                    window[key] = health_bar

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 p.compile_pattern_product 호출 경로를 검사한다.
    def test_arena_phase_boundary_moves_atomically_and_compiles_original_stage(self):
        for health_bar in (110, 120):
            with self.subTest(health_bar=health_bar):
                operation = self.operation()
                self.move_phase_boundary(operation, 'VALTAN_ARENA_BREAK_109', health_bar)
                result = self.apply(operation)
                self.assertEqual(self.master['patterns'], result['patterns'])
                decision = result['decisionModel']
                old = self.master['decisionModel']
                self.assertEqual([row['windowId'] for row in old['selectionWindows']],
                                 [row['windowId'] for row in decision['selectionWindows']])
                phase1 = [row for row in decision['selectionWindows'] if row['gameplayPhase'] == 1]
                phase2 = [row for row in decision['selectionWindows'] if row['gameplayPhase'] == 2]
                self.assertEqual(health_bar, phase1[-1]['minimumHealthBarExclusive'])
                self.assertEqual(health_bar, phase2[0]['maximumHealthBarInclusive'])
                original = next(row for row in self.master['patterns'] if row['patternId'] == 'VALTAN_ARENA_BREAK_109')
                product = p.compile_pattern_product(result, original)
                self.assertEqual(('HEALTH_BAR', health_bar), (product['selectionMode'], product['triggerHealthBar']))
                self.assertEqual(p.compile_pattern_product(self.master, original)['stages'], product['stages'])
                rotations = p._compile_rotations(result, self.docs[p.LEGACY_REL])
                self.assertEqual(health_bar, next(row for row in rotations if row['rotationId'] == phase1[-1]['compatibilityRotationId'])['toHealthBar'])
                self.assertEqual(health_bar, next(row for row in rotations if row['rotationId'] == phase2[0]['compatibilityRotationId'])['fromHealthBar'])
                gameplay, presentation = p.split_v2_authoring(result, self.docs[p.WORLD_SET_REL], self.docs[p.COMBAT_AUTHORING_REL])
                self.assertEqual(result, p.join_v2_authoring(gameplay, presentation, self.docs[p.WORLD_SET_REL], self.docs[p.COMBAT_AUTHORING_REL]))

    # unittest가 이 테스트 메서드를 실행한다. p.PipelineError 예외를 기대하는 경로를 확인한다.
    def test_phase_boundary_partial_edits_required_identity_and_fixed_reset_rejected(self):
        cases = {}
        operation = self.operation()
        self.move_phase_boundary(operation, 'VALTAN_ARENA_BREAK_109', 120)
        old_windows = {row['windowId']: row for row in self.operation()['selectionWindows']}
        for side in ('minimumHealthBarExclusive', 'maximumHealthBarInclusive'):
            partial = copy.deepcopy(operation)
            for window in partial['selectionWindows']:
                window[side] = old_windows[window['windowId']][side]
            cases['unmoved ' + side] = partial
        partial = copy.deepcopy(operation)
        partial['selectionWindows'] = self.operation()['selectionWindows']
        cases['mechanic only'] = partial
        for health_bar in (105, 130):
            invalid = self.operation()
            self.move_phase_boundary(invalid, 'VALTAN_ARENA_BREAK_109', health_bar)
            cases['collapsed neighbor ' + str(health_bar)] = invalid
        invalid = self.operation()
        invalid['mechanics'] = [row for row in invalid['mechanics'] if row['patternId'] != 'VALTAN_ARENA_BREAK_109']
        cases['removed arena mechanic'] = invalid
        invalid = self.operation()
        next(row for row in invalid['mechanics'] if row['patternId'] == 'VALTAN_ARENA_BREAK_109')['mechanicId'] = 'mechanic.replaced.arena'
        cases['replaced required identity'] = invalid
        invalid = self.operation()
        self.move_phase_boundary(invalid, 'VALTAN_STRUGGLING', 16)
        cases['moved final transition'] = invalid
        invalid = self.operation()
        invalid['selectionWindows'][-1]['maximumHealthBarInclusive'] -= 1
        cases['ghost reset HP'] = invalid
        invalid = self.operation()
        invalid['selectionWindows'][-1]['minimumHealthBarExclusive'] = 1
        cases['ghost final HP'] = invalid
        for name, value in cases.items():
            with self.subTest(name=name):
                with self.assertRaises(p.PipelineError):
                    self.apply(value)

    # unittest가 이 테스트 메서드를 실행한다. p.PipelineError 예외를 기대하는 경로를 확인한다.
    def test_required_phase_mechanic_cannot_disappear(self):
        operation = self.operation()
        operation['mechanics'] = [row for row in operation['mechanics'] if row['patternId'] != 'VALTAN_STRUGGLING']
        with self.assertRaises(p.PipelineError): self.apply(operation)

    # unittest가 이 테스트 메서드를 실행한다. p.PipelineError 예외를 기대하는 경로를 확인한다.
    def test_empty_band_unknown_id_overlap_and_duplicate_trigger_rejected(self):
        cases = []
        op = self.operation(); op['selectionSets'][0]['patternIds'] = []; cases.append(op)
        op = self.operation(); op['selectionSets'][0]['patternIds'][0] = 'VALTAN_UNKNOWN'; cases.append(op)
        op = self.operation(); op['selectionSets'][0]['patternIds'].append('VALTAN_FLOOR_WIPE_130'); cases.append(op)
        op = self.operation(); op['mechanics'][2]['healthBar'] = 130; cases.append(op)
        for operation in cases:
            with self.subTest(operation=cases.index(operation)):
                with self.assertRaises(p.PipelineError): self.apply(operation)

    # unittest가 이 테스트 메서드를 실행한다. p.PipelineError 예외를 기대하는 경로를 확인한다.
    def test_followup_only_pattern_cannot_become_automatic(self):
        operation = self.operation()
        operation['selectionSets'][2]['patternIds'].append('VALTAN_GROGGY_FOLLOWUP')
        with self.assertRaises(p.PipelineError): self.apply(operation)


if __name__ == '__main__':
    unittest.main(verbosity=2)
