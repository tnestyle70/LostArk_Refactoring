"""구조 검토용 근사 기준선. 지표 경고는 빌드 실패나 설계 품질 판정이 아니다."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import sys

from cpp_source_domains import (
    cpp_class_member_candidates, cpp_domain_paths, cpp_structure_functions,
    decode_cpp_source,
)

ALGORITHM = 'cpp-source-domains-named-definitions-v1'
PROJECTS = ('Client', 'Engine', 'Server', 'Shared')
EXTENSIONS = frozenset(('.cpp', '.h', '.hpp', '.inl'))
EXCLUDED_DIRECTORIES = ('Engine/Public/Assimp', 'Engine/Public/DirectXTK', 'Engine/Public/Fx11')


# 대표 호출 위치 · build_report
def source_paths(root, projects, domains):
    """물리 source 경로는 중복 없이 세고 split domain은 등록된 전체 CPP를 읽는다."""
    if domains:
        selected = set()
        for project, stem in domains:
            selected.update(cpp_domain_paths(root / project, stem))
            header = root / project / 'Public' / (stem + '.h')
            if header.is_file():
                selected.add(header)
        return sorted(selected)
    excluded = tuple((root / item).resolve() for item in EXCLUDED_DIRECTORIES)
    return sorted({path.resolve() for project in projects
                   for directory in ('Private', 'Public', 'Default')
                   for path in (root / project / directory).rglob('*')
                   if path.is_file() and path.suffix.lower() in EXTENSIONS
                   and not any(path.resolve().is_relative_to(folder) for folder in excluded)})


# 호출 위치 · test_cpp_structure_metrics.py의 ReportTests.test_decode_failure_is_visible_and_raw_file_is_not_lost
# path 경로에서 바이트를 읽어 입력으로 사용한다.
def measure_file(path, root):
    raw = path.read_bytes()
    record = {
        'path': path.relative_to(root).as_posix(),
        'sha256': hashlib.sha256(raw).hexdigest(),
        'bytes': len(raw), 'lines': len(raw.splitlines()),
        'generated_candidate': ('generated' in path.name.lower() or 'Generated' in path.parts
                                or path.name.endswith('_Tables.inl')),
        'functions': [], 'classes': [], 'diagnostics': [],
    }
    try:
        source = decode_cpp_source(raw, path)
        if path.suffix.lower() == '.cpp':
            record['functions'], record['diagnostics'] = cpp_structure_functions(source)
        elif path.suffix.lower() in ('.h', '.hpp'):
            record['classes'] = cpp_class_member_candidates(source)
    except (UnicodeError, ValueError) as error:
        record['diagnostics'].append({'reason': str(error), 'kind': 'file_not_fully_measured'})
    for function in record['functions']:
        function['member_reference_count'] = len(function['member_references'])
    return record


# 호출 위치 · build_report
def class_member_usage(files):
    """호출 빈도가 아니라 class별로 이름이 등장하는 함수 정의의 수를 센다."""
    usage = []
    functions = [(file['path'], fn) for file in files for fn in file['functions']]
    for file in files:
        for cls in file['classes']:
            # namespace가 달라도 같은 짧은 class 이름일 수 있어 파일/owner는 보고서에 남긴다.
            owner = cls['name'] + '::'
            rows = [(path, fn) for path, fn in functions
                    if fn['name'].startswith(owner) or ('::' + owner) in fn['name']]
            names = cls['member_candidates']
            counts = {name: sum(name in fn['member_references'] for _, fn in rows) for name in names}
            usage.append({'class': cls['name'], 'header': file['path'],
                          'declared_member_candidate_count': len(names),
                          'qualified_function_count': len(rows), 'member_function_counts': counts})
    return usage


# 대표 호출 위치 · main
# 입력 검사에서 not paths 조건이 성립하면 ValueError 예외를 발생시킨다.
def build_report(root, projects, domains, review_lines=80, review_depth=3,
                 review_file_lines=1500, review_members=40):
    for project in projects:
        if not (root / project).is_dir():
            raise FileNotFoundError(f'Product project directory is missing: {root / project}')
    paths = source_paths(root, projects, domains)
    if not paths:
        raise ValueError('No source files in the requested scope; refusing an empty baseline')
    files = [measure_file(path, root) for path in paths]
    functions = [fn for file in files for fn in file['functions']]
    report = {
        'schema': 1, 'algorithm': ALGORITHM,
        'scope': {'projects': sorted(projects), 'domains': sorted(':'.join(d) for d in domains),
                  'directories': ['Private', 'Public', 'Default'], 'extensions': sorted(EXTENSIONS),
                  'excluded_directories': list(EXCLUDED_DIRECTORIES)},
        'review_thresholds': {'function_lines': review_lines, 'brace_depth': review_depth,
                              'file_lines': review_file_lines, 'member_candidates': review_members},
        'limitations': [
            'Approximate lexical inspection, not C++ AST, runtime coverage or code quality scoring.',
            'Only named CPP definitions are counted; nested lambdas belong to the containing function.',
            'Macros, operator overloads and complex declarators can be omitted; reported diagnostics are incomplete coverage, not zero complexity.',
            'Brace depth excludes the function body and includes initializer/lambda braces; it is not control-flow nesting.',
            'Preprocessor branches are measured together, not evaluated as Debug or Release.',
            'Member candidates are lexical m_ names in direct class declarations; inheritance and type resolution are not evaluated.',
            'Member use counts are distinct measured function definitions, not execution counts; identical short class names may share matches.',
            'Source declarations are measured at the named declarator line; a preceding multi-line return type is not included.',
            'Generated candidates are identified by Generated paths/names or *_Tables.inl naming, not generator provenance.',
        ],
        'summary': {
            'files': len(files), 'lines': sum(f['lines'] for f in files),
            'cpp_files': sum(f['path'].endswith('.cpp') for f in files),
            'inl_files': sum(f['path'].endswith('.inl') for f in files),
            'inl_lines': sum(f['lines'] for f in files if f['path'].endswith('.inl')),
            'functions': len(functions),
            'generated_candidate_lines': sum(f['lines'] for f in files if f['generated_candidate']),
            'diagnostic_files': sum(bool(f['diagnostics']) for f in files),
            'functions_over_lines': {str(n): sum(fn['lines'] > n for fn in functions) for n in (50, 100, 300, 1000)},
            'functions_at_brace_depth': {str(n): sum(fn['max_brace_depth'] >= n for fn in functions) for n in (4, 8)},
        },
        'review_candidates': [dict(path=file['path'], **fn) for file in files for fn in file['functions']
                              if fn['lines'] > review_lines or fn['max_brace_depth'] >= review_depth],
        'classes': class_member_usage(files), 'files': files,
    }
    report['file_review_candidates'] = [f['path'] for f in files if f['lines'] > review_file_lines]
    report['class_review_candidates'] = [dict(class_name=c['class'], header=c['header'],
                                              member_candidates=c['declared_member_candidate_count'])
                                          for c in report['classes']
                                          if c['declared_member_candidate_count'] > review_members]
    return report


# 대표 호출 위치 · main
def compare_reports(before, after):
    """같은 측정기·범위끼리 비교하고 증가는 검토 자료로 남긴다. 종료 코드는 바꾸지 않는다."""
    for field in ('schema', 'algorithm', 'scope'):
        if before.get(field) != after.get(field):
            raise ValueError(f'Baseline {field} differs; remeasure both sides with the same scope and tool')
    # 호출 위치 · compare_reports
    # values[base + (occurrences[base],)]에 fn 값을 기록한다.
    def index(report):
        values = {}
        for file in report['files']:
            occurrences = Counter()
            for fn in file['functions']:
                base = (file['path'], fn['signature'])
                occurrences[base] += 1
                # 같은 선언이 #if 양쪽에 있어도 앞선 측정값을 덮지 않는다.
                values[base + (occurrences[base],)] = fn
        return values
    old, new = index(before), index(after)
    changed = []
    for key in sorted(old.keys() & new.keys()):
        fields = ('lines', 'max_brace_depth', 'member_reference_count')
        delta = {field: new[key][field] - old[key][field] for field in fields}
        if any(delta.values()):
            changed.append({'path': key[0], 'signature': key[1], 'occurrence': key[2],
                            'delta': delta, 'before': {f: old[key][f] for f in fields},
                            'after': {f: new[key][f] for f in fields}})
    old_files = {f['path']: f for f in before['files']}
    new_files = {f['path']: f for f in after['files']}
    return {
        'policy': 'report-only; increases and new long functions require review, not automatic rejection',
        'summary_delta': {key: after['summary'][key] - before['summary'][key]
                          for key in ('files', 'lines', 'cpp_files', 'functions', 'diagnostic_files')},
        'changed_functions': changed,
        'new_functions': [dict(path=k[0], **new[k]) for k in sorted(new.keys() - old.keys())],
        'removed_functions': [dict(path=k[0], **old[k]) for k in sorted(old.keys() - new.keys())],
        'changed_files': [{'path': key, 'line_delta': new_files[key]['lines'] - old_files[key]['lines'],
                           'before_sha256': old_files[key]['sha256'], 'after_sha256': new_files[key]['sha256']}
                          for key in sorted(old_files.keys() & new_files.keys())
                          if old_files[key]['sha256'] != new_files[key]['sha256']],
    }


# 호출 위치 · 직접 실행 진입부
# args.baseline 경로에서 텍스트를 읽어 입력으로 사용한다.
def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--project', action='append', choices=PROJECTS,
                        help='Repeat to limit physical source scope; defaults to four Product projects')
    parser.add_argument('--domain', action='append', default=[], metavar='PROJECT:STEM',
                        help='Registered split CPP domain plus its public header; includes all sibling units')
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--baseline', type=Path)
    parser.add_argument('--review-lines', type=int, default=80)
    parser.add_argument('--review-depth', type=int, default=3)
    parser.add_argument('--review-file-lines', type=int, default=1500)
    parser.add_argument('--review-members', type=int, default=40)
    args = parser.parse_args(argv)
    root = args.root.resolve()
    domains = []
    for value in args.domain:
        parts = value.split(':')
        if len(parts) != 2 or parts[0] not in PROJECTS or not parts[1].isidentifier():
            parser.error('--domain requires PROJECT:STEM, for example Client:MainApp')
        domains.append(tuple(parts))
    projects = args.project or list(PROJECTS)
    if domains:
        projects = sorted({project for project, _ in domains})
    if min(args.review_lines, args.review_depth, args.review_file_lines, args.review_members) < 1:
        parser.error('review thresholds must be positive')
    try:
        report = build_report(root, projects, domains, args.review_lines, args.review_depth,
                              args.review_file_lines, args.review_members)
        if args.baseline:
            report['comparison'] = compare_reports(json.loads(args.baseline.read_text(encoding='utf-8')), report)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    except (OSError, ValueError) as error:
        parser.exit(2, str(error) + '\n')
    print(json.dumps({'output': str(args.output), 'summary': report['summary'],
                      'review_candidates': len(report['review_candidates']),
                      'comparison': report.get('comparison', {}).get('summary_delta')}, ensure_ascii=False))
    return 0


if __name__ == '__main__':
    sys.exit(main())
