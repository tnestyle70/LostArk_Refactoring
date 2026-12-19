"""저작 정본의 JSON 토큰은 원문에서 읽고, 들여쓰기와 줄 배치만 공통 편집 규칙을 따른다."""
from __future__ import annotations

import argparse
import codecs
import re
from pathlib import Path

from documents import Changes, parse, pretty

ROOT = Path(__file__).resolve().parents[2]

# Guide 게시기의 Read-Bundle과 탈것 저작기의 SPEC가 읽는 파일만 허용한다.
# 게시본, 원문 해시로 잠긴 스키마·영수증, 사용자 저장과 대량 배치는 이 경로로 들어오지 않는다.
GROUPS = {
    'guide': ('Data', {
        'Guide/GuideCatalog.json': 'lostark.guide-catalog',
        'Guide/DimensionMaster/Placement.json': 'lostark.guide-placement',
        'Guide/DimensionMaster/Prompts.json': 'lostark.guide-prompts',
        'Guide/DimensionMaster/Triggers.json': 'lostark.guide-triggers',
        'Guide/DimensionMaster/Combat.json': 'lostark.guide-combat',
    }),
    'vehicle-skills': ('Tools', {
        'VehiclePipeline/VehicleSkills.spec.json': 'lostark.vehicle-skill-source-spec',
    }),
}

# parse로 문법과 중복 키를 먼저 확인한다. 문자열 안의 공백과 이스케이프는 한 토큰이다.
TOKEN = re.compile(r'"(?:\\.|[^"\\])*"|[{}\[\],:]|[^{}\[\],:" \t\r\n]+')


def format_source(raw: bytes, schema: str) -> bytes:
    value = parse(raw)
    version = value.get('formatVersion') if isinstance(value, dict) else None
    if type(version) is not int or version != 1 or value.get('schema') != schema:
        raise ValueError(f'{schema} 버전 1 문서가 필요하다.')

    text = raw.decode('utf-8-sig')
    newline = '\r\n' if '\r\n' in text else '\n'
    remaining = text.replace(newline, '')
    if '\r' in remaining or '\n' in remaining:
        raise ValueError('개행이 섞여 있어 원문을 유지한다.')

    # pretty는 배치만 정한다. 0.10, -0, 1e+2와 \u 표기 등은 원문의 철자를 그대로 둔다.
    tokens = TOKEN.findall(text)
    source = iter(tokens)
    layout = pretty(value)
    result = TOKEN.sub(lambda _: next(source, ''), layout)
    if TOKEN.findall(result) != tokens:
        raise ValueError('토큰 또는 순서가 달라져 저장하지 않는다.')

    if text.endswith(newline):
        result += '\n'
    bom = codecs.BOM_UTF8 if raw.startswith(codecs.BOM_UTF8) else b''
    formatted = bom + result.replace('\n', newline).encode('utf-8')
    if parse(formatted) != value:
        raise ValueError('서식 변경 후 파싱 결과가 달라져 저장하지 않는다.')
    return formatted


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('group', choices=GROUPS)
    parser.add_argument('--write', action='store_true', help='변경 전 사본을 남긴 뒤 저작 원본만 교체한다.')
    args = parser.parse_args()
    folder, documents = GROUPS[args.group]
    changes = Changes(ROOT / folder)

    # 묶음 전체를 먼저 확인한다. 읽은 뒤 다른 편집기가 저장했다면 Changes가 교체를 거부한다.
    for name, schema in documents.items():
        raw = changes.capture(name)
        if raw is None:
            raise FileNotFoundError(name)
        try:
            changes.replace(name, format_source(raw, schema))
        except ValueError as error:
            raise ValueError(f'{name} — {error}') from error

    for name in changes.after:
        print(f'{folder}/{name}')
    print(f'{args.group} 문서 {len(documents)}개 중 서식 차이 {len(changes.after)}개')
    if args.write:
        changes.commit()
        return 0
    return int(bool(changes.after))


if __name__ == '__main__':
    raise SystemExit(main())
