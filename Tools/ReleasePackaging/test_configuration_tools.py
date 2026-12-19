from __future__ import annotations
import copy
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import unittest

import build_portable as builder
import test_package_tools as package_tests


class ConfigurationTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 time.time_ns도 호출한다.
    # probe 경로에 텍스트를 기록한다.
    @classmethod
    def setUpClass(cls):
        cls.base = builder.OUTPUT_ROOT / ('configuration-tests-' + str(time.time_ns()))
        cls.base.mkdir(parents=True)
        previous = builder.HOST
        try:
            builder.HOST = '203.0.113.9'
            cls.release = builder.compile_launcher(cls.base / 'release-compiler', 134)
            cls.debug = builder.compile_launcher(cls.base / 'debug-compiler', 134, 'Debug')
        finally:
            builder.HOST = previous
        probe = cls.base / 'ConfigurationProbe.cs'
        probe.write_text(r"""using System;
using System.IO;
using System.Reflection;
using System.Diagnostics;
using System.Web.Script.Serialization;
internal static class ConfigurationProbe {
    private static object Call(string name, params object[] args) {
        try { return typeof(PortableLauncher).GetMethod(name, BindingFlags.NonPublic | BindingFlags.Static).Invoke(null,args); }
        catch(TargetInvocationException error) { throw error.InnerException; }
    }
    private static object Field(object value,string name) { return value.GetType().GetField(name,BindingFlags.NonPublic|BindingFlags.Instance).GetValue(value); }
    [STAThread] private static int Main(string[] args) {
        try {
            object result;
            if(args[0] == "route") {
                var manifest=Call("ReadObject","bundle-manifest.json");
                var start=(ProcessStartInfo)Call("ConfigurationStartInfo",args[1],manifest);
                result=new {status="PASS",file=start.FileName,arguments=start.Arguments,cwd=start.WorkingDirectory,shell=start.UseShellExecute};
            } else {
                byte[] original=(byte[])Call("SettingsBytes");
                object settings;
                if(args[0] == "save" || args[0] == "stale") {
                    settings=Call("ConfiguredSettings",args[1],args[2],args[3]=="host");
                    if(args[0]=="stale") File.WriteAllText(Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"launcher-settings.json"),"concurrent-save");
                    Call("SaveSettings",settings,original);
                } else {
                    settings=Call("ReadSettings",new object[]{original});
                    settings=Call("PresetClientSettings",new object[]{settings});
                    Func<string,string> picker=delegate(string initial) { return args[0]=="cancel" ? null : args[1]; };
                    settings=Call("SelectPresetResources",settings,original,picker);
                }
                result=new {status="PASS",cancelled=settings==null,host=settings==null?null:Field(settings,"ServerHost"),
                    resources=settings==null?null:Field(settings,"Resources"),startServer=settings!=null&&(bool)Field(settings,"StartServer")};
            }
            File.WriteAllText(args[4],new JavaScriptSerializer().Serialize(result)); return 0;
        } catch(Exception error) {
            File.WriteAllText(args[4],new JavaScriptSerializer().Serialize(new {status="FAIL",error=error.Message})); return 1;
        }
    }
}""", encoding='utf-8')
        cls.probe_exe = cls.base / 'ConfigurationProbe.exe'
        compiler = Path(os.environ['WINDIR']) / 'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
        subprocess.run([str(compiler), '/nologo', '/target:exe', '/platform:x64', '/optimize+',
                        '/r:System.Windows.Forms.dll', '/r:System.Web.Extensions.dll', '/main:ConfigurationProbe',
                        '/out:' + str(cls.probe_exe), str(builder.SCRIPT_ROOT / 'PortableLauncher.cs'),
                        str(cls.base / 'release-compiler/BundleContract.cs'), str(probe)], check=True)

    # unittest가 각 테스트 직전에 실행한다. 여기서 package_tests.PortableCheckTests도 호출한다.
    # path 경로에 바이트를 기록한다.
    def setUp(self):
        package_tests.PortableCheckTests.base = self.base
        package_tests.PortableCheckTests.launcher = self.release
        self.fixture = package_tests.PortableCheckTests('test_valid_nonlaunch_unicode_portable_without_repository')
        self.fixture._testMethodName = self._testMethodName
        self.fixture.setUp()
        self.root = self.fixture.root
        self.resources = self.fixture.resources
        self.settings_path = self.root / 'launcher-settings.json'
        release = self.fixture.manifest
        release['protocol'] = 134
        release['serverEndpoint'] = '203.0.113.9:7777'
        debug = copy.deepcopy(release)
        debug['configuration'] = 'Debug'
        for row in debug['files']:
            if '/Bin/Release/' in row['path']:
                original = self.root / row['path']
                row['path'] = row['path'].replace('/Bin/Release/', '/Bin/Debug/')
                target = self.root / row['path']; target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(original, target)
        debug['files'] = [row for row in debug['files'] if not row['path'].endswith('/vcruntime140.dll')]
        for module in ('Client', 'Server'):
            for name in ('msvcp140d.dll', 'vcruntime140d.dll', 'vcruntime140_1d.dll', 'ucrtbased.dll'):
                rel = module + '/Bin/Debug/' + name
                path = self.root / rel; path.write_bytes(b'fixture-debug-crt')
                debug['files'].append(dict(path=rel, bytes=path.stat().st_size, sha256=builder.digest(path)))
        shutil.copyfile(self.debug, self.root / 'LostArk-Debug.exe')
        for name in ('LostArk.exe', 'LostArk-Debug.exe'):
            path = self.root / name
            row = dict(path=name, bytes=path.stat().st_size, sha256=builder.digest(path))
            release['files'].append(row); debug['files'].append(dict(row))
        builder.write(self.root / 'bundle-manifest.json', release)
        builder.write(self.root / 'bundle-debug-manifest.json', debug)
        shutil.copyfile(self.probe_exe, self.root / 'ConfigurationProbe.exe')

    # 대표 호출 위치 · ConfigurationTests.test_concurrent_save_is_not_overwritten
    # value['startServer']에 start 값을 기록한다.
    def settings(self, host='10.20.30.40', start=False, version=2, resources=None):
        value = dict(schema='lostark.portable-launcher-settings', formatVersion=version,
                     serverHost=host, resourceRoot=str(resources or self.resources))
        if version == 2:
            value['startServer'] = start
        builder.write(self.settings_path, value)
        return value

    # 대표 호출 위치 · ConfigurationTests.test_saved_v1_manual_ip_remains_compatible
    # 외부 프로그램을 실행한다.
    def check(self, configuration='Release', expected='PASS', environment=None):
        receipt = self.root / ('check-' + configuration + '.json')
        exe = self.root / ('LostArk.exe' if configuration == 'Release' else 'LostArk-Debug.exe')
        result = subprocess.run([str(exe), '--check-package', str(receipt)], timeout=30, env=environment)
        observed = builder.read(receipt)
        self.assertEqual(result.returncode, 0 if expected == 'PASS' else 1, observed)
        self.assertEqual(observed['status'], expected)
        self.assertFalse(observed['clientStarted']); self.assertFalse(observed['serverStarted'])
        self.assertFalse((self.root / 'launcher-server-start.lock').exists())
        return observed

    # 대표 호출 위치 · ConfigurationTests.test_concurrent_save_is_not_overwritten (value에 self.resources 전달)
    # 외부 프로그램을 실행한다.
    def probe(self, mode, value='', host='10.20.30.40', role='participant', expected='PASS'):
        receipt = self.root / 'probe.json'
        result = subprocess.run([str(self.root / 'ConfigurationProbe.exe'), mode, str(value), host, role, str(receipt)], timeout=30)
        observed = builder.read(receipt)
        self.assertEqual(result.returncode, 0 if expected == 'PASS' else 1, observed)
        self.assertEqual(observed['status'], expected)
        return observed

    # unittest가 이 테스트 메서드를 실행한다. result['settingsSource']의 기댓값은 'preset'이다.
    def test_clean_fixed_preset_needs_only_resources_and_no_save(self):
        for configuration in ('Release', 'Debug'):
            result = self.check(configuration)
            self.assertEqual(result['serverEndpoint'], '203.0.113.9:7777')
            self.assertEqual(result['settingsSource'], 'preset')
            self.assertTrue(result['resourceSelectionRequired'])
            self.assertFalse(result['startServer'])
        self.assertFalse(self.settings_path.exists())

    # unittest가 이 테스트 메서드를 실행한다. result['clientServerHost']의 기댓값은 '10.20.30.40'이다.
    def test_saved_manual_ip_overrides_preset_for_both_configurations(self):
        self.settings()
        original = self.settings_path.read_bytes()
        environment = os.environ.copy(); environment['LOSTARK_SERVER_HOST'] = '192.0.2.9'
        for configuration in ('Release', 'Debug'):
            result = self.check(configuration, environment=environment)
            self.assertEqual(result['serverEndpoint'], '10.20.30.40:7777')
            self.assertEqual(result['clientServerHost'], '10.20.30.40')
            self.assertEqual(result['settingsSource'], 'saved')
            self.assertEqual(result['bundleEndpointContract'], '203.0.113.9:7777')
        self.assertEqual(self.settings_path.read_bytes(), original)

    # unittest가 이 테스트 메서드를 실행한다. result['clientServerHost']의 기댓값은 '10.20.30.40'이다.
    def test_saved_v1_manual_ip_remains_compatible(self):
        self.settings(version=1)
        result = self.check()
        self.assertEqual(result['clientServerHost'], '10.20.30.40')
        self.assertFalse(result['startServer'])

    # unittest가 이 테스트 메서드를 실행한다. result['clientServerHost']의 기댓값은 '127.0.0.1'이다.
    def test_host_role_stays_loopback_without_starting_or_probing(self):
        self.settings('127.0.0.1', True)
        for configuration in ('Release', 'Debug'):
            result = self.check(configuration)
            self.assertTrue(result['startServer'])
            self.assertEqual(result['clientServerHost'], '127.0.0.1')
            self.assertIn('/Bin/' + configuration + '/', result['serverExecutable'].replace('\\', '/'))

    # unittest가 이 테스트 메서드를 실행한다. result['host']의 기댓값은 '10.20.30.40'이다.
    def test_missing_resources_reselection_preserves_manual_host(self):
        self.settings(resources=self.root / 'vanished')
        result = self.probe('select', self.resources)
        self.assertEqual(result['host'], '10.20.30.40')
        self.assertFalse(result['startServer'])
        self.assertEqual(builder.read(self.settings_path)['serverHost'], '10.20.30.40')

    # unittest가 이 테스트 메서드를 실행한다. result['host']의 기댓값은 '127.0.0.1'이다.
    def test_missing_resources_reselection_preserves_host_role(self):
        self.settings('127.0.0.1', True, resources=self.root / 'vanished')
        result = self.probe('select', self.resources)
        self.assertEqual(result['host'], '127.0.0.1'); self.assertTrue(result['startServer'])

    # unittest가 이 테스트 메서드를 실행한다. self.settings_path 경로에서 바이트를 읽어 입력으로 사용한다.
    def test_cancel_resource_reselection_preserves_all_settings(self):
        self.settings(resources=self.root / 'vanished'); before = self.settings_path.read_bytes()
        self.assertTrue(self.probe('cancel')['cancelled'])
        self.assertEqual(self.settings_path.read_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. result['host']의 기댓값은 '127.0.0.1'이다.
    def test_explicit_host_checkbox_normalizes_only_own_client(self):
        result = self.probe('save', self.resources, '10.20.30.40', 'host')
        self.assertEqual(result['host'], '127.0.0.1'); self.assertTrue(result['startServer'])
        self.assertEqual(builder.read(self.settings_path)['formatVersion'], 2)

    # unittest가 이 테스트 메서드를 실행한다. result['host']의 기댓값은 '192.168.0.44'이다.
    def test_participant_saves_explicit_server_ip(self):
        result = self.probe('save', self.resources, '192.168.0.44')
        self.assertEqual(result['host'], '192.168.0.44'); self.assertFalse(result['startServer'])

    # unittest가 이 테스트 메서드를 실행한다. self.settings_path 경로에서 바이트를 읽어 입력으로 사용한다.
    def test_bad_participant_ip_does_not_fallback_or_overwrite(self):
        self.settings(); before = self.settings_path.read_bytes()
        for host in ('', 'localhost', '0.0.0.0', '192.168.01.1', '224.0.0.1', '127.1'):
            self.probe('save', self.resources, host, expected='FAIL')
            self.assertEqual(self.settings_path.read_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. result['error'] 안에 'Configuration.cmd'가 있는지 확인한다.
    def test_bad_saved_settings_are_preserved_in_fixed_preset_package(self):
        for data in (b'{broken', b'null', b' ' * 17000):
            self.settings_path.write_bytes(data)
            for configuration in ('Release', 'Debug'):
                result = self.check(configuration, 'FAIL')
                self.assertIn('Configuration.cmd', result['error'])
            self.assertEqual(self.settings_path.read_bytes(), data)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 path.read_bytes 호출 경로를 검사한다.
    def test_explicit_repair_backs_up_malformed_settings(self):
        self.settings_path.write_bytes(b'{broken')
        self.probe('save', self.resources)
        self.assertTrue(any(path.read_bytes() == b'{broken' for path in self.root.glob('launcher-settings.json.*.bak')))
        self.assertEqual(self.check()['clientServerHost'], '10.20.30.40')

    # unittest가 이 테스트 메서드를 실행한다. self.settings_path 경로에서 바이트를 읽어 입력으로 사용한다.
    def test_concurrent_save_is_not_overwritten(self):
        self.settings()
        self.probe('stale', self.resources, expected='FAIL')
        self.assertEqual(self.settings_path.read_bytes(), b'concurrent-save')

    # unittest가 이 테스트 메서드를 실행한다. result['arguments']의 기댓값은 '--configure'이다.
    def test_configuration_routes_to_existing_launcher_configure_only(self):
        for configuration, filename in (('Release', 'LostArk.exe'), ('Debug', 'LostArk-Debug.exe')):
            result = self.probe('route', configuration)
            self.assertEqual(Path(result['file']), self.root / filename)
            self.assertEqual(result['arguments'], '--configure')
            self.assertEqual(Path(result['cwd']), self.root)
            self.assertFalse(result['shell'])
        self.assertFalse(self.settings_path.exists())

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 builder.read 호출 경로를 검사한다.
    def test_configuration_rejects_unlisted_or_changed_launcher(self):
        manifest = builder.read(self.root / 'bundle-manifest.json')
        manifest['files'] = [row for row in manifest['files'] if row['path'] != 'LostArk-Debug.exe']
        builder.write(self.root / 'bundle-manifest.json', manifest)
        self.probe('route', 'Debug', expected='FAIL')
        path = self.root / 'LostArk.exe'; path.write_bytes(b'wrong-launcher')
        self.probe('route', 'Release', expected='FAIL')
        self.assertFalse(self.settings_path.exists())

    # unittest가 이 테스트 메서드를 실행한다.
    def test_configuration_rejects_nonconfiguration_paths(self):
        for value in ('../LostArk.exe', 'Debug --server', 'release', ''):
            self.probe('route', value, expected='FAIL')

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 path.write_bytes 호출 경로를 검사한다.
    def test_external_full_resources_only_and_no_import(self):
        full = self.base / ('external-full-' + self._testMethodName)
        shutil.copytree(self.resources, full / 'Resources')
        for rel in ('Data/foreign.json', 'Server/Bin/DataFiles/Gameplay/BalanceNumeric.save.receipt.json', 'LostArk.exe', 'launcher-settings.json'):
            path = full / rel; path.parent.mkdir(parents=True, exist_ok=True); path.write_bytes(b'foreign-do-not-import')
        before = {str(p): p.read_bytes() for p in full.rglob('*') if p.is_file()}
        result = self.probe('save', full, '10.20.30.40')
        self.assertEqual(Path(result['resources']), full / 'Resources')
        self.assertEqual({str(p): p.read_bytes() for p in full.rglob('*') if p.is_file()}, before)
        self.assertFalse((self.root / 'Data/foreign.json').exists())
        self.assertFalse((self.root / 'Server/Bin/DataFiles/Gameplay/BalanceNumeric.save.receipt.json').exists())


if __name__ == '__main__':
    unittest.main(verbosity=2)
