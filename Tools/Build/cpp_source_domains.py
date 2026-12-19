"""Read the registered translation units that implement one split C++ source.

This is a source-inspection helper, not a build input or a runtime loader. Source
contract checks must inspect all implementation units while project/encoding
checks can still read the original physical file directly.
"""
from functools import lru_cache
from pathlib import Path
import re
from bisect import bisect_right
import xml.etree.ElementTree as ET

_NAMESPACE = {'m': 'http://schemas.microsoft.com/developer/msbuild/2003'}
_SPLIT_DOMAINS = frozenset((
    'ValtanPatternTree', 'KoukuSaydonCompositionDocument', 'EffectAuthoringSequencer',
    'Effect_Tool', 'Effect_DocumentRenderer', 'MapTool', 'Animation_Tool',
    'NetworkManager', 'PacketMessages', 'Loading_EffectDocumentCodec', 'GameRoom', 'ServerApp', 'GameplayCatalog', 'ClientSession', 'ValtanBrain', 'ServerGameplayContractTests',
    'KoukuSaydonActionWorkbench', 'ValtanActionWorkbench', 'KoukuSaydonPresentationPlayer', 'MainApp', 'SequencerTool',
))


# 프레임 셸과 시퀀서에서 실제 도메인 폴더로 이동한 구현도 프로젝트 등록 순서에서 찾는다.
_DOMAIN_UNITS = {
    'Effect_Tool': frozenset(('Tools/Effect/Effect_Tool_CatalogPreview.cpp',)),
    'EffectAuthoringSequencer': frozenset(('Tools/Effect/EffectPreviewPlayback.cpp',)),
    'Loading_EffectDocumentCodec': frozenset(('Loading_EffectDocumentParser.cpp',)),
    'ValtanPatternTree': frozenset(('ValtanPatternParser.cpp',)),
    'KoukuSaydonCompositionDocument': frozenset((
        'Tools/Sequencer/KoukuCompositionParser.cpp', 'Tools/Sequencer/KoukuCompositionCodec.cpp',
    )),
    'MainApp': frozenset((
        'Tools/Developer/DevTool_Manager.cpp', 'Tools/Developer/DevToolWindows.cpp',
        'Presentation/ClientPresentationResources.cpp',
        'Presentation/ClientWorldFrame.cpp', 'Presentation/ClientLevel_Manager.cpp',
        'Tools/Developer/AuthoringFrame.cpp',
        'UI/ClientUIFrame.cpp',
        'UILabelFont.cpp',
        'ClientFrameLimiter.cpp',
        'Tools/Boss/ValtanCompletePlayPanel.cpp',
        'Tools/Boss/KoukuCompletePlayPanel.cpp',
        'Tools/Developer/ToolWorkspace.cpp',
        'Tools/Sequencer/AuthoringPreviewSession.cpp',
        'Tools/Developer/DeveloperHubPanel.cpp',
        'Tools/Rendering/RenderingWorkbench.cpp',
        'Tools/World/LevelNavigationPanel.cpp',
        'Tools/Boss/RaidArenaControls.cpp',
        'Tools/Boss/KoukuEncorePlacementFile.cpp',
        'Tools/Boss/RaidPlaybackControls.cpp',
        'Tools/Sequencer/SequencerPreviewOwnership.cpp',
        'Tools/Developer/DeveloperToolLifecycle.cpp', 'Tools/Developer/DeveloperToolFrame.cpp',
        'Tools/Developer/DeveloperToolRegistry.cpp',
        'Tools/Sequencer/AuthoringPreviewUpdate.cpp',
        'Tools/Sequencer/SequencerPreviewSampling.cpp',
        'Tools/Sequencer/SequencerPreviewRequests.cpp', 'Tools/Rendering/RenderingWorkbench_Lighting.cpp',
        'Tools/Sequencer/ClassMovieAuthoring.cpp', 'Tools/Sequencer/SequencerAuthoring.cpp',
        'Tools/Sequencer/SequenceViewerCommands.cpp', 'Tools/Sequencer/SequenceViewerPanel.cpp',
        'Tools/Sequencer/SequenceViewerCatalog.cpp', 'Tools/World/WorldLevelAuthoring.cpp',
    )),
    'ServerApp': frozenset((
        'Session_Manager.cpp', 'Room_Manager.cpp', 'Room_Manager_Transfers.cpp',
        'GameData_Manager.cpp', 'GameData_Manager_Balance.cpp',
    )),
    'NetworkManager': frozenset(('NetworkPresentationFiles.cpp',)),
    'SequencerTool': frozenset((
        'Tools/Sequencer/ClassSelectionWorkbenchSession.cpp', 'Tools/Sequencer/SequencerMovieTransformCodec.cpp',
    )),
}

# 기존 core만 검사하던 소비자의 범위를 유지한다. 이번에 옮긴 구현은 포함하되
# 이미 별도 계약으로 읽던 sibling을 새로 합쳐 assertion의 검사 대상을 넓히지 않는다.
_CORE_READ_EXCLUSIONS = {
    'ValtanActionWorkbench': ('ValtanActionWorkbench_Blueprint', 'ValtanActionWorkbench_Timeline'),
    'MainApp': ('MainApp_Dragon', 'MainApp_RenderingLighting', 'MainApp_SequenceViewer',
                'MainApp_ValtanAxe', 'MainApp_WorldLevel', 'RenderingWorkbench_Lighting',
                'SequenceViewerCommands', 'SequenceViewerPanel', 'SequenceViewerCatalog', 'WorldLevelAuthoring'),
}


# 호출 위치 · cpp_domain_paths (modified_ns에 info.st_mtime_ns 전달)
# 전달받은 project 값을 ET.parse 호출에 넘겨 하위 처리를 수행한다.
@lru_cache(maxsize=32)
def _registered_sources(project, modified_ns, size):
    del modified_ns, size
    tree = ET.parse(project)
    return tuple((project.parent / item.get('Include').replace('\\', '/')).resolve()
                 for item in tree.findall('m:ItemGroup/m:ClCompile', _NAMESPACE)
                 if item.get('Include') and '$(' not in item.get('Include'))


# 서버 게임플레이 검사는 ServerDiagnostics에서 링크한다. 실제 등록 프로젝트를 기준으로 헤더와 구현 목록을 함께 확인한다.
def _owner_project(project_root, stem):
    if project_root.name == 'Server' and stem == 'ServerGameplayContractTests':
        return project_root.parent / 'Tools/ServerDiagnostics/Default/ServerDiagnostics.vcxproj'
    return project_root / 'Default' / (project_root.name + '.vcxproj')


# 대표 호출 위치 · measure_cpp_structure.py의 source_paths
# sources에서 source를 순서대로 읽어 selected.append 호출로 결과를 누적한다.
def cpp_domain_paths(project_root, stem, *, exclude_stems=()):
    """Return core then registered same-prefix units for Engine/Client/Server.

    A standalone source fixture without a vcxproj remains a single source. A
    product project must register its core exactly once, and missing registered
    sources are errors rather than silently omitted implementation evidence.
    """
    project_root = Path(project_root).resolve()
    core = project_root / 'Private' / (stem + '.cpp')
    if project_root.name == 'Shared' and stem == 'PacketMessages':
        core = core.parent / 'Network' / core.name
    project = _owner_project(project_root, stem)
    if not project.exists():
        return (core,)
    info = project.stat()
    sources = _registered_sources(project, info.st_mtime_ns, info.st_size)
    if sources.count(core) != 1:
        raise ValueError(f'Expected exactly one registered {core}')
    excluded = set(exclude_stems)
    if stem == 'Effect_Tool':
        excluded.add('Effect_Tool_V2')
    domain_units = {core.parent / unit for unit in _DOMAIN_UNITS.get(stem, ())}
    selected = []
    for source in sources:
        same_domain = source.parent == core.parent and (
            source.stem == stem or source.stem.startswith(stem + '_'))
        if source.suffix.lower() != '.cpp' or not (same_domain or source in domain_units):
            continue
        if any(source.stem == name or source.stem.startswith(name + '_') for name in excluded):
            continue
        if not source.is_file():
            raise FileNotFoundError(source)
        selected.append(source)
    if len(selected) != len(set(selected)):
        raise ValueError(f'Duplicate source registration in {project}: {stem}')
    return (core,) + tuple(sorted((source for source in selected if source != core), key=lambda p: p.name))


# 대표 호출 위치 · read_cpp_domain
# candidates에서 header를 순서대로 읽어 selected.append 호출로 결과를 누적한다.
def cpp_domain_header_paths(project_root, stem):
    """Return the registered private internal header moved out of this owner."""
    project_root = Path(project_root).resolve()
    names = [stem + '_Internal.h']
    if stem == 'ValtanActionWorkbench':
        names.extend((stem + '_EditSupport.h', stem + '_HistoryScope.h'))
    if stem == 'KoukuSaydonActionWorkbench':
        names.extend(('KoukuWorkbenchWorkspaceOperations.h', 'KoukuWorkbenchTimelineOperations.h',
                      'KoukuWorkbenchGameplayOperations.h', 'KoukuWorkbenchPresentationOperations.h'))
    if stem == 'Loading_EffectDocumentCodec':
        names.append('Loading_EffectDocumentParser.h')
    if stem == 'ValtanPatternTree':
        names.extend(('ValtanPatternParser.h', 'ValtanPatternRules.h'))
    if stem == 'KoukuSaydonCompositionDocument':
        names.extend(('Tools/Sequencer/KoukuCompositionParser.h',
                      'Tools/Sequencer/KoukuCompositionCodec.h',
                      'Tools/Sequencer/KoukuCompositionValidation.h'))
    candidates = [project_root / 'Private' / name for name in names]
    project = _owner_project(project_root, stem)
    if not project.exists():
        return ()
    tree = ET.parse(project)
    headers = [(project.parent / item.get('Include').replace('\\', '/')).resolve()
               for item in tree.findall('m:ItemGroup/m:ClInclude', _NAMESPACE)
               if item.get('Include') and '$(' not in item.get('Include')]
    selected = []
    for header in candidates:
        if headers.count(header) > 1:
            raise ValueError(f'Duplicate internal header registration in {project}: {header.name}')
        if header not in headers:
            continue
        if not header.is_file():
            raise FileNotFoundError(header)
        selected.append(header)
    return tuple(selected)


# 호출 위치 · read_cpp_domain (modified_ns에 info.st_mtime_ns 전달)
# path 경로에서 바이트를 읽어 입력으로 사용한다.
@lru_cache(maxsize=512)
def _source_text(path, modified_ns, size):
    del modified_ns, size
    return decode_cpp_source(path.read_bytes(), path)


# 대표 호출 위치 · _source_text
def decode_cpp_source(raw, path='<memory>'):
    """같은 원본 bytes에서 hash와 지표를 만들 수 있게 기존 디코딩 정책을 공유한다."""
    for encoding in ('utf-8-sig', 'cp949'):
        try:
            return raw.decode(encoding).replace('\r\n', '\n')
        except UnicodeDecodeError:
            pass
    raise UnicodeError(f'Unsupported C++ source encoding: {path}')


# 대표 호출 위치 · read_source_text
# paths에서 path를 순서대로 읽어 parts.append 호출로 결과를 누적한다.
def read_cpp_domain(project_root, stem, *, exclude_stems=()):
    """Read exact source text; separators identify units without hiding content."""
    parts = []
    paths = cpp_domain_paths(project_root, stem, exclude_stems=exclude_stems)
    paths += cpp_domain_header_paths(project_root, stem)
    for path in paths:
        info = path.stat()
        parts.append(_source_text(path, info.st_mtime_ns, info.st_size))
    return '\n\n'.join(parts)


# 대표 호출 위치 · test_cpp_source_domains.py의 CppSourceDomainTests.test_mixed_source_encoding_and_physical_metadata_read (path에 self.project 전달)
# 전달받은 path 값을 Path 호출에 넘겨 하위 처리를 수행한다.
def read_source_text(path, *args, **kwargs):
    """Path.read_text-compatible adapter for existing source inspection tools.

    Only the known split core CPPs expand automatically. Headers, project files,
    JSON and unrelated CPPs retain their original physical read and arguments.
    Mixed existing CP949/new UTF-8 C++ units are decoded individually.
    """
    path = Path(path)
    if path.name == 'PacketMessages.cpp' and path.parent.parts[-3:] == ('Shared', 'Private', 'Network'):
        return read_cpp_domain(path.parents[2], path.stem)
    if path.parent.name == 'Private' and path.suffix == '.cpp' and path.stem in _SPLIT_DOMAINS:
        return read_cpp_domain(path.parent.parent, path.stem,
                               exclude_stems=_CORE_READ_EXCLUSIONS.get(path.stem, ()))
    return path.read_text(*args, **kwargs)


# 대표 호출 위치 · _cpp_function_bounds
@lru_cache(maxsize=8)
def _cpp_code_mask(source):
    """문자열·주석을 같은 길이의 공백으로 가려 원본 오프셋을 유지한다."""
    masked = list(source)
    cursor = 0
    while cursor < len(source):
        char = source[cursor]
        pair = source[cursor:cursor+2]
        end = None
        if char.isdigit() and (cursor == 0 or not (
                source[cursor - 1].isalnum() or source[cursor - 1] == '_')):
            # 숫자 구분자(1'000, 0xFF'00)는 문자 리터럴을 여는 따옴표가 아니다.
            cursor += 1
            while cursor < len(source) and (source[cursor].isalnum() or source[cursor] in "._'"):
                cursor += 1
            continue
        if pair == '//':
            end = source.find('\n', cursor + 2)
            if end == -1:
                end = len(source)
        elif pair == '/*':
            closing = source.find('*/', cursor + 2)
            if closing == -1:
                raise ValueError('Unterminated C++ block comment')
            end = closing + 2
        elif pair == 'R"':
            delimiter_end = source.find('(', cursor + 2, cursor + 19)
            if delimiter_end != -1:
                delimiter = source[cursor + 2:delimiter_end]
                if not any(c.isspace() or c in ')\\' for c in delimiter):
                    terminator = ')' + delimiter + '"'
                    closing = source.find(terminator, delimiter_end + 1)
                    if closing == -1:
                        raise ValueError('Unterminated C++ raw string')
                    end = closing + len(terminator)
        elif char in ('"', "'"):
            end = cursor + 1
            while end < len(source):
                if source[end] == '\\':
                    end += 2
                elif source[end] == char:
                    end += 1
                    break
                else:
                    end += 1
            else:
                raise ValueError('Unterminated C++ quoted literal')
        if end is not None:
            masked[cursor:end] = ' ' * (end - cursor)
            cursor = end
            continue
        cursor += 1
    return ''.join(masked)


# 대표 호출 위치 · cpp_function_body
# 입력 검사에서 not signature.strip() 조건이 성립하면 ValueError 예외를 발생시킨다.
def _cpp_function_bounds(source, signature, *, start_offset=0):
    # 같은 이름의 선언·호출을 먼저 만날 수 있다. 인자 괄호를 닫기 전의
    # initializer/lambda 중괄호는 본문이 아니며, 끝의 세미콜론은 다음 후보로 넘긴다.
    if not signature.strip():
        raise ValueError('A C++ function signature is required')
    code = _cpp_code_mask(source)
    search_from = start_offset
    while (start := source.find(signature, search_from)) != -1:
        search_from = start + len(signature)
        first = start + len(signature) - len(signature.lstrip())
        if code[first].isspace():
            continue
        parens, brackets = 0, 0
        saw_parameters = False
        opening = None
        for cursor in range(start, len(code)):
            char = code[cursor]
            if char == '(':
                parens += 1
                saw_parameters = True
            elif char == ')':
                parens -= 1
                if parens < 0:
                    break  # if/다른 호출 안에 들어간 함수 호출이다.
            elif char == '[':
                brackets += 1
            elif char == ']':
                brackets -= 1
                if brackets < 0:
                    break
            elif parens == 0 and brackets == 0:
                # 인자 목록보다 앞의 comma는 반환형 template의 일부일 수 있다.
                if char in ';}' or (saw_parameters and char in ',=?'):
                    break
                if char == '{':
                    if saw_parameters:
                        opening = cursor
                    break
        if opening is None:
            continue

        # 선언부와 본문 모두 같은 mask를 소비한다. 반환 문자열은 원문에서
        # 잘라 주므로 주석·리터럴과 공백은 소스 계약 검사의 입력에 그대로 남는다.
        depth = 0
        for cursor in range(opening, len(code)):
            if code[cursor] == '{':
                depth += 1
            elif code[cursor] == '}':
                depth -= 1
                if depth == 0:
                    return start, opening, cursor + 1
        raise ValueError(f'Unterminated C++ function: {signature}')
    raise ValueError(f'C++ function definition not found: {signature}')


# 대표 호출 위치 · test_cpp_source_domains.py의 CppSourceDomainTests.test_body_parser_ignores_string_and_comment_braces
# 전달받은 source, signature 값을 _cpp_function_bounds 호출에 넘겨 하위 처리를 수행한다.
def cpp_function_body(source, signature):
    """Extract a definition body independently of translation unit ordering."""
    _, opening, end = _cpp_function_bounds(source, signature)
    return source[opening:end]


# 대표 호출 위치 · test_cpp_source_domains.py의 CppSourceDomainTests.test_body_parser_ignores_string_and_comment_braces
# 전달받은 source, signature 값을 _cpp_function_bounds 호출에 넘겨 하위 처리를 수행한다.
def cpp_function_definition(source, signature):
    """Extract the signature and body, skipping preceding declarations."""
    start, _, end = _cpp_function_bounds(source, signature)
    return source[start:end]


# 대표 호출 위치 · measure_cpp_structure.py의 measure_file
def cpp_structure_functions(source):
    """기존 mask/함수 경계로 이름 있는 정의의 근사 지표를 반환한다.

    AST가 아니므로 연산자 overload·매크로 생성 함수·복잡한 선언은 누락될 수 있다.
    본문 안 lambda는 부모 함수에 포함하고 별도 함수로 세지 않는다. 중첩은
    제어 흐름 복잡도가 아니라 initializer와 lambda도 포함한 중괄호 최대 깊이다.
    서명 시작은 이름이 있는 declarator의 줄이며 여러 줄 반환형은 포함하지 않는다.
    """
    code = _cpp_code_mask(source)
    # 전처리 branch를 실행하지 않는다. directive 자체를 후보 이름으로 세지만 않는다.
    candidates = re.compile(
        r'(?m)^[ \t]*(?P<prefix>[^;\n{}=]*?)'
        r'(?P<name>(?:[A-Za-z_]\w*::)*~?[A-Za-z_]\w*)[ \t]*\(')
    excluded = {'if', 'for', 'while', 'switch', 'catch', 'return', 'throw',
                'sizeof', 'alignof', 'decltype', 'noexcept', 'static_assert',
                'NS_BEGIN', 'NS_END', 'DEFINE_SINGLETON', 'DECLARE_SINGLETON'}
    newlines = [index for index, char in enumerate(source) if char == '\n']
    functions, diagnostics = [], []
    occupied_until = -1
    for match in candidates.finditer(code):
        if match.start() < occupied_until:
            continue
        prefix, name = match.group('prefix'), match.group('name')
        if (name in excluded or '#' in prefix or
                re.search(r'\b(return|throw|case|else|using|typedef)\b', prefix) or
                prefix.rstrip().endswith(('.', '->')) or
                (not prefix.strip() and name.isupper())):
            continue
        start = match.start() + len(match.group()) - len(match.group().lstrip())
        signature = source[start:match.end()]
        try:
            actual_start, opening, end = _cpp_function_bounds(source, signature, start_offset=start)
        except ValueError:
            continue  # 선언 또는 호출뿐인 후보는 정의 수에 포함하지 않는다.
        if actual_start != start:
            continue
        # 기존 경계 reader는 constructor의 braced member initializer를 본문으로 볼 수
        # 있다. 다음 토큰이 comma/brace이면 확정하지 않고 coverage 진단으로 남긴다.
        following = code[end:].lstrip()
        if following.startswith((',', '{')):
            diagnostics.append({'name': name, 'line': bisect_right(newlines, start) + 1,
                                'reason': 'ambiguous braced initializer or constructor; not counted'})
            occupied_until = end
            continue
        body = code[opening:end]
        depth = maximum = 0
        for char in body:
            if char == '{':
                depth += 1
                maximum = max(maximum, depth)
            elif char == '}':
                depth -= 1
        start_line = bisect_right(newlines, start) + 1
        end_line = bisect_right(newlines, end - 1) + 1
        functions.append({
            'name': name,
            'signature': ' '.join(code[start:opening].split()),
            'start_line': start_line, 'end_line': end_line,
            'lines': end_line - start_line + 1,
            'max_brace_depth': max(0, maximum - 1),
            'member_references': sorted(set(re.findall(r'\bm_\w+\b', body))),
        })
        occupied_until = end
    return functions, diagnostics


# 호출 위치 · cpp_class_member_candidates
# 입력 순회 중 char.isalpha() or char == '_' 조건의 항목은 건너뛴다.
def _cpp_direct_member_names(declaration):
    # 최상위 declarator만 읽어 함수 인자·초기값의 다른 멤버 참조를 제외한다.
    # comma로 이어진 m_a=0, m_b=0도 각각 독립 선언으로 보존한다.
    names = set()
    parens = brackets = angles = cursor = 0
    initializer = False
    while cursor < len(declaration):
        char = declaration[cursor]
        if char.isalpha() or char == '_':
            end = cursor + 1
            while end < len(declaration) and (declaration[end].isalnum() or declaration[end] == '_'):
                end += 1
            name = declaration[cursor:end]
            if (name.startswith('m_') and not (parens or brackets or angles or initializer)
                    and not declaration[end:].lstrip().startswith('(')):
                names.add(name)
            cursor = end
            continue
        if char == '(':
            parens += 1
        elif char == ')':
            parens = max(0, parens - 1)
        elif char == '[':
            brackets += 1
        elif char == ']':
            brackets = max(0, brackets - 1)
        elif char == '<' and not initializer:
            angles += 1
        elif char == '>' and not initializer:
            angles = max(0, angles - 1)
        elif not (parens or brackets or angles):
            if char == '=':
                initializer = True
            elif char == ',':
                initializer = False
        cursor += 1
    return names


# 대표 호출 위치 · measure_cpp_structure.py의 measure_file
def cpp_class_member_candidates(source):
    """class 바로 아래 선언의 m_ 이름을 모은다. 타입 해석/상속 멤버 수는 아니다."""
    code = _cpp_code_mask(source)
    classes = []
    pattern = re.compile(r'\bclass\s+(?:\w+_DLL\s+)?(?P<name>[A-Za-z_]\w*)\b[^;{}]*\{')
    for match in pattern.finditer(code):
        if re.search(r'\benum\s*$', code[:match.start()]):
            continue
        opening = match.end() - 1
        depth, cursor, segment = 1, opening + 1, opening + 1
        names = set()
        while cursor < len(code) and depth:
            char = code[cursor]
            if char == '{':
                if depth == 1:
                    declaration = code[segment:cursor]
                    # method/nested type의 본문은 그 class의 직접 데이터 선언이 아니다.
                    if not re.search(r'\b(class|struct|enum)\b', declaration):
                        names.update(_cpp_direct_member_names(declaration))
                depth += 1
            elif char == '}':
                depth -= 1
                if depth == 1:
                    segment = cursor + 1
            elif char == ';' and depth == 1:
                names.update(_cpp_direct_member_names(code[segment:cursor]))
                segment = cursor + 1
            cursor += 1
        if depth:
            raise ValueError(f'Unterminated C++ class: {match.group("name")}')
        classes.append({'name': match.group('name'),
                        'line': source.count('\n', 0, match.start()) + 1,
                        'member_candidates': sorted(names)})
    return classes
