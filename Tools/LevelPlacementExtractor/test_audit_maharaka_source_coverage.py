"""Inventory is evidence, never blanket admission of every source export."""
import unittest
import audit_maharaka_source_coverage as subject


# 대표 호출 위치 · SourceCoverageTests.test_duplicate_references_are_rejected
# 반환 사전에는 value 항목이 들어간다.
def prop(value):
    return {'value': value}


class SourceCoverageTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_worldinfo_closure_excludes_orphan_streaming_objects(self):
        objects = [dict(packageIndex=1, className='worldinfo', properties={'streaminglevels': prop([2])}),
                   dict(packageIndex=2, className='eflevelstreamingalwaysloaded', properties={'packagename': prop('scene04a')}),
                   dict(packageIndex=3, className='levelstreamingalwaysloaded', properties={'packagename': prop('unreferenced')})]
        self.assertEqual([r['logicalPackage'] for r in subject.referenced_streaming_levels(objects)], ['SCENE04A'])
        objects[0]['properties']['streaminglevels'] = prop([9])
        with self.assertRaises(ValueError):
            subject.referenced_streaming_levels(objects)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_duplicate_references_are_rejected(self):
        with self.assertRaises(ValueError):
            subject.referenced_streaming_levels([dict(packageIndex=1, className='worldinfo', properties={'streaminglevels': prop([2, 2])})])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.compare_material_overrides 호출 경로를 검사한다.
    def test_null_override_is_not_a_missing_material_or_a_match(self):
        overrides = {'slots': [dict(slot=0, packageIndex=0, objectPath=None)]}
        result = subject.compare_material_overrides(overrides, [])
        self.assertEqual(result[0]['status'], 'NULL_OVERRIDE_REQUIRES_PARENT_MATERIAL_RESOLUTION')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.compare_material_overrides 호출 경로를 검사한다.
    def test_slot_and_full_reference_must_both_match(self):
        overrides = {'slots': [dict(slot=0, packageIndex=-4, objectPath='a.mat.wood')]}
        material = dict(materialName='SLOT_000_wood', sourceMaterial='b.mat.wood')
        self.assertEqual(subject.compare_material_overrides(overrides, [material])[0]['status'], 'SOURCE_MATERIAL_DIFFERENCE')
        material['sourceMaterial'] = 'A.MAT.WOOD'
        self.assertEqual(subject.compare_material_overrides(overrides, [material])[0]['status'], 'SOURCE_MATERIAL_REFERENCE_MATCH')
        material['materialName'] = 'SLOT_001_wood'
        self.assertEqual(subject.compare_material_overrides(overrides, [material])[0]['status'], 'SLOT_IDENTITY_UNRESOLVED')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.attachment 호출 경로를 검사한다.
    def test_attachment_retains_bone_and_relative_transform(self):
        data = {'base': prop(83), 'basebonename': prop('bip001'), 'relativelocation': prop({'x': 1}), 'tag': prop('ignored')}
        self.assertEqual(subject.attachment(data), {'base': 83, 'basebonename': 'bip001', 'relativelocation': {'x': 1}})


if __name__ == '__main__':
    unittest.main()
