"""이미 파일 단위인 자료와 게시 결과를 찾는 읽기 전용 경로 목록. 본문이나 실행 데이터는 만들지 않는다."""
from __future__ import annotations

import argparse
import json
from collections import defaultdict
from pathlib import Path

from documents import Changes, encoded, fail

ROOT = Path(__file__).resolve().parents[2]
SCHEMA = 'lostark.authoring-directory'


def directory(changes):
    data = changes.root
    listings = {}

    def page(path, **fields):
        listings[path] = {'schema': SCHEMA, 'formatVersion': 1, **fields}

    root = 'Bosses/KoukuSaydon'
    active = changes.read(root + '/Active.json')
    revision = root + '/Revision_' + str(active['revision'])
    gates = {}
    for number in range(1, 4):
        lane = f'Gate{number}'
        name = f'{number}관문'
        doc = 'Raids/KoukuSaydon/' + lane + '.json'
        gates[name] = doc
        groups = {}
        for part in ([lane, 'Gate3/Bingo'] if number == 3 else [lane]):
            paths = sorted((data / revision / part).glob('*/Pattern.json'))
            if not paths:
                fail(f'빈 관문 {part}')
            groups['빙고' if part.endswith('Bingo') else '패턴'] = [
                path.relative_to(data / revision).as_posix() for path in paths]
        page(doc, displayName='쿠크세이튼 ' + name, map='Maps/KoukuSaydon/Map.json',
             active=root + '/Active.json', relativeToActiveRevision=groups)
    valtan = changes.read('Bosses/Valtan/Boss.json')
    page('Raids/Valtan/Raid.json', displayName='발탄', map='Maps/Valtan/Map.json',
         boss='Bosses/Valtan/Boss.json',
         patterns=['Bosses/Valtan/Patterns/' + key + '.json' for key in valtan['patterns']])
    page('Catalog/Raids.json', raids={'쿠크세이튼': gates, '발탄': 'Raids/Valtan/Raid.json'})

    for domain in ('UI', 'Guide', 'Camera', 'AI', 'Customizing', 'Sound', 'Rendering', 'Animation'):
        files = defaultdict(list)
        for path in sorted((data / domain).rglob('*.json')):
            rel = path.relative_to(data / domain)
            # 분리한 수치·프로필과 각 스킬의 원본은 전용 목록에서 찾는다.
            if rel.parts[0] in ('Lights', 'Profiles', 'Esther') or (
                    domain == 'Animation' and path.name.endswith(('.skillbindings.json', '.cancelwindows.json'))):
                continue
            files[rel.parts[0] if len(rel.parts) > 1 else 'Common'].append(path.relative_to(data).as_posix())
        page(f'Catalog/Library/{domain}.json', documents=files)

    # V1은 파일 하나가 요소들의 조합이다. 모든 텍스처와 수치의 두 번째 본문을 만들지 않는다.
    v1 = defaultdict(list)
    for file in sorted((data / 'Effects/Authored').glob('*.effect.json')):
        owner = file.name.removeprefix('effect.').split('.')[0]
        category = {'kouku': 'KoukuSaydon', 'koukusaydon': 'KoukuSaydon'}.get(owner, owner)
        v1[category].append(file.relative_to(data).as_posix())
    for category, files in v1.items():
        page(f'Catalog/Library/Effects/{category}.json', definitions=files)

    page('Catalog/Library/Effects.json',
         elements={key: f'Catalog/Library/Effects/{key}.json' for key in v1},
         sequences=[p.relative_to(data).as_posix() for p in sorted((data / 'Effects/Sequences').glob('*.json'))],
         typed='Catalog/Effects.json')
    domains = changes.read('Catalog/Characters.json')['sections']
    files = domains[0]['files']
    for path in files.values():
        owner = Path(path).parent
        page((owner / 'SkillList.json').as_posix(),
             character=path, stats=(owner / 'Stats.json').as_posix(), retailStats=(owner / 'RetailStats.json').as_posix(),
             skills=[p.relative_to(data).as_posix() for p in sorted((data / owner / 'Skills').glob('*/Skill.json'))])

    # 역할별 게시기는 서로 다른 대상에 쓴다. 실제 배포 위치를 복제하지 않고 품목별로 보여준다.
    graph = json.loads((ROOT / 'Tools/Build/BuildDomains.json').read_bytes())
    for role in ('Client', 'Server'):
        target = role + '/Bin/DataFiles/'
        publications = {}
        for domain in graph['domains']:
            outputs = [p[len(target):] for p in domain['outputs'] if p.startswith(target)]
            if outputs:
                publications[domain['id']] = outputs
        page(f'Published/{role}/Manifest.json', repositoryDirectory=target, outputs=publications)
    return listings


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--update', action='store_true')
    args = parser.parse_args()
    changes = Changes(ROOT / 'Data')
    listings = directory(changes)

    def check(value):
        if isinstance(value, str) and value.endswith('.json') and value not in listings:
            if value.startswith(('Gate1/', 'Gate2/', 'Gate3/')):
                revision = changes.read('Bosses/KoukuSaydon/Active.json')['revision']
                value = f'Bosses/KoukuSaydon/Revision_{revision}/' + value
            if not (changes.root / value).is_file():
                fail(f'목록에서 참조한 파일 누락 {value}')
        if isinstance(value, dict):
            for item in value.values():
                check(item)
        if isinstance(value, list):
            for item in value:
                check(item)

    for path, doc in listings.items():
        if not path.startswith('Published/'):
            check(doc)
        if changes.capture(path) and changes.read(path).get('schema') != SCHEMA:
            fail(f'사용자 파일 보존 {path}')
        changes.replace(path, encoded(doc))
    if changes.after and not args.update:
        fail(f'목록 갱신 필요 {list(changes.after)}')
    changes.commit()
    print(f'{len(listings)} directories, {len(changes.after)} updated')


if __name__ == '__main__':
    main()
