"""분리 문서와 기존 도구 입력을 ID로 결합한다. --save는 Invoke-Catalog.ps1의 쓰기 잠금 안에서 호출한다."""
from __future__ import annotations

import argparse
import collections
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from documents import Changes, encoded, fail, fingerprint, parse
from layout import label, sections
import effects

ROOT = Path(__file__).resolve().parents[2]
RECEIPT = 'Balance/Reference/Official/2026-08-05.balance-provenance.receipt.json'
FORMAT = 'lostark.authoring-sections'
BASE = 'Catalog/_internal/'
CINEMATIC_NAMES = BASE + 'CinematicNames.json'


def cinematic_names(changes):
    # 이름은 최초 한 번만 부여한다. 도구에서 이후 표시명을 바꿔도 같은 정의를 계속 가리킨다.
    doc = changes.read('Compositions/Sequences/KoukuSaydonSequenceComposition.json')
    names = {}
    used = set()
    for resource in doc['presentationResources']:
        raw = resource['resourceId']
        if not re.search(r'[0-9a-f]{16,}|lv_lut_', raw, re.I):
            continue
        stem = '@' + label(resource['displayName'])[:70]
        key = stem
        n = 1
        while key.casefold() in used:
            n += 1
            key = f'{stem}_{n}'
        names[raw] = key
        used.add(key.casefold())

    for resource in doc['presentationResources']:
        asset = resource.get('assetId', '')
        if asset and asset not in names and re.search(r'event\.[a-f0-9]{16,}\.wav$', asset, re.I):
            stem = '@Sound/' + label(resource['displayName'].split('/')[-1])
            key = stem
            n = 1
            while key.casefold() in used:
                n += 1
                key = f'{stem}_{n}'
            names[asset] = key
            used.add(key.casefold())

    def visit(value):
        if isinstance(value, dict):
            for item in value.values():
                visit(item)
        elif isinstance(value, list):
            for item in value:
                visit(item)
        elif isinstance(value, str) and value not in names and 'lv_lut_' in value.lower():
            alias = re.sub('lv_lut_midnightc_ed', 'KoukuSaydon', value, flags=re.I)
            alias = re.sub('lv_lut_heartrb_ed', 'Valtan', alias, flags=re.I)
            if alias != value:
                names[value] = '@' + alias
    visit(doc)
    if len(set(names.values())) != len(names):
        fail('컷신 표시 이름 중복')
    return names


def translate(value, names):
    if not names:
        return value
    if isinstance(value, str):
        if value.startswith('@') and value not in names:
            fail(f'미등록 컷신 참조 {value}')
        return names.get(value, value)
    if isinstance(value, list):
        return [translate(item, names) for item in value]
    if isinstance(value, dict):
        return {key: translate(item, names) for key, item in value.items()}
    return value


def registry(changes, domains):
    specs = collections.defaultdict(list)
    for domain, file, key, identity, path in sections(changes.root, changes.read):
        if not domains or domain in domains:
            specs[domain].append((file + '.json', key, identity, path))
    if set(domains) - specs.keys() - {"Effects"}:
        fail(f'알 수 없는 분류 {set(domains) - specs.keys()}')
    return specs


def fields(row):
    # 변경 기준을 키별로 보관한다. 직업과 피해량처럼 독립적으로 편집한 값은 각각 살린다.
    return {key: fingerprint(value) for key, value in row.items()}


def merge(row, old, saved, path):
    if not isinstance(saved, dict):
        fail(f'필드 기준 누락 {path}')
    result = {}
    live, draft = fields(old), fields(row)
    for key in dict.fromkeys([*old, *row]):
        if live.get(key) == draft.get(key) or draft.get(key) == saved.get(key):
            selected = old
        elif live.get(key) == saved.get(key):
            selected = row
        else:
            fail(f'동일 필드에 양쪽 변경이 있음 {path}.{key}')
        if key in selected:
            result[key] = selected[key]
    return result


def export(changes, specs):
    paths = set()
    for domain, entries in specs.items():
        names = {}
        if domain == 'Cinematics':
            names = cinematic_names(changes)
            changes.add(CINEMATIC_NAMES, names)
        catalog = {'schema': FORMAT, 'formatVersion': 1, 'sections': []}
        baseline = {}
        for file, field, key, path in entries:
            rows = changes.read(file)[field]
            files = {}
            for row in rows:
                human = translate(row, names)
                identity = str(human[key])
                relative = path(row) + '.json'
                if key == 'resourceId' and identity.startswith('@'):
                    relative = 'Cinematics/KoukuSaydon/Resources/' + label(identity[1:]) + '.json'
                if identity in files or relative.casefold() in paths:
                    fail(f'중복 ID 또는 경로 {identity} {relative}')
                files[identity] = relative
                paths.add(relative.casefold())
                changes.add(relative, human)
                baseline[relative] = fields(row)
            catalog['sections'].append({'source': file, 'field': field, 'id': key, 'files': files})
        changes.add(f'Catalog/{domain}.json', catalog)
        changes.add(BASE + domain + '.json', baseline)
    return len(paths)


def validate_type(original, value, at):
    if isinstance(original, bool) or isinstance(value, bool):
        if type(original) is not type(value):
            fail(f'불리언 타입 변경 {at}')
    elif isinstance(original, (int, float)):
        if type(value) not in (int, float):
            fail(f'숫자 타입 변경 {at}')
    elif original is not None and not isinstance(value, type(original)):
        fail(f'자료형 변경 {at}')
    if isinstance(original, dict):
        if original.keys() != value.keys():
            fail(f'필드 추가 또는 누락 {at} {original.keys() ^ value.keys()}')
        for key in original:
            validate_type(original[key], value[key], at + '.' + key)
    if isinstance(original, list):
        if len(original) != len(value):
            fail(f'배열 길이 변경은 해당 도구의 추가·삭제 명령 필요 {at}')
        for i, (old, new) in enumerate(zip(original, value)):
            validate_type(old, new, f'{at}[{i}]')


def assemble(changes, specs, mode):
    sources = {}
    pending = set()
    seen = set()
    changes_from_tools = 0
    for domain, entries in specs.items():
        names = changes.read(CINEMATIC_NAMES) if domain == 'Cinematics' else {}
        reverse = {alias: raw for raw, alias in names.items()}
        if len(reverse) != len(names):
            fail('중복된 별칭')
        manifest = changes.read(f'Catalog/{domain}.json')
        baseline_file = BASE + domain + '.json'
        hashes = changes.read(baseline_file)
        if manifest.keys() != {'schema', 'formatVersion', 'sections'} or (
                manifest['schema'], manifest['formatVersion']) != (FORMAT, 1):
            fail(f'지원하지 않는 목록 {domain}')
        members = set()
        for section, (file, field, key, _) in zip(manifest['sections'], entries, strict=True):
            if section.keys() != {'source', 'field', 'id', 'files'} or (
                    section['source'], section['field'], section['id']) != (file, field, key):
                fail(f'목록과 호환 입력 불일치 {domain} {file} {field}')
            if file not in sources:
                sources[file] = changes.read(file)
            rows = sources[file][field]
            files = section['files']
            ids = [str(translate(row[key], names)) for row in rows]
            if len(set(ids)) != len(ids) or set(ids) != files.keys():
                fail(f'고정 ID 추가·삭제는 기존 도구와 목록을 함께 이관해야 함 {file} {field}')
            # 호환 문서의 순서와 분리하지 않은 나머지 필드는 그대로 유지한다.
            for index, (identity, original) in enumerate(zip(ids, rows)):
                path = files[identity]
                if path.casefold() in seen or path not in hashes:
                    fail(f'경로 중복 또는 변경 {path}')
                members.add(path)
                seen.add(path.casefold())
                row = translate(changes.read(path), reverse)
                if not isinstance(row, dict) or row.get(key) != original[key] or type(row[key]) != type(original[key]):
                    fail(f'고정 ID 불일치 {path} {key}')
                before = hashes[path]
                legacy = fields(original)
                edited = fields(row)
                if mode == 'check' and legacy == edited and legacy != before:
                    fail(f'변경된 기준을 다시 저장해야 함 {path}')
                if legacy != edited:
                    if before == edited:
                        changes_from_tools += 1
                        if mode == 'save':
                            changes.replace(path, encoded(translate(original, names)))
                    elif before == legacy:
                        validate_type(original, row, path)
                        pending.add(file)
                        rows[index] = row
                    else:
                        joined = merge(row, original, before, path)
                        validate_type(original, joined, path)
                        pending.add(file)
                        rows[index] = joined
                        if mode == 'save':
                            changes.replace(path, encoded(translate(joined, names)))
                    if mode == 'check' or (mode == 'ready' and before != edited):
                        fail(f'저장되지 않은 변경 {path} {file} - 실행 전 Invoke-Catalog.ps1 -Mode Save 필요')
                hashes[path] = fields(rows[index])
        if members != hashes.keys():
            fail(f'등록 누락 {domain}')
        if mode == 'save':
            changes.replace(baseline_file, encoded(hashes))

    for file in sorted(pending):
        candidate = encoded(sources[file])
        if fingerprint(parse(candidate)) != fingerprint(sources[file]):
            fail(f'저장 전 재해석 실패 {file}')
        changes.replace(file, candidate)
    return len(seen), pending, changes_from_tools


def validate_overlay(changes, pending):
    """Save 직전 기존 게시기가 임시 입력을 검사한다. 보상과 스탯의 운영 출력은 교체하지 않는다."""
    gameplay = any(file.startswith('Balance/') for file in pending)
    items = 'Items/ItemCatalog.json' in pending
    v2 = any(file.startswith('Effects/V2/') for file in pending)
    vehicles = any(file in pending for file in ('Actors/VehicleCatalog.json', 'Vehicles/VehicleProfiles.json'))
    titles = 'Titles/HonorTitles.json' in pending
    if not any((items, gameplay, v2, vehicles, titles)):
        return
    out = ROOT / 'out/ReadableData'
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as destination:
        stage = Path(destination)
        for file in pending:
            target = stage / 'Data' / file
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(changes.after[file])

        def execute(command):
            result = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            output = result.stdout.decode('utf-8', errors='replace').strip()
            if result.returncode:
                fail(f'{command[0]} {result.returncode} {output[-3000:]}')
            if output:
                print(output[-800:])

        def run(name, *args):
            script = ROOT / 'Tools/GameplayPipeline' / (name + '.ps1')
            execute(['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass',
                     '-File', str(script), '-InputOverlayRoot', str(stage), *args])
        if v2:
            effects.stage_validation(changes, stage)
            execute([sys.executable, '-B', '-X', 'utf8', str(ROOT / 'Tools/EffectToolV2/validate_effect_v2.py'),
                     '--repository-root', str(stage), '--resource-root', str(ROOT / 'Client/Bin/Resources')])
        if items:
            run('Publish-ItemCatalog', '-Mode', 'Validate')
        if vehicles:
            run('Publish-VehicleProfiles', '-Mode', 'Validate')
        if titles:
            run('Publish-HonorTitles', '-Mode', 'Validate')
        if gameplay:
            changes.capture(RECEIPT)
            run('Update-BalanceProvenanceReceipt')
            run('Publish-GameplayBalance', '-Mode', 'Validate', '-BalanceProfile', 'Retail')
            changes.replace(RECEIPT, (stage / 'Data' / RECEIPT).read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group(required=True)
    for mode in ('export', 'check', 'validate', 'ready', 'save'):
        modes.add_argument('--' + mode, dest='mode', action='store_const', const=mode)
    parser.add_argument('--domain', action='append', default=[])
    args = parser.parse_args()
    if args.mode == 'save' and os.getppid() != int(os.getenv('LOSTARK_CATALOG_WRITER', '0')):
        fail('Save requires Invoke-Catalog.ps1 -Mode Save')
    changes = Changes(ROOT / 'Data')
    specs = registry(changes, args.domain)
    include_effects = not args.domain or 'Effects' in args.domain
    groups, group_files, updates = effects.prepare(changes, args.mode) if include_effects else (0, set(), 0)
    if args.mode == 'export':
        count = export(changes, specs) + groups
        changes.commit()
        print(f'Export {len(specs) + int(include_effects)} catalogs, {count} documents, {len(changes.after)} created')
        return
    count, pending, tools = assemble(changes, specs, args.mode)
    pending.update(group_files)
    count += groups
    tools += updates
    if args.mode in ('validate', 'save'):
        validate_overlay(changes, pending)
    if args.mode == 'save':
        changes.commit()
    print(f'{args.mode} {len(specs) + int(include_effects)} catalogs, {count} documents, '
          f'{len(pending)} changed sources, {tools} rows updated in tools')


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError, AttributeError, subprocess.CalledProcessError) as error:
        sys.exit(f'Authoring catalog: {error}')
