"""V2 leaf는 기존 단일 파일에서 편집한다. 조합 문서는 읽기 쉬운 요소 이름과 원본 참조를 보관한다."""
from __future__ import annotations

from copy import deepcopy

from documents import encoded, fail, fingerprint
from layout import label

MANIFEST = 'Catalog/Effects.json'
STATE = 'Catalog/_internal/Effects.json'


def human_name(group):
    if group.startswith('boss.valtan.'):
        return 'Effects/Boss/Valtan/' + label(group[12:]) + '.json'
    sub = group.removeprefix('boss.kouku.').removeprefix('kouku.')
    return 'Effects/Boss/KoukuSaydon/' + label(sub) + '.json'


def display(doc, aliases):
    """이름을 이미 발급한 요소는 리소스 교체 후에도 기존 이름을 유지한다."""
    lookup = {value: key for key, value in aliases.items()}
    result = {key: value for key, value in doc.items() if key != 'children'}
    result['schema'] = 'lostark.effect-elements'
    result['formatVersion'] = 1
    elements = []
    for child in doc['children']:
        raw = child['childId']
        if raw not in lookup:
            stem = child['resource']['id'].removeprefix('boss.').removeprefix('kouku.').removeprefix('valtan.')
            name = stem
            suffix = 1
            while name in aliases:
                suffix += 1
                name = f'{stem}.{suffix}'
            aliases[name] = raw
            lookup[raw] = name
        elements.append({'elementId': lookup[raw], **{k: v for k, v in child.items() if k != 'childId'}})
    result['elements'] = elements
    return result


def restore(source, aliases):
    result = {key: value for key, value in source.items() if key != 'elements'}
    if 'children' in result or type(source['elements']) is not list:
        fail(f"조합 요소 형식 오류 {source.get('groupId')}")
    if result.get('schema') != 'lostark.effect-elements' or result.get('formatVersion') != 1:
        fail(f"지원하지 않는 요소 문서 {result.get('groupId')}")
    result['schema'] = 'lostark.effect-v2-group'
    result['formatVersion'] = 2
    children = []
    seen = set()
    for item in source['elements']:
        key = item['elementId']
        if not isinstance(key, str) or not key or key in seen or 'childId' in item:
            fail(f'요소 ID 오류 {key}')
        seen.add(key)
        raw = aliases.setdefault(key, 'child.' + key)
        children.append({'childId': raw, **{k: v for k, v in item.items() if k != 'elementId'}})
    result['children'] = children
    return result


def prepare(changes, mode):
    base = changes.root / 'Effects/V2'
    leaves = {p.name.removesuffix('.effectv2.json'): p.relative_to(changes.root).as_posix()
              for p in sorted((base / 'Authored').glob('*.effectv2.json'))}
    groups = {p.name.removesuffix('.effectv2group.json'): p.relative_to(changes.root).as_posix()
              for p in sorted((base / 'Groups').glob('*.effectv2group.json'))}
    previous = {} if mode == 'export' else changes.read(STATE)
    manifest = {'schema': 'lostark.effect-library', 'formatVersion': 1,
                'groupDocuments': {key: human_name(key) for key in groups}, 'leafDocuments': leaves,
                'v1': 'Effects/EffectCatalog.json', 'sequences': 'Effects/Sequences',
                'placements': 'Effects/V2/Bindings'}
    if previous.keys() - groups.keys():
        fail('도구에서 삭제한 조합이 있음. 기존 분리 문서와 원본의 삭제를 확인하세요.')
    if mode not in ('export', 'save') and changes.read(MANIFEST) != manifest:
        fail('이펙트 목록이 변경됨. Save JSON으로 새 조합을 등록하세요.')
    result = {}
    pending = set()
    updated = 0
    for key, file in groups.items():
        path = manifest['groupDocuments'][key]
        live = changes.read(file)
        if live['groupId'] != key or live.get('schema') != 'lostark.effect-v2-group' or live.get('formatVersion') != 2:
            fail(f'파일 이름과 조합 ID 불일치 {file}')
        state = previous.get(key)
        aliases = deepcopy(state['names']) if state else {}
        readable = display(live, aliases)
        if state is None:
            changes.add(path, readable)
            if fingerprint(restore(readable, aliases)) != fingerprint(live):
                fail(f'조합 왕복 오류 {file}')
        else:
            draft = changes.read(path)
            base_hash = state['saved']
            candidate = restore(draft, aliases)
            if candidate.get('groupId') != key:
                fail(f'조합 ID 변경 {path}')
            old_hash, new_hash = fingerprint(live), fingerprint(candidate)
            if mode == 'check' and (old_hash != new_hash or base_hash != old_hash):
                fail(f'조합 기준 변경 {path}')
            if old_hash != new_hash:
                if new_hash == base_hash:
                    updated += 1
                    if mode == 'save':
                        changes.replace(path, encoded(readable))
                elif old_hash == base_hash:
                    if mode == 'ready':
                        fail(f'미저장 조합 {path}')
                    live = candidate
                    pending.add(file)
                    changes.replace(file, encoded(candidate))
                else:
                    fail(f'양쪽에서 조합을 편집함 {path}')
        result[key] = {'saved': fingerprint(live), 'names': aliases}
    if mode == 'export':
        changes.add(MANIFEST, manifest)
        changes.add(STATE, result)
    elif mode == 'save':
        changes.replace(MANIFEST, encoded(manifest))
        changes.replace(STATE, encoded(result))
    return len(groups), pending, updated


def stage_validation(changes, stage):
    """실제 V2 검증기의 보스·본·텍스처 검사를 바뀐 후보에도 적용한다."""
    files = [p.relative_to(changes.root).as_posix()
             for p in (changes.root / 'Effects/V2').rglob('*.json')]
    files += ['Valtan/Valtan.gameplay.json', 'Valtan/Valtan.presentation.json',
              'Valtan/Valtan.legacy-compatibility.json', 'Actors/BossCatalog.json',
              'Animation/Authored/Valtan/Valtan.patternbindings.json']
    for file in files:
        raw = changes.after.get(file) or changes.capture(file)
        if raw is None:
            fail(f'검증 입력 누락 {file}')
        target = stage / 'Data' / file
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(raw)
