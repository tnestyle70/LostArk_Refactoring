"""측정 경계·누락 표시·기준선 비교가 잘못된 구조 결론을 만들지 않는지 확인한다."""
from pathlib import Path
import tempfile
import unittest

from cpp_source_domains import cpp_structure_functions, cpp_class_member_candidates
from measure_cpp_structure import build_report, compare_reports, measure_file, source_paths


class FunctionMetricTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. functions[0]['lines']의 기댓값은 6이다.
    def test_literals_comments_and_nested_lambda_do_not_become_functions(self):
        source = '''// void Fake() { m_wrong++; }
void Owner::Run()
{
    const char* text = R"tag(void Other() { m_wrong; })tag";
    auto fn = [this]() { if (m_ready) { m_count++; } };
    fn();
}
int Owner::Get() const { return m_count; }
'''
        functions, diagnostics = cpp_structure_functions(source)
        self.assertEqual([f['name'] for f in functions], ['Owner::Run', 'Owner::Get'])
        self.assertEqual(functions[0]['lines'], 6)
        self.assertEqual(functions[0]['max_brace_depth'], 2)
        self.assertEqual(functions[0]['member_references'], ['m_count', 'm_ready'])
        self.assertFalse(diagnostics)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_declarations_calls_namespace_macros_and_preprocessor_are_not_functions(self):
        source = '''NS_BEGIN(Client)
void Before();
#define INVOKE() Something()
void Owner::Run()
{
    if (Ready()) { Before(); }
}
void Before() {}
NS_END
'''
        functions, _ = cpp_structure_functions(source)
        self.assertEqual([f['name'] for f in functions], ['Owner::Run', 'Before'])

    # unittest가 이 테스트 메서드를 실행한다. functions[0]['start_line']의 기댓값은 1이다.
    def test_multiline_parameters_and_overloads_keep_distinct_signatures(self):
        source = '''int Owner::Read(
    int n,
    const char* text = "{ }")
{
    return m_value + n;
}
int Owner::Read(float n) { return m_value; }
'''
        functions, _ = cpp_structure_functions(source)
        self.assertEqual(len(functions), 2)
        self.assertNotEqual(functions[0]['signature'], functions[1]['signature'])
        self.assertEqual(functions[0]['start_line'], 1)
        self.assertEqual(functions[0]['end_line'], 6)

    # unittest가 이 테스트 메서드를 실행한다. functions의 거짓 값을 기대한다.
    def test_ambiguous_constructor_initializer_is_reported_not_tiny_function(self):
        functions, diagnostics = cpp_structure_functions('Owner::Owner() : m_value{} {}\n')
        self.assertFalse(functions)
        self.assertEqual(diagnostics[0]['name'], 'Owner::Owner')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_direct_member_candidates_exclude_nested_type_and_method_body(self):
        source = '''class Owner final
{
    int m_count = 0;
    bool m_ready{};
    struct Nested { int m_nested; };
    void Work() { external.m_other++; }
    std::function<void(int)> m_callback;
    void Set(int value);
};'''
        classes = cpp_class_member_candidates(source)
        self.assertEqual(classes[0]['member_candidates'], ['m_callback', 'm_count', 'm_ready'])

    # unittest가 이 테스트 메서드를 실행한다.
    def test_enum_class_is_not_a_class_member_inventory(self):
        self.assertFalse(cpp_class_member_candidates('enum class State { Ready, Busy };'))

    # unittest가 이 테스트 메서드를 실행한다.
    def test_packed_declarators_and_initializer_references_are_distinguished(self):
        source = 'class Owner { int m_a=0,m_b=Read(m_other, 1),m_c=0; };'
        self.assertEqual(cpp_class_member_candidates(source)[0]['member_candidates'], ['m_a', 'm_b', 'm_c'])

    # unittest가 이 테스트 메서드를 실행한다.
    def test_method_arguments_and_m_prefixed_method_are_not_data_members(self):
        source = 'class Owner { void Set(int m_argument); int m_get() const; int m_data; };'
        self.assertEqual(cpp_class_member_candidates(source)[0]['member_candidates'], ['m_data'])


class ReportTests(unittest.TestCase):
    # unittest가 각 테스트 직전에 실행한다. 여기서 tempfile.TemporaryDirectory도 호출한다.
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()
        self.private = self.root / 'Client/Private'
        self.private.mkdir(parents=True)
        (self.root / 'Client/Public').mkdir()

    # unittest가 각 테스트 종료 후에 실행한다. 여기서 self.temp.cleanup도 호출한다.
    def tearDown(self):
        self.temp.cleanup()

    # 대표 호출 위치 · ReportTests.test_known_vendored_public_headers_are_excluded
    # path 경로에 텍스트를 기록한다.
    def make_source(self, text):
        path = self.private / 'MainApp.cpp'
        path.write_text(text, encoding='utf-8')
        return path

    # 대표 호출 위치 · ReportTests.test_member_use_is_per_definition_not_occurrence
    # 이 단계에서 build_report에 전달하고 그 결과를 반환한다.
    def report(self):
        return build_report(self.root, ['Client'], [])

    # unittest가 이 테스트 메서드를 실행한다. change['delta']['lines']의 기댓값은 6이다.
    def test_line_increase_is_reported_and_same_baseline_is_stable(self):
        self.make_source('void CMainApp::Run() { m_value++; }\n')
        before = self.report()
        self.assertFalse(compare_reports(before, before)['changed_functions'])
        self.make_source('void CMainApp::Run()\n{\n    if (m_ready)\n    {\n        m_value++;\n    }\n}\n')
        delta = compare_reports(before, self.report())
        change = delta['changed_functions'][0]
        self.assertEqual(change['delta']['lines'], 6)
        self.assertEqual(change['delta']['max_brace_depth'], 1)
        self.assertEqual(change['delta']['member_reference_count'], 1)
        self.assertIn('report-only', delta['policy'])

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_scope_and_algorithm_mismatch_are_not_comparable(self):
        self.make_source('void F() {}\n')
        before = self.report()
        for field in ('scope', 'algorithm', 'schema'):
            after = dict(before, **{field: 'different'})
            with self.subTest(field=field), self.assertRaises(ValueError):
                compare_reports(before, after)

    # unittest가 이 테스트 메서드를 실행한다. FileNotFoundError 예외를 기대하는 경로를 확인한다.
    def test_missing_or_empty_scope_cannot_be_a_successful_baseline(self):
        with self.assertRaises(FileNotFoundError):
            build_report(self.root, ['Engine'], [])
        with self.assertRaisesRegex(ValueError, 'empty baseline'):
            self.report()
        self.make_source('')
        self.assertEqual(self.report()['summary']['files'], 1)
        self.assertEqual(self.report()['summary']['functions'], 0)

    # unittest가 이 테스트 메서드를 실행한다. report['summary']['functions']의 기댓값은 2이다.
    def test_split_domain_uses_all_registered_units_not_core_contract_exclusions(self):
        self.make_source('void CMainApp::Run() {}\n')
        (self.private / 'MainApp_SequenceViewer.cpp').write_text('void CMainApp::Show() {}\n')
        (self.private / 'MainApp_Unregistered.cpp').write_text('void CMainApp::Unused() {}\n')
        project = self.root / 'Client/Default/Client.vcxproj'
        project.parent.mkdir()
        project.write_text('''<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003"><ItemGroup>
<ClCompile Include="..\\Private\\MainApp.cpp" />
<ClCompile Include="..\\Private\\MainApp_SequenceViewer.cpp" />
</ItemGroup></Project>''')
        report = build_report(self.root, ['Client'], [('Client', 'MainApp')])
        self.assertEqual(report['summary']['functions'], 2)
        self.assertEqual(len(source_paths(self.root, ['Client'], [('Client', 'MainApp')])), 2)

    # unittest가 이 테스트 메서드를 실행한다. record['lines']의 기댓값은 1이다.
    def test_decode_failure_is_visible_and_raw_file_is_not_lost(self):
        path = self.make_source('')
        path.write_bytes(b'\xff\xff\xff\n')
        record = measure_file(path, self.root)
        self.assertEqual(record['lines'], 1)
        self.assertEqual(record['bytes'], 4)
        self.assertEqual(record['diagnostics'][0]['kind'], 'file_not_fully_measured')

    # unittest가 이 테스트 메서드를 실행한다.
    def test_member_use_is_per_definition_not_occurrence(self):
        self.make_source('void CMainApp::Run() { m_count++; m_count++; }\n')
        (self.root / 'Client/Public/MainApp.h').write_text('class CMainApp { int m_count; int m_unused; };')
        cls = self.report()['classes'][0]
        self.assertEqual(cls['member_function_counts'], {'m_count': 1, 'm_unused': 0})

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 vendor.write_text 호출 경로를 검사한다.
    def test_known_vendored_public_headers_are_excluded(self):
        self.make_source('void F() {}')
        vendor = self.root / 'Engine/Public/Assimp/Vector.h'
        vendor.parent.mkdir(parents=True)
        vendor.write_text('class Vendor { int m_internal; };')
        files = source_paths(self.root, ['Client', 'Engine'], [])
        self.assertNotIn(vendor, files)

    # unittest가 이 테스트 메서드를 실행한다. delta['changed_functions'][0]['occurrence']의 기댓값은 1이다.
    def test_duplicate_branch_signature_is_not_overwritten(self):
        self.make_source('#ifdef FIRST\nvoid F() {}\n#else\nvoid F() {}\n#endif\n')
        before = self.report()
        self.make_source('#ifdef FIRST\nvoid F() {\n X();\n}\n#else\nvoid F() {}\n#endif\n')
        delta = compare_reports(before, self.report())
        self.assertEqual(len(delta['changed_functions']), 1)
        self.assertEqual(delta['changed_functions'][0]['occurrence'], 1)


if __name__ == '__main__':
    unittest.main()
