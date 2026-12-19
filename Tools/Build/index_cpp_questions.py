"""헤더 색인의 파일별 읽기 질문·타입·함수·줄 링크를 12열 TSV로 생성한다.

문서 생성에만 tree-sitter==0.27.0 및 tree-sitter-cpp==0.23.4가 필요하다.
실행: python Tools/Build/index_cpp_questions.py HEADER_INDEX.tsv OUTPUT.tsv
"""
import argparse
import csv
import hashlib
import os
import re
import sys
import tempfile
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path

from cpp_source_domains import decode_cpp_source
from index_cpp_headers import EXTENSIONS, ROOT, repository_files

COLUMNS = (
    "경로", "VS 프로젝트/필터", "핵심 질문", "파일 역할", "자료형·멤버", "함수 선언",
    "함수 정의", "선언·정의 대응", "직접 include", "역할 근거", "소스 확인 범위", "비고",
)
HEADER_EXTENSIONS = {".h", ".hpp", ".hh", ".inl"}
EMPTY = "—"
TYPE_NODES = {"class_specifier", "struct_specifier", "union_specifier", "enum_specifier"}
NAME_NODES = {"identifier", "field_identifier", "type_identifier", "qualified_identifier",
              "destructor_name", "operator_name", "operator_cast", "namespace_identifier"}
PARAMETERS = {"parameter_declaration", "optional_parameter_declaration",
              "variadic_parameter_declaration", "variadic_parameter"}
CALLING_CONVENTIONS = re.compile(
    r"\b(?:ENGINE_DATA_PARSER_API|ENGINE_DLL|CLIENT_DLL|APIENTRY|WINAPI|CALLBACK|"
    r"XM_CALLCONV|__stdcall|__cdecl|__forceinline)\b"
)


def load_parser():
    try:
        from tree_sitter import Language, Parser
        import tree_sitter_cpp
    except ImportError as error:
        raise ValueError("문서 생성용 Python 패키지를 설치하세요. "
                         "python -m pip install tree-sitter==0.27.0 tree-sitter-cpp==0.23.4") from error
    return Parser(Language(tree_sitter_cpp.language()))


def normalize_cpp(source):
    # 매크로 전개 없이 C++ 선언 트리를 읽되 원본 줄 번호와 전처리 정의 자체는 보존한다.
    source = re.sub(r"^([ \t]*)NS_BEGIN\([ \t]*(\w+)[ \t]*\)[ \t]*;?",
                    r"\1namespace \2 {", source, flags=re.M)
    source = re.sub(r"^([ \t]*)NS_END(?:\([ \t]*\))?[ \t]*;?", r"\1}", source, flags=re.M)

    def normalize_line(match):
        line = match[0]
        if line.lstrip().startswith("#"):
            return line
        line = CALLING_CONVENTIONS.sub(" ", line)
        line = re.sub(r"\b_{1,2}declspec[ \t]*\([ \t]*\w+[ \t]*\)", " ", line)
        return re.sub(r"\babstract(?=[ \t]*[:{])", " ", line)

    return re.sub(r"^[^\n]+", normalize_line, source, flags=re.M)


def find_declarator(node, targets):
    """함수 포인터·배열과 실제 함수의 선언자를 구분해 이름 또는 함수 노드를 찾는다."""
    while node is not None and node.type not in targets:
        nested = node.child_by_field_name("declarator")
        if nested is None and node.type in ("parenthesized_declarator", "init_declarator") and node.named_child_count == 1:
            nested = node.named_children[0]
        node = nested
    return node


@dataclass(frozen=True)
class Function:
    qualified: str
    line: int
    owner: str
    name: str
    arity: int
    internal: bool
    scope: str

    def anchor(self):
        return f"{self.qualified} @L{self.line}"

    def match_key(self):
        if self.internal:
            return None
        return (("class", self.owner) if self.owner else ("namespace", self.scope), self.name, self.arity)


@dataclass
class Outline:
    types: list = field(default_factory=list)
    fields: list = field(default_factory=list)
    declarations: list = field(default_factory=list)
    definitions: list = field(default_factory=list)
    aliases: list = field(default_factory=list)
    variables: list = field(default_factory=list)
    macros: list = field(default_factory=list)
    errors: list = field(default_factory=list)


class SourceReader:
    def __init__(self, parser, source):
        self.source = normalize_cpp(source).encode("utf-8")
        self.outline = Outline()
        self.visit(parser.parse(self.source).root_node, (), (), False)

    def text(self, node):
        if node is None:
            return ""
        return " ".join(self.source[node.start_byte:node.end_byte].decode("utf-8").split())

    def visit(self, node, classes, namespace, internal):
        kind = node.type
        if kind in {"comment", "preproc_include", "compound_statement", "base_class_clause", "access_specifier"}:
            return
        if kind == "ERROR":
            self.outline.errors.append(node.start_point.row + 1)
        if kind in {"preproc_def", "preproc_function_def", "alias_declaration", "type_definition"}:
            name = node.child_by_field_name("declarator" if kind == "type_definition" else "name")
            entries = self.outline.macros if kind.startswith("preproc") else self.outline.aliases
            if name is not None:
                entries.append((self.text(name), name.start_point.row + 1))
            return
        if kind == "namespace_definition":
            name = self.text(node.child_by_field_name("name"))
            body = node.child_by_field_name("body")
            if body is not None:
                self.visit(body, classes, namespace + tuple(name.split("::")) if name else namespace,
                           internal or not name)
            return
        if kind in TYPE_NODES:
            self.read_type(node, classes, namespace, internal)
            return
        if kind in {"declaration", "field_declaration", "function_definition"}:
            for child in node.named_children:
                if child.type in TYPE_NODES:
                    self.visit(child, classes, namespace, internal)
            for decl in node.children_by_field_name("declarator"):
                self.read_declaration(node, decl, classes, namespace, internal)
            return
        for child in node.named_children:
            self.visit(child, classes, namespace, internal)

    def read_type(self, node, classes, namespace, internal):
        body = node.child_by_field_name("body")
        if body is None:
            return
        name = node.child_by_field_name("name")
        if name is None:
            self.visit(body, classes, namespace, internal)
            return
        names = classes + (self.text(name),)
        owner = "::".join(names)
        self.outline.types.append((owner, name.start_point.row + 1, node.type.split("_")[0]))
        if node.type == "enum_specifier":
            for child in body.named_children:
                member = child.child_by_field_name("name")
                if member is not None:
                    self.outline.fields.append((owner, self.text(member), "열거값"))
        else:
            self.visit(body, names, namespace, internal)

    def read_declaration(self, node, decl, classes, namespace, internal):
        func = find_declarator(decl, {"function_declarator"})
        fn_name = func.child_by_field_name("declarator") if func is not None else None
        if fn_name is not None and fn_name.type != "parenthesized_declarator":
            name = find_declarator(fn_name, NAME_NODES)
            if name is not None:
                self.read_function(node, func, name, classes, namespace, internal)
            return
        name = find_declarator(decl, NAME_NODES)
        dtype = self.text(node.child_by_field_name("type"))
        if name is None or not dtype or re.match(r"^(DECLARE_|IMPLEMENT_|NS_)[A-Z_]+$", dtype):
            return
        text = self.text(name)
        if not text or len(text) > 110:
            return
        if classes:
            self.outline.fields.append(("::".join(classes), text, dtype))
        elif node.type == "declaration":
            self.outline.variables.append((text, dtype, name.start_point.row + 1))

    def read_function(self, node, func, name, classes, namespace, internal):
        text = self.text(name)
        if not text or text.startswith("(") or len(text) > 220:
            return
        parts = tuple(text.split("::"))
        owner = next((part for part in reversed(parts[:-1])
                      if re.fullmatch(r"C[A-Z]\w*|I[A-Z]\w*|[A-Z][A-Z_\d]{2,}", part)),
                     classes[-1] if classes else "")
        qualified = text if len(parts) > 1 else "::".join((*classes, text))
        params = func.child_by_field_name("parameters")
        arity = sum(child.type in PARAMETERS for child in params.named_children) if params is not None else -1
        if self.text(params) == "(void)":
            arity = 0
        file_static = not owner and any(child.type == "storage_class_specifier" and self.text(child) == "static"
                                        for child in node.named_children)
        has_body = node.type == "function_definition"
        if has_body and node.child_by_field_name("body") is None:
            has_body = not re.search(r"=\s*(delete|default)\s*;", self.text(node)[-25:])
        functions = self.outline.definitions if has_body else self.outline.declarations
        functions.append(Function(qualified, name.start_point.row + 1, owner, parts[-1], arity,
                                  internal or file_static, "::".join(namespace + classes + parts[:-1])))


STEM_QUESTIONS = {
    "SequencerTool": "현재 탭이 빌린 세션에 프레임과 편집 명령을 어떤 순서로 넘기는가?",
    "KoukuCompositionData": "쿠크 조합 문서에서 재사용할 정의와 각 패턴에 놓인 배치 및 관문 순서를 어떻게 연결하는가?",
    "KoukuCompositionResources": "쿠크 패턴과 독립 Sequence가 공유하는 설치 리소스 후보를 어떤 ID로 찾는가?",
    "KoukuSaydonActionWorkbench": "쿠크 편집 세션이 열린 문서의 초안과 선택·취소 이력을 얼마나 오래 보관하는가?",
    "CompositionWorkbenchTypes": "편집 패널 선택과 현재 보스·카테고리, 실행할 공통 명령을 어떤 값으로 구분하는가?",
    "CompositionSequencer": "도메인에서 받은 시간축을 화면의 트랙·박스로 배치하고 입력한 편집을 어떻게 돌려주는가?",
    "Loading_EffectDocumentParser": "기존 이펙트 문서를 유지하면서 새 JSON의 필수 값과 요소를 언제 검증한 뒤 교체하는가?",
    "Loading_EffectDocumentCodec": "현재 이펙트 문서의 값과 버전을 어떤 계약으로 읽고 다시 저장하는가?",
    "Loading_EffectCatalog": "이펙트 ID를 어떤 문서·경로에 연결하며 새 카탈로그를 언제 사용할 수 있는가?",
    "ClassSelectionPresentation": "캐릭터 선택 Movie에서 같은 시각의 배우·카메라·이펙트를 어떻게 함께 샘플하는가?",
    "ActorCatalog": "배우 정의를 어떤 키로 읽고 직업·NPC·보스 표현을 선택할 때 어떤 자료를 건네는가?",
    "ServerNavigation": "어느 Area의 이동 격자를 읽고 플레이어·보스의 위치가 이동 가능한지 어떻게 확인하는가?",
    "GameplayCatalog": "게시된 플레이 규칙을 어느 검사를 거쳐 서버가 조회할 정의로 만들고 실패 시 이전 값을 어떻게 보존하는가?",
    "GameRoom": "한 방에서 플레이어·월드 개체·진행 중인 보스 상태를 어느 호출에서 갱신하고 어떤 결과를 복제하는가?",
    "GameInstance": "게임 루프가 엔진 서비스에 접근할 때 각 서비스의 생성·프레임·종료 순서를 누가 묶는가?",
    "SequencerDocument": "공통 편집기가 도메인 문서의 어떤 선택·복사·삽입 기능을 호출할 수 있는가?",
    "PlayerSkillCatalog": "직업과 슬롯 또는 스킬 ID로 어떤 스킬·콤보 Stage 정의를 찾아갈 수 있는가?",
    "ClientEditor": "편집기 실행 시 어느 프레임 호스트로 같은 Client 게임 루프를 여는가?",
    "Loading_MapPlacement": "저장된 맵 배치 하나를 어느 ID와 변환값으로 표현하고 편집 후 다시 찾는가?",
    "Shared_Pch": "이 번역 단위가 어떤 공통 헤더를 준비하는가?",
    "KoukuPresentationData": "리소스와 배치에 기록된 시간에서 이펙트의 원본 재생 시각을 어떻게 얻는가?",
    "UILabelFont": "UI 라벨을 그리기 전에 어떤 폰트를 어느 엔진 서비스에 등록하는가?",
}

NAME_RULES = (
    (r"^gameroom_.*(?:tick|update|simulation)",
     "한 틱에서 어떤 대상의 상태를 읽고 다음 실행 시각이나 위치를 어디에서 갱신하는가?"),
    (r"input|picking|hitpick",
     "어떤 입력 좌표와 활성 상태를 기준으로 이번 프레임에 처리할 명령을 결정하는가?"),
    (r"timer|clock|frame.?limit",
     "어느 시각을 기준으로 경과 시간이나 다음 프레임을 계산하는가?"),
    (r"packetwriter|packetreader",
     "각 필드의 순서와 남은 버퍼 범위를 어디에서 검사하고 결과를 어떻게 전달하는가?"),
    (r"lifecycle|cleanup|release|lifetime|teardown|shutdown",
     "어떤 상태가 유효할 때 자원을 반납하고 다음 호출에서 다시 사용하지 않도록 하는가?"),
    (r"localization|stringtable|textlayout|subtitle",
     "표시할 문자열을 어느 식별자나 시간 조건으로 선택하는가?"),
    (r"test|harness|benchmark|contracttest|diagnosticstest",
     "어떤 입력을 구성하고 기대한 결과를 어디에서 대조하는가?"),
    (r"parser|parse|codec|decoder|bootstrap|json|deserialize|serialize|documentio",
     "들어온 필드를 어느 형식으로 읽거나 쓰며 잘못된 입력을 어디에서 돌려보내는가?"),
    (r"catalog|registry|inventoryresource",
     "정의를 어느 키로 등록·조회하며 참조한 항목을 어느 시점에 사용할 수 있는가?"),
    (r"packet|protocol|replication|snapshot|network|socket|iocp",
     "누가 보낸 값을 어떤 경계에서 읽거나 쓰고 다음 수신 단계에 무엇을 전달하는가?"),
    (r"navigation|navgrid|pathfind|walkable",
     "어떤 좌표와 이동 조건을 받아 이동 가능 여부나 다음 위치를 구하는가?"),
    (r"collision|collider|hitshape|hitalign|hitwindow|damage|combat",
     "어떤 대상·시각·범위를 비교하고 그 결과를 다음 전투 처리에 어떻게 넘기는가?"),
    (r"logic_|decision|brain|aistate|behavior|maharakaai",
     "현재 상태와 판단 입력에서 어느 행동이나 다음 상태를 고르는가?"),
    (r"binding|attachment|sockettarget|anchor|bone",
     "두 대상을 어떤 이름과 좌표 기준으로 연결하고 결과를 어느 단계가 사용하는가?"),
    (r"sequencer|timeline|composition|workbench|boxdetail|tool|authoring|inspector|preview",
     "어떤 문서·대상·배치를 선택하고 그 선택에서 편집 또는 미리보기 명령이 어떻게 이어지는가?"),
    (r"sceneprofile|renderingprofile|light|shadow|shader|material|texture|renderer|render_|graphic|buffer|mesh|vibuffer|model|font",
     "그리기 전에 어떤 리소스나 매개변수를 준비하고 실제 사용 시점까지 어느 값이 필요한가?"),
    (r"animation|animclip|motion|keyframe|camera|cinematic|movie|sound|audio",
     "재생에 필요한 대상과 시각을 어디서 얻고 현재 프레임에 사용할 값을 어떻게 정하는가?"),
    (r"effect|particle|cascade|ribbon|sprite|decal",
     "이펙트의 어떤 구성·재생 값을 이 단계에서 읽고 다음 표현 단계가 무엇을 사용하는가?"),
    (r"hud|windowview|uilayout|widget|panel|window|uifont|uiobject|uiinput|lobbyscreen|interface",
     "어떤 값을 화면에 표시하거나 입력에서 읽고 선택 결과를 어느 호출로 넘기는가?"),
    (r"level|admission|transition|loader|startup|spawn|resource|prototype",
     "어떤 대상과 자원을 준비하고 다음 단계가 사용할 수 있게 되는 조건은 무엇인가?"),
    (r"game(room|loop|play)|character|player|boss|valtan|kouku|map|world|npc|monster|vehicle|item|invento|skill|party|guide|honor|balance",
     "어떤 입력이나 정의가 현재 동작에 쓰이고 그 호출 뒤 어떤 값이 이어지는가?"),
    (r"manager|runtime|controller|service|session",
     "어느 시점에 이 서비스를 호출하고 여러 호출 사이에 어떤 정보가 필요한가?"),
    (r"pch|resource\.h|targetver|framework\.h|define|macro",
     "다른 번역 단위가 어떤 상수·형식·컴파일 설정을 참조하는가?"),
)

PATH_QUESTIONS = {
    "Client/Public/DataJson.h": "Client의 기존 JSON 호출은 어떤 별칭으로 Engine의 값과 파서를 사용하게 되는가?",
    "Engine/Public/DataParser.h": "Engine::CDataParser는 JSON 텍스트를 어떤 값 트리로 내보내며 읽기 한도와 오류를 어떻게 전달하는가?",
    "Engine/Private/DataParser.cpp": "Engine::CDataParser는 중첩·문자열·숫자를 어디서 검증하고 성공한 JSON 값 트리를 언제 넘기는가?",
    "Client/Public/EffectDataFormat.h": "이펙트 문서의 요소와 트랙을 어떤 값으로 저장하고 패턴 재생의 배치와 어떻게 연결하는가?",
    "Client/Public/CharacterDataFormat.h": "직업·배우 식별자가 몸체, 장비·재질과 애니메이션의 어느 에셋 정의를 가리키는가?",
    "Client/Public/MapDataFormat.h": "맵에 저장되는 배치 ID, 에셋 ID와 변환은 어떤 레코드에 함께 들어가는가?",
    "Client/Public/MovieDataFormat.h": "캐릭터 선택 장면의 intro·loop 범위와 재생 입력을 어떤 값과 단위로 보관하는가?",
    "Client/Private/MovieDataFormat.cpp": "장면의 intro·loop 입력은 어느 조건에서 유효한 Movie 데이터로 교체되는가?",
    "Client/Public/SequenceDataFormat.h": "보스 조합이 참조하는 Sequence와 각 배치·카메라 트랙은 어떤 ID와 시간으로 연결되는가?",
    "Client/Public/ValtanDataFormat.h": "클라이언트 발탄 편집 뷰에서 게임플레이 행과 표현 큐를 어떻게 연관시키는가?",
    "Server/Public/ValtanDataFormat.h": "서버 발탄 타임라인의 행 ID, command ID, 지형 상태와 패턴 반복 횟수는 어떻게 구별되는가?",
    "Server/Private/GameplayCatalog_Valtan.cpp": "발탄 타임라인의 정의·발생·패턴 행에서 순번과 소유 ID를 어떻게 검증하는가?",
    "Client/Public/KoukuSaydonDataFormat.h": "쿠크 조합의 패턴·배치·관문 초안을 어떤 값과 ID로 표현하는가?",
    "Server/Public/KoukuSaydonDataFormat.h": "서버 관문 정의가 패턴·번들·반복 범위와 도착 위치를 어떻게 저장하는가?",
    "Server/Private/GameplayCatalog_KoukuSaydon.cpp": "게시된 관문·단계·반복 구간·빙고·도착 행이 어느 gate 정의에 속하는지 어떻게 검사하는가?",
}


def reading_question(path, role_evidence, focus, has_symbols):
    if path in PATH_QUESTIONS:
        return PATH_QUESTIONS[path]
    stem = Path(path).stem
    if stem in STEM_QUESTIONS:
        return STEM_QUESTIONS[stem]
    name = Path(path).name.lower()
    question = next((question for pattern, question in NAME_RULES if re.search(pattern, name)), "")
    if not question and role_evidence == "기계 도출 · 직접 include만 확인":
        question = "이 파일을 포함하면 어떤 외부 선언을 사용하게 되는가?"
    if not question:
        question = ("호출자는 어떤 입력과 선언을 사용하고 다음 단계에 어떤 결과를 건네받는가?" if has_symbols
                    else "이 파일이 컴파일에 제공하는 선언·값 또는 포함 관계는 무엇인가?")
    subject = focus.split(" @")[0] if focus != EMPTY else stem
    return f"{subject}에서 {question}"


def preview(values, limit):
    entries = list(dict.fromkeys(values))
    if not entries:
        return EMPTY
    tail = f" / 외 {len(entries) - limit}개" if len(entries) > limit else ""
    return " / ".join(entries[:limit]) + tail


def is_header(path):
    return Path(path).suffix.lower() in HEADER_EXTENSIONS


def project_key(path):
    parts = path.split("/")
    return parts[:2] if parts[0] in ("Tools", "Study") else parts[:1]


def function_key(path, fn):
    key = fn.match_key()
    return (tuple(project_key(path)), *key) if key is not None else None


def prefer_owner_functions(path, functions):
    stem = Path(path).stem.lower().replace("_", "")

    def order(fn):
        owner_name = fn.owner.lower()[1:]
        file_owner = bool(fn.owner and owner_name in stem)
        utility = bool(re.match(r"^(get_|set_|is_|operator|~|free$|clone$)", fn.name, re.I))
        return (not file_owner, not fn.owner, fn.name.lower() == fn.owner.lower(), utility, fn.internal, fn.line)

    return sorted(functions, key=order)


class FunctionLinks:
    def __init__(self, outlines):
        self.declared = defaultdict(list)
        self.defined = defaultdict(list)
        for path, outline in outlines.items():
            if is_header(path):
                target, functions = self.declared, outline.declarations
            else:
                target, functions = self.defined, outline.definitions
            for fn in functions:
                key = function_key(path, fn)
                if key is not None:
                    target[key].append((path, fn.line, fn.qualified))

    def find(self, path, functions, rows):
        matches = []
        ambiguous = False
        header = is_header(path)
        table = self.defined if header else self.declared
        for fn in functions:
            candidates = set(table.get(function_key(path, fn), ()))
            if not fn.owner:
                candidates = {item for item in candidates if self.directly_included(
                    path if header else item[0], item[0] if header else path, rows)}
            ambiguous |= len(candidates) > 1
            matches.extend(f"{fn.anchor()} -> {other}#L{line}" for other, line, _ in sorted(candidates))
        return list(dict.fromkeys(matches)), ambiguous

    @staticmethod
    def directly_included(header, source, rows):
        name = Path(header).name
        return any(Path(operand).name == name for operand in re.findall(r'"([^"]+)"', rows[source]["직접 include"]))


def describe_types(path, info, definitions):
    members = defaultdict(list)
    for owner, name, dtype in info.fields:
        members[owner].append(f"{name} ({dtype[:72]})")
    stem = Path(path).stem.lower().replace("_", "")
    values = []
    for name, line, kind in sorted(info.types, key=lambda t: (stem not in t[0].lower().replace("_", ""), t[1])):
        example = f" [예: {', '.join(members[name][:3])}]" if members[name] else ""
        values.append(f"{kind} {name} @L{line}{example}")
    owners = list(dict.fromkeys(fn.owner for fn in definitions if fn.owner))
    if owners:
        remaining = f" 외 {len(owners) - 4}개" if len(owners) > 4 else ""
        values.append("멤버 정의의 클래스 한정자 " + ", ".join(owners[:4]) + remaining)
    if info.aliases:
        values.append("별칭 " + preview((f"{name} @L{line}" for name, line in info.aliases), 3))
    if not values and info.variables:
        values.append("파일 범위 값 " + preview((f"{name} @L{line} ({dtype[:72]})"
                                               for name, dtype, line in info.variables), 3))
    if not values and info.macros:
        values.append("전처리 정의 " + preview((f"{name} @L{line}" for name, line in info.macros), 3))
    return values


def make_card(path, rows, info, links):
    source = rows[path]
    declared = prefer_owner_functions(path, info.declarations)
    defined = prefer_owner_functions(path, info.definitions)
    primary, secondary = (declared, defined) if is_header(path) else (defined, declared)
    matches, ambiguous = links.find(path, primary, rows)
    types = describe_types(path, info, defined)
    focus = EMPTY
    if primary or secondary:
        focus = (primary or secondary)[0].anchor()
    elif info.types:
        name, line, _ = info.types[0]
        focus = f"{name} @L{line}"
    notes = []
    if matches:
        notes.append("대응은 같은 프로젝트의 클래스·함수명·인수 개수 또는 이름공간·직접 include로 대조")
    elif primary:
        notes.append("다른 파일의 짝은 자동 확정하지 않음")
    if ambiguous:
        notes.append("동명·동일 인수 개수 대응이 여러 개여서 매개변수형 확인 필요")
    if info.errors:
        notes.append("원문 문법 복구 지점 " + preview((f"L{n}" for n in info.errors), 3))
    if not declared and not defined:
        notes.append("범위 내 이름 있는 함수 선언·정의 미검출")
    if not types:
        notes.append("자료 소유권 미확인")
        if not is_header(path) and defined:
            notes.append("자유 함수 입력·출력은 각 정의에서 확인")
    scope = (f"타입 정의 {len(info.types)} · 필드/열거값 {len(info.fields)} · 함수 선언 {len(declared)} · "
             f"본문 정의 {len(defined)} · 대상 간 대응 {len(matches)}")
    return (
        path, source["VS 프로젝트/필터"] or EMPTY,
        reading_question(path, source["역할 근거"], focus, info.types or primary or secondary),
        source["파일 역할"], preview(types, 5), " / ".join(fn.anchor() for fn in declared) or EMPTY,
        " / ".join(fn.anchor() for fn in defined) or EMPTY, preview(matches, 5),
        source["직접 include"] or EMPTY, source["역할 근거"], scope, " / ".join(notes) or EMPTY,
    )

def digest(data):
    return hashlib.sha256(data).digest()


def file_digest(path):
    return digest(path.read_bytes()) if path.exists() else None


def source_paths():
    return {p.relative_to(ROOT).as_posix() for p in repository_files()
            if p.suffix.lower() in EXTENSIONS and p.is_file()}


def read_header_index(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream, delimiter="\t")
        expected = {"경로", "VS 프로젝트/필터", "직접 include", "파일 역할", "역할 근거"}
        if not reader.fieldnames or not expected.issubset(reader.fieldnames):
            raise ValueError(f"입력 TSV에서 헤더 색인 열을 찾을 수 없습니다. {path}")
        result = {}
        for row in reader:
            label = row["경로"]
            if not label or label in result or None in row or any(row[key] is None for key in expected):
                raise ValueError(f"헤더 색인의 중복 경로나 불완전한 행입니다. {reader.line_num}: {label}")
            result[label] = row
    return result


def check_membership(paths):
    sources = source_paths()
    if paths != sources:
        missing = sorted(sources - paths)
        extra = sorted(paths - sources)
        raise ValueError(f"헤더 색인과 현재 C++ 원본 목록이 다릅니다. 누락 {missing[:6]}, 불필요 {extra[:6]}")


def validate_card(row, path, outlines, lines):
    if len(row) != len(COLUMNS) or any(not value for value in row.values()):
        raise ValueError(f"12열 카드에 빈 값이 있습니다. {path}")
    for title, functions in (("함수 선언", outlines[path].declarations), ("함수 정의", outlines[path].definitions)):
        labels = row[title].split(" / ") if row[title] != EMPTY else []
        if sorted(labels) != sorted(fn.anchor() for fn in functions):
            raise ValueError(f"함수 목록 또는 줄 번호가 바뀌었습니다. {path}: {title}")
        for fn in functions:
            # 한정자와 함수 이름이 줄바꿈된 정의는 한정자가 시작되는 줄을 가리킨다.
            start = fn.line - 1
            fragment = "".join("".join(lines[start:start + 13]).split())
            if not 0 <= start < len(lines) or "".join(fn.name.split()) not in fragment:
                raise ValueError(f"원본에서 함수 이름을 확인하지 못했습니다. {path}:{fn.line} {fn.name}")
    if row["선언·정의 대응"] != EMPTY:
        for token in row["선언·정의 대응"].split(" / "):
            if re.fullmatch(r"외 \d+개", token):
                continue
            local, target = token.split(" -> ")
            name = local.rsplit(" @L", 1)[0].split("::")[-1]
            other_path, target_line = target.rsplit("#L", 1)
            other = outlines[other_path]
            target_functions = other.definitions if is_header(path) else other.declarations
            if not any(fn.line == int(target_line) and fn.name == name for fn in target_functions):
                raise ValueError(f"대응 함수 줄이 일치하지 않습니다. {path}: {token}")


def validate_candidate(candidate, outlines, hashes):
    seen = set()
    with candidate.open(encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream, delimiter="\t")
        if tuple(reader.fieldnames or ()) != COLUMNS:
            raise ValueError("생성한 카드의 열 순서가 다릅니다.")
        for row in reader:
            path = row["경로"]
            if path not in hashes or path in seen:
                raise ValueError(f"생성한 카드의 경로가 중복되었거나 원본이 없습니다. {path}")
            seen.add(path)
            source_path = ROOT / path
            data = source_path.read_bytes()
            if digest(data) != hashes[path]:
                raise ValueError(f"생성 중 소스가 바뀌었습니다. {path}")
            validate_card(row, path, outlines, decode_cpp_source(data, source_path).splitlines())
    if seen != hashes.keys():
        raise ValueError("생성한 카드에서 파일이 빠졌습니다.")


def write_questions(index, output):
    if index.resolve() == output.resolve():
        raise ValueError("입력 헤더 색인과 출력 카드는 다른 경로를 사용해야 합니다.")
    parser = load_parser()
    old_output = file_digest(output)
    index_digest = file_digest(index)
    rows = read_header_index(index)
    check_membership(rows.keys())
    if output.resolve() in {p.resolve() for p in (ROOT / label for label in rows)}:
        raise ValueError("C++ 원본을 카드 TSV로 덮을 수 없습니다.")
    hashes = {}
    outlines = {}
    for path in rows:
        source_path = ROOT / path
        data = source_path.read_bytes()
        hashes[path] = digest(data)
        outlines[path] = SourceReader(parser, decode_cpp_source(data, source_path)).outline

    links = FunctionLinks(outlines)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=output.parent, prefix=f".{output.name}.", suffix=".tmp",
                                     delete=False) as temporary:
        candidate = Path(temporary.name)
    try:
        with candidate.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
            writer.writerow(COLUMNS)
            for path in rows:
                writer.writerow(make_card(path, rows, outlines[path], links))
        validate_candidate(candidate, outlines, hashes)
        check_membership(rows.keys())
        if file_digest(index) != index_digest or file_digest(output) != old_output:
            raise ValueError("생성 중 입력 색인 또는 출력 TSV가 바뀌었습니다. 기존 파일을 보존합니다.")
        if file_digest(candidate) != old_output:
            if old_output is None:
                # 새 경로에 다른 생성기가 먼저 출력한 파일도 보존한다. 두 파일은 같은 디렉터리에 있다.
                os.link(candidate, output)
            else:
                os.replace(candidate, output)
        print(f"{len(rows)}개 파일의 12열 질문 카드와 함수 줄을 확인했습니다. {output}")
    finally:
        candidate.unlink(missing_ok=True)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("header_index", type=Path)
    cli.add_argument("output", type=Path)
    options = cli.parse_args()
    try:
        write_questions(options.header_index, options.output)
    except (OSError, ValueError, KeyError, csv.Error) as error:
        print(f"질문 카드 생성 실패: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
