from __future__ import annotations

import copy
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import unittest

import build_portable as builder


class PortableCheckTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 time.time_ns도 호출한다.
    @classmethod
    def setUpClass(cls):
        cls.base = builder.OUTPUT_ROOT / ('tests-' + str(time.time_ns()))
        cls.base.mkdir(parents=True)
        cls.launcher = builder.compile_launcher(cls.base / 'compiler', 120)

    # unittest가 각 테스트 직전에 실행한다. 여기서 self.root.mkdir도 호출한다.
    # path 경로에 바이트를 기록한다.
    def setUp(self):
        self.root = self.base / ('한글 공백 bundle ' + self._testMethodName)
        self.root.mkdir()
        shutil.copy2(self.launcher, self.root / 'LostArk.exe')
        self.resources = self.base / ('external-' + self._testMethodName)
        for name in ('Fonts', 'Character', 'Deploy', 'Effect', 'Map', 'Sound', 'UI'):
            (self.resources / name).mkdir(parents=True)
        for name in ('Client/Default', 'Server/Default'):
            (self.root / name).mkdir(parents=True)
        files = {
            'Client/Bin/Release/Client.exe': b'fixture-not-executable',
            'Client/Bin/Release/Engine.dll': b'fixture-not-library',
            'Server/Bin/Release/Server.exe': b'fixture-not-executable',
            'Client/Bin/Release/vcruntime140.dll': b'fixture-not-library',
            'Server/Bin/Release/vcruntime140.dll': b'fixture-not-library',
            'Data/Effects/EffectCatalog.json': b'{}',
            'Data/KoukuSaydon/KoukuSaydonComposition.json': b'{"revision":7}',
            'Data/Encounters/KoukuSaydon/KoukuSaydonEncounter.json': b'{"sourceRevision":7}',
            'Data/Animation/Authored/KoukuSaydon/KoukuSaydon.patternbindings.json': b'{"sourceRevision":7}',
            'Data/Compositions/Sequences/KoukuSaydonSequenceComposition.json': b'{"revision":8}',
            'Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap': (
                'KOUKUSAYDONPRODUCTREVISION\tENCOUNTER_KOUKUSAYDON_G1\tBOSS\t7\n' +
                ''.join('RAIDGATE\tENCOUNTER_KOUKUSAYDON_G1\t%s\tx\tx\t8\n' % g for g in ('GATE1','GATE2','GATE3','BINGO'))).encode(),
        }
        rows = []
        for relative, content in files.items():
            path = self.root / relative; path.parent.mkdir(parents=True, exist_ok=True); path.write_bytes(content)
            rows.append(dict(path=relative, bytes=len(content), sha256=builder.digest(path)))
        self.manifest = dict(schema='lostark.portable-runtime-bundle', formatVersion=1, configuration='Release', protocol=120,
                             serverEndpoint=builder.HOST + ':7777', resourcePolicy='external-only-no-install',
                             dataRevisions=dict(sourceRevision=7, sequenceRevision=8), files=rows)

    # 대표 호출 위치 · PortableCheckTests.test_bundle_resources_are_preferred_for_first_configuration (resources에 self.root 전달)
    # 외부 프로그램을 실행한다. 명령과 인자는 command에서 가져온다.
    def check(self, expected, resources=None, package_only=False, environment=None):
        builder.write(self.root / 'bundle-manifest.json', self.manifest)
        receipt = self.base / (self._testMethodName + '.json')
        command = [str(self.root / 'LostArk.exe')]
        command += ['--check-package', str(receipt)] if package_only else ['--check', str(resources or self.resources), str(receipt)]
        result = subprocess.run(command, timeout=30, env=environment)
        self.assertEqual(result.returncode, 0 if expected == 'PASS' else 1)
        observed = builder.read(receipt)
        self.assertEqual(observed['status'], expected)
        self.assertFalse(observed['clientStarted']); self.assertFalse(observed['serverStarted'])
        return observed

    # unittest가 이 테스트 메서드를 실행한다. result['configured']의 거짓 값을 기대한다.
    def test_valid_nonlaunch_unicode_portable_without_repository(self):
        result = self.check('PASS')
        self.assertEqual(Path(result['projectDataRoot']), self.root / 'Data')
        self.assertEqual(Path(result['resourceRoot']), self.resources)
        self.assertFalse(result['configured'])
        self.assertIsNone(result['serverEndpoint'])
        self.assertIsNone(result['clientServerHost'])
        self.assertFalse((self.root / 'launcher-settings.json').exists())

    # 대표 호출 위치 · PortableCheckTests.test_explicit_loopback_is_accepted
    # document의 보관 값을 갱신한다.
    def settings(self, host='192.168.1.42', **changes):
        document = dict(schema='lostark.portable-launcher-settings', formatVersion=1,
                        serverHost=host, resourceRoot=str(self.resources))
        document.update(changes)
        builder.write(self.root / 'launcher-settings.json', document)
        return document

    # unittest가 이 테스트 메서드를 실행한다. result['clientServerHost']의 기댓값은 '10.20.30.40'이다.
    def test_configured_lan_endpoint_is_used_and_inherited_host_is_replaced(self):
        self.settings('10.20.30.40')
        environment = os.environ.copy()
        environment['LOSTARK_SERVER_HOST'] = '192.0.2.9'
        result = self.check('PASS', environment=environment)
        self.assertTrue(result['configured'])
        self.assertEqual(result['serverEndpoint'], '10.20.30.40:7777')
        self.assertEqual(result['clientServerHost'], '10.20.30.40')
        self.assertEqual(result['bundleEndpointContract'], builder.HOST + ':7777')

    # unittest가 이 테스트 메서드를 실행한다. result['configured']의 거짓 값을 기대한다.
    def test_unconfigured_does_not_inherit_or_guess_server_host(self):
        environment = os.environ.copy()
        environment['LOSTARK_SERVER_HOST'] = '127.0.0.1'
        result = self.check('PASS', package_only=True, environment=environment)
        self.assertFalse(result['configured'])
        self.assertIsNone(result['serverEndpoint'])
        self.assertIsNone(result['clientServerHost'])

    # unittest가 이 테스트 메서드를 실행한다. result['startServer']의 거짓 값을 기대한다.
    def test_explicit_loopback_is_accepted(self):
        self.settings('127.0.0.1')
        result = self.check('PASS')
        self.assertEqual(result['serverEndpoint'], '127.0.0.1:7777')
        self.assertFalse(result['startServer'])

    # unittest가 이 테스트 메서드를 실행한다. result['clientServerHost']의 기댓값은 '127.0.0.1'이다.
    def test_v2_host_role_does_not_launch_or_probe_during_check(self):
        # 실제 실행할 수 없는 EXE fixture에서도 --check는 역할/입력 검사로 끝나야 한다.
        self.settings('127.0.0.1', formatVersion=2, startServer=True)
        before = (self.root / 'launcher-settings.json').read_bytes()
        result = self.check('PASS')
        self.assertTrue(result['startServer'])
        self.assertEqual(result['clientServerHost'], '127.0.0.1')
        self.assertEqual(Path(result['configuredResourceRoot']), self.resources)
        self.assertFalse((self.root / 'launcher-server-start.lock').exists())
        self.assertEqual((self.root / 'launcher-settings.json').read_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. result['clientServerHost']의 기댓값은 '10.20.30.40'이다.
    def test_v2_participant_uses_remote_host_without_local_server(self):
        self.settings('10.20.30.40', formatVersion=2, startServer=False)
        result = self.check('PASS')
        self.assertFalse(result['startServer'])
        self.assertEqual(result['clientServerHost'], '10.20.30.40')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_invalid_host_role_settings_are_rejected(self):
        for host, changes in (
            ('10.20.30.40', dict(formatVersion=2, startServer=True)),
            ('127.0.0.1', dict(formatVersion=2, startServer='true')),
            ('127.0.0.1', dict(formatVersion=2, startServer=1)),
            ('127.0.0.1', dict(formatVersion=1, startServer=True)),
        ):
            with self.subTest(host=host, changes=changes):
                self.settings(host, **changes)
                self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. result['resourcePolicy']의 기댓값은 'bundled-resources-no-install'이다.
    def test_bundle_resources_are_preferred_for_first_configuration(self):
        packaged = self.root / 'Resources'
        shutil.copytree(self.resources, packaged)
        self.manifest['resourcePolicy'] = 'bundled-resources-no-install'
        self.manifest['resourceTransfer'] = dict(files=0, bytes=0)
        result = self.check('PASS', resources=self.root)
        self.assertEqual(Path(result['resourceRoot']), packaged)
        self.assertEqual(Path(result['defaultResourceRoot']), packaged)
        self.assertEqual(result['resourcePolicy'], 'bundled-resources-no-install')
        self.assertFalse(result['configured'])

    # unittest가 이 테스트 메서드를 실행한다.
    def test_unknown_resource_policy_is_rejected(self):
        self.manifest['resourcePolicy'] = 'unverified-install'
        self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 path.read_bytes 호출 경로를 검사한다.
    def test_noncanonical_or_nonunicast_hosts_are_rejected_without_overwrite(self):
        for host in ('', 'localhost', '127.1', '127.0.0.2', '192.168.001.5', '192.168.1.10:7777',
                     '0.0.0.0', '0.1.2.3', '224.0.0.1', '255.255.255.255', '192.168.1.255',
                     '256.1.2.3', ' 10.20.30.40', '10.20.30.40 ', '1.2.3.-4', '1.2.3.４'):
            with self.subTest(host=host):
                self.settings(host)
                path = self.root / 'launcher-settings.json'
                before = path.read_bytes()
                self.check('FAIL')
                self.assertEqual(path.read_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 path.write_bytes 호출 경로를 검사한다.
    def test_malformed_settings_are_rejected_and_preserved(self):
        path = self.root / 'launcher-settings.json'
        for content in (b'{broken', b'null', b'[]', b'\xff', b' ' * (16 * 1024 + 1)):
            with self.subTest(content=content[:12]):
                path.write_bytes(content)
                observed = self.check('FAIL', package_only=True)
                self.assertIn('Configure.cmd', observed['error'])
                self.assertEqual(path.read_bytes(), content)
        for changes in ({'formatVersion': 2}, {'formatVersion': True}, {'schema': 'unknown'},
                        {'resourceRoot': 'relative/Resources'}, {'unexpected': 'field'}):
            with self.subTest(changes=changes):
                self.settings(**changes)
                self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_inherited_server_data_override_is_replaced_by_bundle_root(self):
        environment = os.environ.copy()
        environment['LOSTARK_SERVER_DATA_ROOT'] = str(self.base / 'unrelated-old-server')
        result = self.check('PASS', package_only=True, environment=environment)
        self.assertEqual(Path(result['serverDataRoot']), self.root / 'Server/Bin/DataFiles')
        self.assertEqual(Path(result['projectDataRoot']), self.root / 'Data')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_server_preflight_needs_no_resources(self):
        self.check('PASS', package_only=True)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_hash_tampering_rejected(self):
        (self.root / 'Client/Bin/Release/Client.exe').write_bytes(b'altered')
        self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_wrong_protocol_rejected(self):
        self.manifest['protocol'] = 106
        self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_wrong_endpoint_rejected(self):
        self.manifest['serverEndpoint'] = '192.0.2.12:7777'
        self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_missing_resource_folder_rejected(self):
        self.check('FAIL', resources=self.base / 'missing')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_mixed_product_revision_rejected(self):
        self.manifest['dataRevisions']['sourceRevision'] = 9
        self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_path_escape_rejected(self):
        self.manifest['files'][0]['path'] = '../escaped.exe'
        self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_duplicate_path_rejected(self):
        self.manifest['files'].append(copy.deepcopy(self.manifest['files'][0]))
        self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_required_manifest_file_cannot_be_omitted(self):
        self.manifest['files'] = [r for r in self.manifest['files'] if r['path'] != 'Client/Bin/Release/Engine.dll']
        self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 path.write_text 호출 경로를 검사한다.
    def test_published_sequence_mismatch_even_with_updated_hash_is_rejected(self):
        path = self.root / 'Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap'
        path.write_text(path.read_text().replace('\tx\tx\t8', '\tx\tx\t9'), encoding='utf-8')
        row = next(r for r in self.manifest['files'] if r['path'].endswith('Gameplay.bootstrap'))
        row.update(bytes=path.stat().st_size, sha256=builder.digest(path))
        self.check('FAIL')

    # 대표 호출 위치 · PortableCheckTests.test_numeric_generation_mismatch_rejected
    # bootstrap 경로에 텍스트를 기록한다.
    def numeric_save(self):
        source = self.root / 'Data/Balance/PlayerProfiles.json'
        source.parent.mkdir(parents=True, exist_ok=True); builder.write(source, {'hp':100})
        self.manifest['files'].append(dict(path='Data/Balance/PlayerProfiles.json',bytes=source.stat().st_size,sha256=builder.digest(source)))
        builder.write(source, {'hp':250})
        bootstrap = self.root / 'Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap'
        bootstrap.write_text(bootstrap.read_text()+'PLAYER\tLANCE_MASTER\t250\n',encoding='utf-8')
        active = bootstrap.parent / 'NumericBalance.active.json'
        builder.write(active,dict(schema='lostark.numeric-balance-active',parentGameplayRevision='a'*64,
            bootstrapContentSha256=builder.digest(bootstrap),numericRevision='b'*64,nonNumericRowsSha256='c'*64))
        saved=dict(schema='lostark.numeric-balance-save',numericRevision='b'*64,bootstrapContentSha256=builder.digest(bootstrap),
            files=[dict(path=p.relative_to(self.root).as_posix(),sha256=builder.digest(p)) for p in (source,bootstrap,active)])
        receipt=bootstrap.parent/'BalanceNumeric.save.receipt.json';builder.write(receipt,saved)
        return source,active,receipt,saved

    # unittest가 이 테스트 메서드를 실행한다.
    def test_native_numeric_save_validates_without_reinstall(self):
        self.numeric_save();self.check('PASS')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 binary.write_bytes 호출 경로를 검사한다.
    def test_numeric_receipt_cannot_override_executable(self):
        source,active,receipt,saved=self.numeric_save()
        binary=self.root/'Client/Bin/Release/Client.exe';binary.write_bytes(b'altered')
        saved['files'].append(dict(path='Client/Bin/Release/Client.exe',sha256=builder.digest(binary)))
        builder.write(receipt,saved);self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 builder.write 호출 경로를 검사한다.
    def test_numeric_saved_source_tampering_rejected(self):
        source,active,receipt,saved=self.numeric_save();builder.write(source,{'hp':999});self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 builder.read 호출 경로를 검사한다.
    def test_numeric_generation_mismatch_rejected(self):
        source,active,receipt,saved=self.numeric_save();doc=builder.read(active);doc['numericRevision']='d'*64
        builder.write(active,doc)
        next(r for r in saved['files'] if r['path'].endswith('NumericBalance.active.json'))['sha256']=builder.digest(active)
        builder.write(receipt,saved);self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 builder.write 호출 경로를 검사한다.
    def test_numeric_receipt_missing_active_generation_rejected(self):
        source,active,receipt,saved=self.numeric_save();saved['files']=saved['files'][:1]
        builder.write(receipt,saved);self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 receipt.rename 호출 경로를 검사한다.
    def test_changed_authoring_without_numeric_receipt_rejected(self):
        source,active,receipt,saved=self.numeric_save();receipt.rename(receipt.with_suffix('.fixture-backup'));self.check('FAIL')


class ClosureTests(unittest.TestCase):
    # 대표 호출 위치 · ClosureTests.test_packaged_effect_element_names_use_native_byte_limit
    # payload 바이트로 SHA-256 계산을 시작한다.
    def valtan_generation_fixture(self, root, artifacts=None):
        gameplay = root / 'Server/Bin/DataFiles/Gameplay'
        directory = gameplay / 'ValtanPresentationGenerations'
        directory.mkdir(parents=True)
        payload = (json.dumps(dict(schema='lostark.valtan-presentation-generation',
                                   formatVersion=1, artifacts=artifacts or [])) + '\n').encode()
        generation_id = hashlib.sha256(payload).hexdigest()
        active = directory / (generation_id + '.json')
        active.write_bytes(payload)
        bootstrap = gameplay / 'Gameplay.bootstrap'
        bootstrap.write_text('LOSTARK_GAMEPLAY_BOOTSTRAP\t38\t1\n'
                             'PATTERNPRESENTATIONGENERATION\tENCOUNTER_VALTAN\t'
                             + generation_id + '\n', encoding='utf-8')
        return bootstrap, active

    # unittest가 이 테스트 메서드를 실행한다. files에서 'Data/Animation/Reference/active-only.json'의 존재를 확인한다.
    def test_only_active_valtan_generation_and_its_references_are_collected(self):
        root = builder.OUTPUT_ROOT / ('valtan-closure-' + str(time.time_ns()))
        for relative in [*('Client/Bin/Release/' + n for n in builder.MODULES), 'Server/Bin/Release/Server.exe', 'Client/Bin/Release/Shader.cso']:
            path = root / relative; path.parent.mkdir(parents=True, exist_ok=True); path.write_bytes(b'fixture')
        docs = {
            'Data/Effects/EffectCatalog.json': {},
            'Data/Animation/Reference/active-only.json': {},
            'Data/Animation/Reference/inactive-only.json': {},
            'Server/Bin/DataFiles/Gameplay/other-runtime.json': {},
        }
        for relative, document in docs.items():
            path = root / relative; path.parent.mkdir(parents=True, exist_ok=True); builder.write(path, document)
        bootstrap, active = self.valtan_generation_fixture(root, [dict(path='Data/Animation/Reference/active-only.json')])
        inactive = active.parent / ('a' * 64 + '.json')
        builder.write(inactive, dict(artifacts=[dict(path='Data/Animation/Reference/inactive-only.json')]))
        broken = active.parent / ('b' * 64 + '.json')
        broken.write_bytes(b'inactive invalid JSON must not be parsed')
        before = {path: path.read_bytes() for path in (bootstrap, active, inactive, broken)}
        files, _ = builder.collect(root)
        generations = [path for path in files.values() if path.parent == active.parent]
        self.assertEqual(generations, [active])
        self.assertIn(bootstrap.relative_to(root).as_posix(), files)
        self.assertIn('Server/Bin/DataFiles/Gameplay/other-runtime.json', files)
        self.assertIn('Data/Animation/Reference/active-only.json', files)
        self.assertNotIn('Data/Animation/Reference/inactive-only.json', files)
        self.assertEqual(before, {path: path.read_bytes() for path in before})

    # unittest가 이 테스트 메서드를 실행한다. AssertionError 예외를 기대하는 경로를 확인한다.
    def test_valtan_generation_rejects_invalid_missing_or_mismatched_active_input(self):
        root = builder.OUTPUT_ROOT / ('valtan-admission-' + str(time.time_ns()))
        bootstrap, active = self.valtan_generation_fixture(root)
        valid = bootstrap.read_text(encoding='utf-8')
        row = valid.splitlines()[1]
        for payload in ('LOSTARK_GAMEPLAY_BOOTSTRAP\t38\t0\n',
                        valid + row + '\n',
                        valid.replace('ENCOUNTER_VALTAN', 'ENCOUNTER_OTHER'),
                        valid.replace(active.stem, '0' * 64),
                        valid.replace(active.stem, '../escape'),
                        valid.replace(active.stem, 'c' * 64)):
            with self.subTest(payload=payload):
                bootstrap.write_text(payload, encoding='utf-8')
                with self.assertRaisesRegex(AssertionError, '[Vv]altan presentation generation'):
                    builder.collect(root)
        bootstrap.write_text(valid.replace(active.stem, active.stem.upper()), encoding='utf-8')
        self.assertEqual(builder.active_valtan_presentation_generation(root), active)
        active.write_bytes(b'changed descriptor')
        with self.assertRaisesRegex(AssertionError, 'generation hash mismatch'):
            builder.collect(root)

    # unittest가 이 테스트 메서드를 실행한다. RuntimeError 예외를 기대하는 경로를 확인한다.
    def test_packaged_effect_element_names_use_native_byte_limit(self):
        root = builder.OUTPUT_ROOT / ('effect-labels-' + str(time.time_ns()))
        for relative in [*('Client/Bin/Release/' + n for n in builder.MODULES), 'Server/Bin/Release/Server.exe', 'Client/Bin/Release/Shader.cso']:
            path = root / relative; path.parent.mkdir(parents=True, exist_ok=True); path.write_bytes(b'fixture')
        self.valtan_generation_fixture(root)
        effect = root / 'Data/Effects/Authored/effect.test.labels.effect.json'
        effect.parent.mkdir(parents=True)
        builder.write(root / 'Data/Effects/EffectCatalog.json', {'effects': [{'authoringPath': 'Effects/Authored/' + effect.name}]})
        document = dict(schema='lostark.effect-authoring', version=13,
                        displayName='Top-level label is permitted to exceed the element label byte limit.',
                        elements=[dict(id='label.one', displayName='가' * 21 + 'a')])
        builder.write(effect, document)
        self.assertIn(effect.relative_to(root).as_posix(), builder.collect(root)[0])
        document['elements'][0]['displayName'] += 'b'
        builder.write(effect, document)
        with self.assertRaisesRegex(RuntimeError, r'Element.*65 bytes'):
            builder.collect(root)

    # unittest가 이 테스트 메서드를 실행한다. files에서 'Data/UI/ServerSelect/new.json'의 존재를 확인한다.
    def test_current_domain_new_source_literal_and_recursive_reference(self):
        root = builder.OUTPUT_ROOT / ('closure-' + str(time.time_ns()))
        for relative in [*('Client/Bin/Release/' + n for n in builder.MODULES), 'Server/Bin/Release/Server.exe', 'Client/Bin/Release/Shader.cso']:
            path = root / relative; path.parent.mkdir(parents=True, exist_ok=True); path.write_bytes(b'fixture')
        docs = {
            'Data/Effects/EffectCatalog.json': {'effects': [{'authoringPath': 'Data/Effects/Authored/new.json'}]},
            'Data/Effects/Authored/new.json': {'linked': 'Data/Animation/Reference/linked.json'},
            'Data/Animation/Reference/linked.json': {},
            'Data/Animation/Reference/unconsumed.json': {},
            'Data/UI/ServerSelect/new.json': {},
            'Data/Maps/Authoring/AREA/new.camerashots.json': {},
        }
        for relative, document in docs.items():
            path = root / relative; path.parent.mkdir(parents=True, exist_ok=True); builder.write(path, document)
        self.valtan_generation_fixture(root)
        source = root / 'Client/Private/new.cpp'; source.parent.mkdir(parents=True)
        source.write_text('Load("Maps/Authoring/AREA/new.camerashots.json");', encoding='utf-8')
        files, reasons = builder.collect(root)
        self.assertIn('Data/UI/ServerSelect/new.json', files)
        self.assertIn('Data/Animation/Reference/linked.json', files)
        self.assertIn('Data/Maps/Authoring/AREA/new.camerashots.json', files)
        self.assertNotIn('Data/Animation/Reference/unconsumed.json', files)


class DebugPortableCheckTests(unittest.TestCase):
    """The Debug launcher validates a separate manifest without touching Release bytes or settings."""
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 time.time_ns도 호출한다.
    @classmethod
    def setUpClass(cls):
        cls.base = builder.OUTPUT_ROOT / ('debug-tests-' + str(time.time_ns()))
        cls.base.mkdir(parents=True)
        cls.release_launcher = builder.compile_launcher(cls.base / 'release-compiler', 134)
        cls.debug_launcher = builder.compile_launcher(cls.base / 'debug-compiler', 134, configuration='Debug')

    # unittest가 각 테스트 직전에 실행한다. 여기서 PortableCheckTests도 호출한다.
    # target 경로에 바이트를 기록한다.
    def setUp(self):
        self.fixture = PortableCheckTests('test_valid_nonlaunch_unicode_portable_without_repository')
        self.fixture.base = self.base
        self.fixture.launcher = self.release_launcher
        self.fixture._testMethodName = self._testMethodName
        self.fixture.setUp()
        self.root = self.fixture.root
        self.manifest = copy.deepcopy(self.fixture.manifest)
        self.manifest['protocol'] = 134
        builder.write(self.root / 'bundle-manifest.json', self.manifest)
        self.manifest['configuration'] = 'Debug'
        for row in self.manifest['files']:
            if '/Bin/Release/' in row['path']:
                source = self.root / row['path']
                row['path'] = row['path'].replace('/Bin/Release/', '/Bin/Debug/')
                target = self.root / row['path']; target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source, target)
        self.manifest['files'] = [row for row in self.manifest['files'] if not row['path'].endswith('/vcruntime140.dll')]
        for module in ('Client', 'Server'):
            for library in ('msvcp140d.dll', 'vcruntime140d.dll', 'vcruntime140_1d.dll', 'ucrtbased.dll'):
                relative = module + '/Bin/Debug/' + library
                target = self.root / relative; target.write_bytes(b'fixture-debug-crt-not-library')
                self.manifest['files'].append(dict(path=relative,bytes=target.stat().st_size,sha256=builder.digest(target)))
        shutil.copy2(self.debug_launcher, self.root / 'LostArk-Debug.exe')
        self.release_before = {p: p.read_bytes() for p in self.root.rglob('*') if p.is_file() and
                               ('/Bin/Release/' in p.as_posix() or p.name in ('LostArk.exe','bundle-manifest.json'))}

    # 대표 호출 위치 · DebugPortableCheckTests.test_protocol_mismatch_is_rejected
    # path 경로에서 바이트를 읽어 입력으로 사용한다.
    def check(self, expected='PASS', environment=None, launcher='LostArk-Debug.exe'):
        builder.write(self.root / 'bundle-debug-manifest.json', self.manifest)
        receipt = self.root / (launcher + '.check.json')
        result = subprocess.run([str(self.root / launcher), '--check-package', str(receipt)],timeout=30,env=environment)
        self.assertEqual(result.returncode,0 if expected=='PASS' else 1)
        observed=builder.read(receipt)
        self.assertEqual(observed['status'],expected)
        self.assertFalse(observed['clientStarted']);self.assertFalse(observed['serverStarted'])
        for path, original in self.release_before.items():self.assertEqual(path.read_bytes(),original)
        return observed

    # unittest가 이 테스트 메서드를 실행한다. observed['configuration']의 기댓값은 'Debug'이다.
    def test_debug_paths_shared_data_and_no_process_launch(self):
        observed=self.check()
        self.assertEqual(observed['configuration'],'Debug')
        self.assertEqual(observed['manifest'],'bundle-debug-manifest.json')
        self.assertEqual(Path(observed['clientExecutable']),self.root/'Client/Bin/Debug/Client.exe')
        self.assertEqual(Path(observed['serverExecutable']),self.root/'Server/Bin/Debug/Server.exe')
        self.assertEqual(Path(observed['projectDataRoot']),self.root/'Data')
        self.assertEqual(Path(observed['serverDataRoot']),self.root/'Server/Bin/DataFiles')
        self.assertEqual(Path(observed['clientWorkingDirectory']),self.root/'Client/Default')
        self.assertEqual(Path(observed['serverWorkingDirectory']),self.root/'Server/Default')

    # unittest가 이 테스트 메서드를 실행한다. observed['configuration']의 기댓값은 'Release'이다.
    def test_release_launcher_still_reads_its_original_manifest(self):
        self.manifest['configuration']='broken-debug-package'
        observed=self.check(launcher='LostArk.exe')
        self.assertEqual(observed['configuration'],'Release')
        self.assertEqual(Path(observed['clientExecutable']),self.root/'Client/Bin/Release/Client.exe')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_debug_launcher_rejects_release_configuration(self):
        self.manifest['configuration']='Release';self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 copy.deepcopy 호출 경로를 검사한다.
    def test_each_debug_crt_is_required_for_each_executable(self):
        complete=copy.deepcopy(self.manifest['files'])
        for module in ('Client','Server'):
            for library in ('msvcp140d.dll','vcruntime140d.dll','vcruntime140_1d.dll','ucrtbased.dll'):
                relative=module+'/Bin/Debug/'+library
                with self.subTest(path=relative):
                    self.manifest['files']=[r for r in complete if r['path']!=relative]
                    self.check('FAIL')
        self.manifest['files']=complete

    # unittest가 이 테스트 메서드를 실행한다.
    def test_debug_executable_tampering_is_rejected(self):
        (self.root/'Client/Bin/Debug/Client.exe').write_bytes(b'tampered');self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. observed['clientServerHost']의 기댓값은 '10.20.30.40'이다.
    def test_shared_settings_are_preserved_and_override_inherited_environment(self):
        self.fixture.settings('10.20.30.40')
        settings=self.root/'launcher-settings.json';before=settings.read_bytes()
        environment=os.environ.copy();environment['LOSTARK_SERVER_HOST']='192.0.2.9'
        environment['LOSTARK_SERVER_DATA_ROOT']='Z:/unrelated'
        observed=self.check(environment=environment)
        self.assertEqual(observed['serverEndpoint'],'10.20.30.40:7777')
        self.assertEqual(observed['clientServerHost'],'10.20.30.40')
        self.assertEqual(settings.read_bytes(),before)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_same_root_bundled_resources_are_preferred(self):
        shutil.copytree(self.fixture.resources,self.root/'Resources')
        observed=self.check()
        self.assertEqual(Path(observed['defaultResourceRoot']),self.root/'Resources')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_protocol_mismatch_is_rejected(self):
        self.manifest['protocol']=133;self.check('FAIL')

    # unittest가 이 테스트 메서드를 실행한다. AssertionError 예외를 기대하는 경로를 확인한다.
    def test_unknown_configuration_is_rejected_before_compile(self):
        with self.assertRaisesRegex(AssertionError,'configuration'):
            builder.compile_launcher(self.base/'invalid-compiler',134,configuration='Other')


if __name__ == '__main__':
    unittest.main(verbosity=2)
