"""실제 분할·결합 함수에 임시 저작본과 실패 입력을 넣는다. 제품 데이터에는 쓰지 않는다."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from catalog import assemble, export, validate_overlay, ROOT
from documents import Changes, encoded, parse
from effects import prepare
from maps import CINEMATICS, class_selection, read_json


class CharacterSelectTest(unittest.TestCase):
    def test_backgrounds_match_movie_and_default(self):
        camera = read_json(ROOT / 'Data' / CINEMATICS)
        selection = class_selection(camera)
        self.assertEqual(list(selection['backgrounds']), ['워로드', '창술사', '도화가', '가디언나이트', '차원술사'])
        self.assertEqual(selection['backgrounds']['가디언나이트'], 'Maps/ClassSelect10/Map.json')
        self.assertEqual(len(set(selection['backgrounds'].values())), 5)
        for path in selection['backgrounds'].values():
            self.assertTrue((ROOT / 'Data' / path).is_file(), path)

    def test_conflicting_or_duplicate_movie(self):
        camera = read_json(ROOT / 'Data' / CINEMATICS)
        warrior = next(row for row in camera['scenes'] if row['classId'] == 'WARLORD')
        warrior['backgroundAreaId'] = 'LV_LOBBY_CLASSSELECT_SL03'
        with self.assertRaises(ValueError):
            class_selection(camera)
        warrior['backgroundAreaId'] = 'LV_LOBBY_CLASSSELECT_SL01'
        camera['scenes'].append(warrior)
        with self.assertRaises(ValueError):
            class_selection(camera)


class CatalogTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.data = Path(temporary.name) / 'Data'
        self.data.mkdir()
        self.source = 'Titles/HonorTitles.json'
        self.original = {'schema': 'fixture', 'titles': [
            {'titleId': 30001, 'name': '루테란의 수호자', 'enabled': True},
            {'titleId': 30002, 'name': '베른의 기사', 'enabled': False}]}
        self.spec = {'Titles': [(self.source, 'titles', 'titleId', lambda r: 'Titles/' + str(r['titleId']))]}
        self.write(self.source, self.original)
        changes = Changes(self.data)
        export(changes, self.spec)
        changes.commit()

    def write(self, name, doc):
        path = self.data / name
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_bytes(encoded(doc))

    def run_mode(self, mode):
        changes = Changes(self.data)
        assemble(changes, self.spec, mode)
        if mode == 'save':
            changes.commit()
        return changes

    def test_separate_fields_and_reordered_aggregate(self):
        self.write('Titles/30001.json', {**self.original['titles'][0], 'name': '새 이름'})
        self.original['titles'][0]['enabled'] = False
        self.original['titles'].reverse()
        self.write(self.source, self.original)
        with self.assertRaises(ValueError):
            self.run_mode('ready')
        self.run_mode('save')
        self.run_mode('check')
        titles = parse((self.data / self.source).read_bytes())['titles']
        self.assertEqual([30002, 30001], [item['titleId'] for item in titles])
        self.assertEqual({'titleId': 30001, 'name': '새 이름', 'enabled': False}, titles[1])
        self.assertFalse(self.run_mode('save').after)

    def test_conflict_and_bad_fields(self):
        for change in ({'titleId': 30001}, {'titleId': 30002, 'name': 'x', 'enabled': False},
                       {'titleId': 30001, 'name': 1, 'enabled': False},
                       {'titleId': 30001, 'name': 'x', 'enabled': 1}):
            self.write('Titles/30001.json', change)
            with self.assertRaises(ValueError):
                self.run_mode('save')
        self.write('Titles/30001.json', {**self.original['titles'][0], 'name': '분리'})
        self.original['titles'][0]['name'] = '도구'
        self.write(self.source, self.original)
        with self.assertRaisesRegex(ValueError, '동일 필드'):
            self.run_mode('save')
        self.assertEqual(self.original, parse((self.data / self.source).read_bytes()))

    def test_invalid_input_and_rollback(self):
        changes = Changes(self.data)
        for path in ('../invalid.json', '/missing.json', 'C:/Data/example.json'):
            with self.assertRaises(ValueError):
                changes.path(path)
        with self.assertRaises(ValueError):
            parse(b'{"name":0,"name":1}')
        changes.replace(self.source, b'{}')
        changes.replace('Titles/30002.json', b'{}')
        atomic = changes.atomic

        def fault(name, raw, expected):
            if name == 'Titles/30002.json':
                raise OSError('replace failure')
            atomic(name, raw, expected)

        with patch.object(changes, 'atomic', fault), self.assertRaises(OSError):
            changes.commit()
        self.run_mode('check')
        self.write('Titles/30002.json', {'titleId': 30002, 'name': '외부 변경'})
        with self.assertRaisesRegex(ValueError, '동시 변경'):
            changes.commit()

    def test_real_effect_and_item_overlays(self):
        changes = Changes(ROOT / 'Data')
        prepare(changes, 'check')
        group = 'Effects/Boss/Valtan/axe.json'
        original = changes.read(group)
        original['elements'][0]['localTransform']['translation'][0] += 0.125
        changes.before[group] = encoded(original)
        _, pending, _ = prepare(changes, 'validate')
        self.assertEqual(1, len(pending))
        source = next(iter(pending))
        child = parse(changes.after[source])['children'][0]
        self.assertEqual(child['childId'], changes.read(source)['children'][0]['childId'])
        item = 'Items/ItemCatalog.json'
        items = changes.read(item)
        items['items'][0]['displayName'] += ' 검증'
        changes.replace(item, encoded(items))
        validate_overlay(changes, pending | {item})
        # 후보만 검증한다. 실제 제품 폴더의 commit은 호출하지 않는다.
        self.assertNotEqual(changes.after[source], (ROOT / 'Data' / source).read_bytes())


    @unittest.skipUnless(os.name == 'nt', 'Windows PowerShell publisher')
    def test_item_save_and_publish(self):
        """실제 스크립트를 사본에서 실행해 저장 거부, 양쪽 소비자의 결과와 재검사를 확인한다."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)

            def copy(path):
                destination = root / path
                destination.parent.mkdir(exist_ok=True, parents=True)
                shutil.copyfile(ROOT / path, destination)

            for folder in ('Tools/ReadableData', 'Tools/GameplayPipeline'):
                for script in (ROOT / folder).glob('*.ps1'):
                    copy(script.relative_to(ROOT))
            for script in (ROOT / 'Tools/ReadableData').glob('*.py'):
                copy(script.relative_to(ROOT))
            for path in ('Tools/Build/PipelinePython.ps1', 'Tools/ValtanPipeline/ValtanCanonicalWriterAdmission.psm1',
                         'Data/Actors/CharacterCatalog.json', 'Data/Actors/VehicleCatalog.json',
                         'Data/Balance/PlayerSkills.json', 'Data/Items/ItemCatalog.json',
                         'Data/Titles/HonorTitles.json', 'Data/Vehicles/VehicleProfiles.json'):
                copy(path)
            for domain in ('Titles', 'Items', 'Vehicles'):
                catalog = f'Data/Catalog/{domain}.json'
                copy(catalog)
                copy(f'Data/Catalog/_internal/{domain}.json')
                for section in parse((root / catalog).read_bytes())['sections']:
                    for path in section['files'].values():
                        copy('Data/' + path)

            def run(script, args, expected_success=True):
                command = f"$ErrorActionPreference = 'Stop'; & ./{script}.ps1 {args}"
                result = subprocess.run(['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass',
                                         '-Command', command], cwd=root, capture_output=True,
                                        creationflags=subprocess.CREATE_NO_WINDOW)
                self.assertEqual(expected_success, result.returncode == 0, result.stderr[-1800:])

            owner = 'Tools/ReadableData/Invoke-Catalog'
            publisher = 'Tools/GameplayPipeline/Publish-ItemCatalog'
            scopes = ' -Domains Titles,Items,Vehicles'
            run(owner, '-Mode Check' + scopes)
            file = root / 'Data/Items/Use/POTION_HP_SMALL.json'
            item = parse(file.read_bytes())
            item['displayName'] += ' TEST'
            item['healPercent'] = 16 if item['healPercent'] != 16 else 15
            file.write_bytes(encoded(item))
            title_file = next((root / 'Data/Titles/Entries').glob('30001_*.json'))
            title = parse(title_file.read_bytes())
            title['name'] += ' TEST'
            title_file.write_bytes(encoded(title))
            product = root / 'Server/Bin/DataFiles/Items/Items.bootstrap'
            run(publisher, '-Mode Publish', False)
            self.assertFalse(product.exists())
            run(owner, '-Mode Save' + scopes)
            run(owner, '-Mode Check' + scopes)
            run(publisher, '-Mode Publish')
            run(publisher, '-Mode CheckPublished')
            row = f"ITEM\tPOTION_HP_SMALL\t{item['maxStack']}\t{item['healPercent']}\t"
            self.assertIn(row.encode(), product.read_bytes())
            self.assertIn(b'TEST', (root / 'Data/Items/ItemCatalog.json').read_bytes())
            self.assertIn(b'TEST', (root / 'Data/Titles/HonorTitles.json').read_bytes())


if __name__ == '__main__':
    unittest.main()
