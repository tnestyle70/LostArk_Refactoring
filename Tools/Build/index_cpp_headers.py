"""자체 C/C++ 파일의 역할, 판단 근거, 소스 기호와 직접 include를 TSV로 기록한다."""
import argparse
import csv
import re
import subprocess
import xml.etree.ElementTree as ET
from collections import defaultdict
from pathlib import Path
from tempfile import NamedTemporaryFile

from cpp_source_domains import _cpp_code_mask, cpp_structure_functions, decode_cpp_source

ROOT = Path(__file__).resolve().parents[2]
PROJECTS = ('Client', 'ClientEditor', 'Engine', 'Shared', 'Server', 'Tools', 'Test', 'Study')
EXTENSIONS = {'.c', '.cc', '.cpp', '.cxx', '.h', '.hh', '.hpp', '.inl'}
EXCLUDED = {'external', 'thirdpartylib', 'assimp', 'directxtk', 'fx11', 'intermediate', 'bin', 'x64'}
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include\b', re.M)
INCLUDE_OPERAND = re.compile(r'[ \t]*(<[^>\n]+>|"[^"\n]+"|[\w()]+)')
TYPE = re.compile(r'(?:^|(?<=[{};]))[ \t]*(?:typedef[ \t]+)?(?:enum[ \t]+class|class|struct)[ \t]+'
                  r'(?:\w+_DLL[ \t]+)?(\w+)\b[^;{}\n]*(?:\n\s*)?\{', re.M)
HEADER = {'.h', '.hh', '.hpp'}
# 선언·정의와 소비를 실제로 대조한 파일이다. 타입 이름이 우연히 같은 다른 파일에는 전파하지 않는다.
REVIEWED = {
    'Client/Private/Tools/Developer/DeveloperToolRegistry.h': ('DEVELOPER_TOOL_REGISTRATION', '도구 ID와 활성화 함수, 허브·포커스 표시, 창 슬롯, Prepare 허용 여부 및 이 정보를 읽을 뷰를 선언한다.'),
    'Client/Private/Tools/Developer/DeveloperToolRegistry.cpp': ('Find_DeveloperTool', 'ID별 도구의 실제 지연 초기화 동작과 등록표를 보관하고, 허브 순서·포커스 순서·ID 조회를 제공한다.'),
    'Client/Default/Client.cpp': ('wWinMain', '제품 EXE의 진입점에서 런타임 호스트 생성 함수를 지정해 공통 창과 프레임을 시작한다.'),
    'ClientEditor/ClientEditor.cpp': ('wWinMain', 'Editor EXE의 진입점에서 편집기 호스트 생성 함수와 창 제목을 지정해 공통 실행 흐름으로 들어간다.'),
    'Client/Public/ClientEntry.h': ('CLIENT_FRAME_HOST_FACTORY', '두 EXE가 선택할 호스트 생성 함수 타입과 창 실행 입구를 선언한다.'),
    'Client/Default/ClientWindow.cpp': ('Run_Client', '프로세스 창을 등록·생성하고 Win32 메시지와 공통 프레임의 진입·종료 및 창 정리를 처리한다.'),
    'Client/Default/ClientFrameLoop.h': ('Run_Frames', '창이 준비된 뒤 선택한 호스트 생성 함수와 가속기 테이블을 프레임 루프에 넘기는 계약을 선언한다.'),
    'Client/Default/ClientFrameLoop.cpp': ('Run_Frames', '선택한 호스트로 CMainApp을 생성하고 프레임의 메시지·시간·Update·Render와 앱 수명을 관리한다.'),
    'Client/Public/ClientFrameHost.h': ('IClientFrameHost', '프레임마다 CMainApp이 런타임 또는 에디터 호스트에 맡길 입력·업데이트·렌더 계약을 선언한다.'),
    'Engine/Public/DataParser.h': ('CDataParser', '제한값에 따라 읽는 범용 JSON 파서와 JSON 값·배열·객체·형식 조회 계약을 선언한다.'),
    'Engine/Private/DataParser.cpp': ('Parse', 'JSON의 구문·크기·깊이 등을 검사해 Engine 값을 만들며 LostArk 도메인의 저장 필드는 소비자가 읽는다.'),
    'Client/Public/DataJson.h': ('CDataJson', '기존 Client 호출명이 같은 Engine 파서와 JSON 값·제한 타입을 가리키도록 별칭을 제공한다.'),
    'Client/Public/DataJsonFwd.h': ('DATA_JSON_VALUE', '값 전체 정의가 불필요한 Client 선언에서 Engine JSON 값의 전방 선언과 별칭을 제공한다.'),
    'Client/Public/EffectDataFormat.h': ('EFFECT_DOCUMENT_DESC', '저장 효과 문서의 원본 모델 미리보기·모델 큐·파티클·요소·소유자 제어 정보를 보관한다.'),
    'Client/Public/Effect_AuthoringDocument.h': ('Try_ApplyEffectMasterGroupTranslation', '저장 효과 값을 입력받아 초안의 그룹 이동과 선택 요소의 편집 필드를 반영하는 함수 계약을 선언한다.'),
    'Client/Private/EffectAuthoringPaths.cpp': ('Resolve', '효과 stable ID와 물리 stem의 양방향 대응을 읽고 저작·시퀀스 문서에서 구 파일과 새 파일의 충돌을 검사한다.'),
    'Client/Public/SequenceDataFormat.h': ('ARENA_SEQUENCE_DATA', '아레나 시퀀스의 원본 참조와 구간·길이·상태, 월드 시퀀스·카메라 샷·보스 패턴을 가리키는 트랙 값을 보관한다.'),
    'Client/Public/KoukuBundleData.h': ('KOUKU_SAYDON_COMPOSITION_BUNDLE', '쿠크 및 같은 형식을 사용하는 독립 Sequence의 번들과 패턴 배치 ID·시작 offset을 보관한다.'),
    'Client/Public/CompositionEditTypes.h': ('COMPOSITION_EDIT_COMMAND', '문서의 복사·붙여넣기·복제 명령과 호출이 끝날 때까지 공유할 불변 클립보드 전달 타입을 선언한다.'),
    'Client/Public/CompositionSequencerHost.h': ('COMPOSITION_SEQUENCER_EDIT', '선택·드래그 또는 문서 명령 중 하나를 담는 캔버스 입력과, 한 번의 렌더 동안 사용할 프레임 값을 선언한다.'),
    'Client/Private/Tools/Sequencer/SequencerDocument.cpp': ('Dispatch_DocumentCommand', '캔버스에서 받은 문서 명령을 한 번 전달하고, 기본 문서가 지원하지 않는 편집·삽입에 실패 상태를 돌려준다.'),
    'Client/Public/MovieDataFormat.h': ('SCENE', '직업 선택 무비의 장면과 intro·loop 구간, 시계·조명·재질·이펙트의 트랙과 키 값을 선언한다.'),
    'Client/Private/MovieDataFormat.cpp': ('SourceTimeMs', '구간과 이펙트 트랙의 시간 키를 보간하고 원본 시간·구간 시간·재생 길이를 환산한다.'),
    'Client/Public/MovieDataParser.h': ('CMovieDataParser', '무비 파일 또는 JSON 값과 Area ID를 검증해 장면 목록을 반환하는 입구를 선언한다.'),
    'Client/Private/MovieDataParser.cpp': ('Parse', '무비 JSON에서 Area 및 intro·loop 트랙을 검증한 뒤 성공한 장면 목록만 호출자에게 넘긴다.'),
    'Client/Public/CharacterDataFormat.h': ('CHARACTER_ACTOR_ENTRY', '캐릭터 목록에 저장하는 직업·모델·애니메이션·재질 설정을 선언한다.'),
    'Client/Public/MapDataFormat.h': ('MAP_PLACEMENT_RECORD', '맵의 배치 ID·원본 ID·모델 asset ID·위치·회전·크기·가시성과 인스턴스별 조명·바람 값을 보관한다.'),
    'Client/Public/ValtanDataFormat.h': ('VALTAN_PATTERN_TREE_VIEW', '발탄 전투·표현 원본을 결합한 패턴·stage·발동 조건·모션·표현 cue의 조회 값을 보관한다.'),
    'Client/Public/WorldObjectDataFormat.h': ('WORLD_SEQUENCE_TARGET_KIND', '월드 오브젝트 문서의 대상 종류와 템플릿·배치·모션·트랙 값을 선언한다.'),
    'Server/Public/ValtanDataFormat.h': ('VALTAN_TIMELINE_DEFINITION', '서버가 읽는 발탄 타임라인의 정의·행·패턴 행동과 해당 행이 적용할 아레나·소품 상태를 보관한다.'),
    'Server/Private/GameplayCatalog_Valtan.cpp': ('Parse_ValtanTimelineDefinition', '발탄의 게시 정의·occurrence·패턴 행동 행을 검사해 서버 타임라인 정의에 구성한다.'),
    'Server/Public/KoukuSaydonDataFormat.h': ('KOUKU_RAID_GATE_DEFINITION', '서버의 관문·패턴 흐름·도착 조건과 그룹별 게시 값을 선언하며 방은 이 정의를 읽어 진행한다.'),
    'Server/Private/GameplayCatalog_KoukuSaydon.cpp': ('Parse_KoukuRaidGate', '관문·빙고 특수 패턴·흐름 행의 필드 및 참조를 검사하여 서버 쿠크 관문 정의를 구성한다.'),
    'Client/Public/SequencerTool.h': ('CSequencerTool', '7개 카테고리의 세션을 차용하고 현재 패널 선택과 다음 프레임에 적용할 선택 요청을 보관한다.'),
    'Client/Private/SequencerTool.cpp': ('End_EditFrame', '현재 카테고리의 패널을 그리고 편집 동작을 해당 세션에 전달한 뒤 프레임을 닫는다.'),
    'Client/Public/CompositionWorkbenchTypes.h': ('COMPOSITION_CATEGORY', '콘텐츠 카테고리, 패널, 보스 선택, 공통 재생·정지·삭제 명령의 구분값을 선언한다.'),
    'Client/Public/CompositionWorkbenchSession.h': ('ICompositionWorkbenchSession', '시퀀서와 각 문서 세션 사이의 프레임·패널·상세·명령 계약을 선언한다.'),
    'Client/Public/SequencerDocument.h': ('ISequencerDocument', '문서·트랙·배치 ID를 차용하는 선택 뷰와 복사·삽입 등 편집 명령의 입구를 선언한다.'),
    'Client/Public/CompositionModel.h': ('COMPOSITION_TIMELINE', '표시에 쓸 카테고리별 트랙, 시간축의 Stage와 박스, 선택·읽기 전용 상태를 정의한다.'),
    'Client/Public/CompositionSequencer.h': ('CCompositionSequencer', '전방 선언한 시간축·박스를 입력으로 받아 화면 배치·드래그·다중 선택을 처리하고 문서에 편집 요청을 전달하는 캔버스를 선언한다.'),
    'Client/Private/Tools/Sequencer/CompositionSequencer.cpp': ('Rebuild_Layout', '입력 시간축으로 표시 행과 히트 영역을 만들고 사용자의 제스처를 문서에 돌려줄 편집 요청으로 바꾼다.'),
    'Client/Public/ActionWorkbenchSessions.h': ('CActionWorkbenchSessions', '시퀀서와 리소스 탐색기의 소유권, 도메인 세션 등록과 미리보기 연결을 선언한다.'),
    'Client/Public/BoxDetail.h': ('IBoxDetailSource', '선택된 문서의 상세 패널을 한 번의 호출 동안 빌려 그리는 계약을 선언한다.'),
    'Client/Public/Effect_Tool.h': ('CEffect_Tool', 'Effect 카테고리 세션의 리소스 탐색·소스 편집·미리보기와 이펙트 시퀀서 연결을 선언한다.'),
    'Client/Public/EffectAuthoringSequencer.h': ('CEffectAuthoringSequencer', '이펙트 편집 시간축의 배치·선택·상세 편집과 미리보기 재생 수명을 선언한다.'),
    'Client/Public/CharacterActionWorkbench.h': ('CCharacterActionWorkbench', '직업·스킬의 선택, 애니메이션·전투 행 초안, 캐릭터 미리보기와 저장 명령을 선언한다.'),
    'Client/Public/ValtanActionWorkbench.h': ('CValtanActionWorkbench', '발탄의 패턴·Stage 선택과 박스 편집, 밸런스 문서 변경 및 로컬 미리보기 요청을 연결한다.'),
    'Client/Public/KoukuSaydonActionWorkbench.h': ('CKoukuCompositionEditor', '쿠크 패턴 또는 독립 Sequence 한 문서의 초안·선택·이력·저장·미리보기 계약을 선언한다.'),
    'Client/Public/KoukuCompositionWorkbench.h': ('CKoukuCompositionWorkbench', '쿠크 패턴과 독립 Sequence의 편집 세션을 구분하고 두 세션이 읽을 설치 리소스 목록을 소유한다.'),
    'Client/Public/WorldObjectTool.h': ('CWorldObjectTool', '월드 오브젝트와 Motion·트랙을 편집하는 문서, 선택, Undo, 저작 저장 및 미리보기 상태를 선언한다.'),
    'Client/Private/Tools/Sequencer/ClassSelectionWorkbenchSession.cpp': ('CClassSelectionWorkbenchSession', 'Movie 패널의 박스 선택과 편집 입력을 모아 Level이 제공한 무비의 재생·검증·저장 명령에 전달한다.'),
    'Client/Private/Tools/Sequencer/ClassSelectionWorkbenchSession.h': ('CLASS_SELECTION_PREVIEW_CALLBACKS', 'Movie 세션과 Level 사이에서 주고받는 재생 관측값, 이름 있는 콜백과 세션 생성 입구를 선언한다.'),
    'Client/Private/Tools/Sequencer/SequencerAnimationBrowser.h': ('CSequencerAnimationBrowser', '설치된 물리 애니메이션 클립 검색·선택·표시 캐시와 보류한 미리보기 요청을 보관한다.'),
    'Client/Public/KoukuCompositionResources.h': ('KOUKU_COMPOSITION_RESOURCES', '쿠크·독립 Sequence 편집기가 함께 읽을 설치 애니메이션·표현 리소스 후보와 ID 색인을 보관한다.'),
    'Client/Public/KoukuSaydonDataFormat.h': ('KOUKU_SAYDON_COMPOSITION_DOCUMENT', '쿠크·독립 Sequence 저작 문서의 재사용 정의·패턴·폴더·번들·관문 실행 순서를 보관한다.'),
    'Client/Public/KoukuSaydonCompositionDocument.h': ('CKoukuSaydonCompositionDocument', '조합 문서의 로드·검증·원자적 저장 및 선택적 애니메이션 원본 참조의 계약을 선언한다.'),
    'Client/Private/Tools/Sequencer/KoukuCompositionParser.cpp': ('Parse_Document', '쿠크 조합 JSON에서 정의와 배치 배열을 읽고 ID·필드 검증을 거쳐 출력 문서를 구성한다.'),
    'Client/Private/Tools/Sequencer/KoukuCompositionCodec.cpp': ('Write_Patterns', '쿠크 저작 문서의 정의, 배치와 패턴 흐름을 보존해 JSON 저장 형식으로 쓴다.'),
    'Client/Public/BossCompositionDocument.h': ('CCompositionDocumentCatalog', '보스 descriptor와 아레나 저장값을 소유하는 문서, 두 문서의 검증·조회 및 한 쌍의 로드 계약을 선언한다.'),
    'Client/Public/WorldSequenceDocument.h': ('CWorldSequenceDocument', 'WORLD의 템플릿·배치·모션과 모델 슬롯·트랙을 담고 stable ID 조회·검증·문서 편집을 제공한다.'),
    'Client/Private/WorldSequenceDocument.cpp': ('Load_Text', 'WORLD 저작·실행 텍스트를 파싱해 템플릿·배치·트랙 대상과 범위를 검증한 뒤 문서에 반영한다.'),
    'Client/Private/ClassSelectionPresentation.cpp': ('Sample_Frame', 'Movie reader가 검증한 장면과 구간 시계로 현재 배우·카메라·재질·이펙트를 표본화하여 이번 프레임에 반영한다.'),
    'Client/Private/ClassSelectionPresentation_Authoring.cpp': ('Apply_AuthoringBox', 'Movie 상세 편집의 원본 ID와 세대를 재검사하고 미리보기 반영·Undo·저장·재로드를 처리한다.'),
    'Client/Public/PlayerSkillCatalog.h': ('CPlayerSkillCatalog', '피해·조준 정보와 콤보 Stage 시각을 담은 스킬 정의를 직업 슬롯 또는 스킬 ID로 조회하는 계약을 선언한다.'),
    'Client/Private/PlayerSkillCatalog.cpp': ('CPlayerSkillCatalog', 'Client 피해 프로필·플레이어 스킬·조준 JSON을 검증하고 직업 슬롯·스킬 ID로 조회할 카탈로그를 채운다.'),
    'Client/Private/BossCompositionDocument.cpp': ('Load_Pair', '보스 descriptor와 아레나 시퀀서 문서를 파싱해 짝을 검증하고 카탈로그에 전달한다.'),
    'Client/Private/KoukuSaydonPresentationPlayer_ProductData.cpp': ('Read_ProductPresentationRoot', '쿠크 제품 연출 파일 또는 승인된 시험 데이터를 읽어 재생에 쓸 문서·리소스·시간 구간을 검증한다.'),
    'Client/Private/EffectV2_Document.cpp': ('Write_AtomicFile', 'Effect V2의 이펙트·그룹·바인딩 JSON 읽기와 직렬화, 파일 교체를 구현한다.'),
    'Client/Private/EffectV2_Catalog.cpp': ('Load_ResourceSnapshot', 'Effect V2 리소스 후보·레이어와 그룹을 검증해 스냅샷을 만들고 발탄 런타임 바인딩을 갱신한다.'),
    'Client/Private/Loading_EffectDocumentParser.cpp': ('Write_Document', '이펙트 문서의 개별 element·모델 큐·소유자 제어 필드를 읽고 검증하거나 문서 형식에 맞춰 직렬화한다.'),
    'Client/Private/CharacterActionCombatDocument.cpp': ('Save_Atomic', '캐릭터 HitShapes 초안을 읽고 Collider 행 추가·삭제 요청과 기준 원본을 확인하여 파일을 교체한다.'),
    'Client/Private/ValtanCinematicCameraDocument.cpp': ('Stage_CameraDraft', '발탄 연출의 카메라 큐·키를 텍스트에서 읽고 수정한 큐를 검증해 문서로 직렬화한다.'),
    'Client/Private/WorldSequencePlayer.cpp': ('Load_PreparedArea', '준비된 Area 시퀀스와 월드 대상을 연결하고 Play·Update에서 Motion의 재생 시각과 상태를 갱신한다.'),
    'Client/Public/ClassSelectionTimeline.h': ('CLASS_MOVIE_TIMELINE', 'Movie 세션에 전달할 시간축과 박스의 복사본, 저작 세대·선택 복원값과 카메라 표본을 선언한다.'),
    'Client/Public/ClassSelectionPresentation.h': ('CClassSelectionPresentation', 'Movie 제품 재생기가 소유하는 배우·카메라·시간 상태와 저작 초안의 편집·저장 계약을 선언한다.'),
    'Server/Public/GameplayCatalog.h': ('CGameplayCatalog', '서버의 게시된 스킬·전투·보스 정의를 색인하고, 도메인 값 H를 사용해 고정 틱에 제공하는 로드·조회 계약을 선언한다.'),
    'Server/Private/GameplayCatalog.cpp': ('Load_PublishedKoukuProduct', '서버 Gameplay.bootstrap과 선택적 수치 게시 확인서, 쿠크 제품·시험 규칙을 로드하고 검증한다.'),
}

PROTOTYPE = re.compile(r'^[ \t]*(?:\[\[.*?]]\s*)?(?:virtual\s+|static\s+|inline\s+|constexpr\s+|extern\s+)*'
                       r'(?:const\s+)?[\w:]+(?:<[^;\n{}]+>)?[ \t*&]+(?:XM_CALLCONV[ \t]+)?'
                       r'(\w+)[ \t]*\([^;{}]*?\)[^;{}\n]*;', re.M)
VALUE = re.compile(r'^[ \t]*(?:inline\s+|static\s+|extern\s+|constinit\s+)*(?:const(?:expr)?\s+)'
                   r'[\w:<>, \t*&]+\s+(\w+)[ \t]*(?:\[[^]]*\][ \t]*)?(?:=|;|\{)', re.M)
ALIAS = re.compile(r'^\s*(?:using\s+(\w+)\s*=|typedef\s+[\w: \t*]+\s+(\w+)\s*;)', re.M)
MACRO = re.compile(r'^[ \t]*#[ \t]*define[ \t]+(\w+)', re.M)


def first_caption(source):
    lines = iter(enumerate(source.splitlines(), 1))
    for number, line in lines:
        first = line.strip()
        if not first or first == '#pragma once':
            continue
        if first.startswith('//'):
            comments = [first[2:].strip()]
            for _, following in lines:
                text = following.strip()
                if not text.startswith('//') or not text[2:].strip() or text[2:].strip().startswith(('호출', '대표 호출', '직접 호출', '생성 위치')):
                    break
                comments.append(text[2:].strip())
                if len(comments) == 3:
                    break
            return ' '.join(comments), number
        if first.startswith('/*'):
            return first[2:].partition('*/')[0].strip(), number
        break
    return '', 0


def file_role(path_label, code, caption, caption_line, symbols, functions, includes):
    reviewed = REVIEWED.get(path_label)
    if reviewed:
        anchor, role = reviewed
        definition = next((fn for fn in functions if fn['name'].split('::')[-1] == anchor), None)
        if definition:
            return role, f'직접 확인 · {anchor} (L{definition["start_line"]})'
        match = re.search(r'\b' + re.escape(anchor) + r'\b', code)
        if match:
            line = code.count('\n', 0, match.start()) + 1
            return role, f'직접 확인 · {anchor} (L{line})'

    # 헤더 첫 주석이 특정 include의 용도만 설명하는 경우에는 파일 전체 책임으로 승격하지 않는다.
    noise = ('#include', 'SDKDDKVer', '{{', 'Copyright', 'SPDX', '호출 위치', '사용 위치', 'stdafx.h',
             '표준 시스템 포함 파일', '한국어 학습용', '이름 공간', 'namespace', '선언을 사용', '타입을 사용',
             '형식을 사용', '사용한다.', '가져온다.', '필요하다.', '선언을 포함', '먼저 포함')
    if caption and not any(word in caption for word in noise) and len(caption) >= 13 and not caption.startswith(('/', '*', '--', '<')):
        return caption, f'파일 머리말 · L{caption_line}'

    def names(items):
        return ' · '.join(list(dict.fromkeys(items))[:3])

    path = Path(path_label)
    if functions:
        owner_methods = [(f['name'], f['name'].split('::')[-1]) for f in functions
                         if any(p in symbols for p in f['name'].split('::')[:-1])]
        public_methods = [method for name, method in owner_methods if not method.startswith('~')
                          and method not in symbols and method not in ('Create', 'Free', 'Clone')]
        if owner_methods and public_methods:
            owners = names(symbols)
            return f'{owners}의 멤버 함수를 구현한다. 대표 구현은 {names(public_methods)}이다.', '기계 도출 · 클래스 한정 함수 정의'
        return f'{names(f["name"] for f in functions)} 등의 함수를 구현한다.', '기계 도출 · 함수 정의 후보'
    if symbols:
        stem = path.stem.lower().replace('_', '')
        ordered = sorted(symbols, key=lambda name: name.lower().lstrip('ci').replace('_', '') != stem)
        return f'{names(ordered)} 타입의 정의를 제공한다.', '기계 도출 · class/struct/enum 정의'
    prototypes = list(dict.fromkeys(PROTOTYPE.findall(code))) if path.suffix in HEADER else []
    if prototypes:
        return f'{names(prototypes)} 함수의 호출 규약을 선언한다.', '기계 도출 · 함수 원형 후보'
    if path.suffix.lower() in HEADER:
        definitions, _ = cpp_structure_functions(code)
        if definitions:
            return f'{names(f["name"] for f in definitions)} 함수의 구현을 제공한다.', '기계 도출 · 헤더 안 함수 정의 후보'
    values = VALUE.findall(code)
    if values:
        return f'{names(values)} 등 이름 있는 값의 선언·정의를 둔다.', '기계 도출 · const/constexpr 선언'
    aliases = [left or right for left, right in ALIAS.findall(code)]
    if aliases:
        return f'{names(aliases)} 등 타입 별칭을 정의한다.', '기계 도출 · using/typedef'
    macros = MACRO.findall(code)
    if macros:
        return f'{names(macros)} 등 전처리 이름을 정의한다.', '기계 도출 · #define'
    if includes:
        return f'{names(includes)} 헤더를 직접 포함한다. 별도 구현 역할은 확인하지 않았다.', '기계 도출 · 직접 include만 확인'
    if not code.strip() or all(line.strip() in ('', '#pragma once') for line in code.splitlines()):
        return f'{path.name}에는 적용할 C++ 선언·정의가 없다.', '소스 본문 · 빈 파일 또는 주석만 존재'
    return f'{path.parent.as_posix()}에 속한 {path.name}의 선언·구현 세부는 원문에서 확인한다.', '경로만 확인 · 역할 미판정'


def repository_files():
    # Git에 올리기 전 작업 중인 새 소스도 포함하고, 삭제된 이전 경로는 제외한다.
    result = subprocess.check_output(['git', 'ls-files', '-z', '--cached', '--others',
                                      '--exclude-standard', '--', *PROJECTS], cwd=ROOT)
    return sorted({ROOT / name for name in result.decode('utf-8').split('\0')
                   if name and not EXCLUDED.intersection(part.lower() for part in Path(name).parts)})


def visual_studio_groups(filter_paths):
    # 같은 CPP를 제품과 검증 프로젝트가 함께 컴파일하면 두 소속을 모두 기록한다.
    groups = defaultdict(list)
    for filters in filter_paths:
        document = ET.parse(filters).getroot()
        for kind in ('ClCompile', 'ClInclude'):
            for entry in document.iterfind('.//{*}' + kind):
                path = (filters.parent / entry.attrib['Include']).resolve()
                domain = entry.findtext('{*}Filter') or ''
                groups[path].append(filters.name.split('.')[0] + ('/' + domain if domain else ''))
    return groups


def source_row(path, groups):
    source = decode_cpp_source(path.read_bytes(), path)
    path_label = path.relative_to(ROOT).as_posix()
    # 현재 구성의 전처리 결과와 별개로 조건부 include도 원문 그대로 노출한다.
    code = _cpp_code_mask(source)
    functions = []
    if path.suffix.lower() in HEADER:
        symbols = dict.fromkeys(TYPE.findall(code))
    else:
        functions, _ = cpp_structure_functions(source)
        # 함수 안에서 호출한 다른 클래스는 이 파일의 구현 소유자로 올리지 않는다.
        owners = (part for fn in functions for part in fn['name'].split('::')[:-1])
        symbols = dict.fromkeys(part for part in owners if re.fullmatch(r'C[A-Z]\w*', part))
        if not symbols:
            symbols = dict.fromkeys(fn['name'] for fn in functions)
    # 문자열·주석의 가짜 지시문을 제외한 뒤 같은 원본 오프셋에서 피연산자만 가져온다.
    includes = {}
    for directive in INCLUDE.finditer(code):
        operand = INCLUDE_OPERAND.match(source, directive.end())
        if operand:
            includes[operand.group(1)] = None
    first = next((line.strip() for line in source.splitlines()
                  if line.strip() and line.strip() != '#pragma once'), '')
    if first.startswith(('//', '/*')):
        caption = first[2:].removesuffix('*/').strip()
    elif path.suffix == '.inl' and first.startswith(('constexpr ', 'static constexpr ')):
        caption = first.split('=', 1)[0].strip()
    else:
        caption = ''
    description, line = first_caption(source)
    role, evidence = file_role(path_label, code, description, line, symbols, functions, includes)
    return (path_label, ' | '.join(groups.get(path, ())), ' | '.join(symbols), caption,
            ' '.join(includes) or '—', role, evidence)


def write_index(output):
    files = repository_files()
    groups = visual_studio_groups(p for p in files if p.name.endswith('.vcxproj.filters') and p.is_file())
    stage = NamedTemporaryFile('w', encoding='utf-8', newline='', dir=output.parent, delete=False)
    temporary = Path(stage.name)
    try:
        with stage:
            writer = csv.writer(stage, delimiter='\t', lineterminator='\n')
            writer.writerow(('경로', 'VS 프로젝트/필터', '정의 타입·구현 클래스·함수 후보', '파일 첫 설명 또는 상수 선언',
                             '직접 include', '파일 역할', '역할 근거'))
            for path in files:
                if path.suffix.lower() in EXTENSIONS and path.is_file():
                    writer.writerow(source_row(path, groups))
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    write_index(parser.parse_args().output)
