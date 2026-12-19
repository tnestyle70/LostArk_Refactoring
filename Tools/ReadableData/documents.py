"""읽은 바이트가 그대로일 때만 교체한다. 공통 게시기와 마찬가지로 실패한 작업의 쓰기만 되돌린다."""
from __future__ import annotations

import hashlib
import json
import os
import tempfile
from pathlib import Path
from uuid import uuid4


def unique(pairs):
    obj = {}
    for key, value in pairs:
        if key in obj:
            raise ValueError(f'중복 JSON 키 {key}')
        obj[key] = value
    return obj


def parse(raw):
    return json.loads(raw.decode('utf-8-sig'), object_pairs_hook=unique,
                      parse_constant=lambda value: fail(f'유한한 숫자만 허용 {value}'))


def fail(message):
    raise ValueError(message)


def fingerprint(obj):
    text = json.dumps(obj, ensure_ascii=False, allow_nan=False, sort_keys=True, separators=(',', ':'))
    return hashlib.sha256(text.encode()).hexdigest()


def pretty(value, level=0):
    """짧은 좌표·각도·프레임은 한 줄로 두고 구조체의 필드는 세로로 쓴다."""
    if not isinstance(value, (dict, list)) or not value:
        return json.dumps(value, ensure_ascii=False, allow_nan=False)
    prefix = '    ' * level
    child = prefix + '    '
    if isinstance(value, list):
        if len(value) <= 16 and not any(isinstance(item, (list, dict)) for item in value):
            line = json.dumps(value, ensure_ascii=False, allow_nan=False)
            if len(line) <= 120:
                return line
        entries = [pretty(item, level + 1) for item in value]
        return '[\n' + child + (',\n' + child).join(entries) + '\n' + prefix + ']'
    text = '{\n'
    for i, (key, item) in enumerate(value.items()):
        if i:
            text += ',\n'
            if not level and isinstance(item, (dict, list)) and item:
                text += '\n'
        text += child + json.dumps(key, ensure_ascii=False) + ': ' + pretty(item, level + 1)
    return text + '\n' + prefix + '}'


def encoded(value):
    return (pretty(value) + '\n').encode()


class Changes:
    def __init__(self, root):
        self.root = root.resolve(strict=True)
        self.before = {}
        self.after = {}

    def path(self, name):
        file = self.root / name
        if (not isinstance(name, str) or not name.endswith('.json') or ':' in name or '\\' in name
                or Path(name).is_absolute() or '..' in Path(name).parts
                or file.resolve() != file or not file.is_relative_to(self.root)):
            fail(f'Data의 정규 상대 경로 필요 {name}')
        return file

    def capture(self, name):
        if name not in self.before:
            file = self.path(name)
            self.before[name] = file.read_bytes() if file.exists() else None
        return self.before[name]

    def read(self, name):
        raw = self.capture(name)
        if raw is None:
            fail(f'문서 누락 {name}')
        try:
            return parse(raw)
        except ValueError as error:
            fail(f'{name} {error}')

    def add(self, name, value):
        old = self.capture(name)
        if old is not None:
            if fingerprint(parse(old)) != fingerprint(value):
                fail(f'기존 문서 유지 {name}')
            return
        self.replace(name, encoded(value))

    def replace(self, name, raw):
        if self.capture(name) != raw:
            if name in self.after and raw != self.after[name]:
                fail(f'대상 중복 {name}')
            self.after[name] = raw

    def verify(self, name, expected):
        file = self.path(name)
        if (file.read_bytes() if file.exists() else None) != expected:
            fail(f'동시 변경을 보존함 {name}')

    def atomic(self, name, raw, expected):
        file = self.path(name)
        file.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=file.parent, delete=False) as temporary:
            temp = Path(temporary.name)
            try:
                temporary.write(raw)
                temporary.flush()
                os.fsync(temporary.fileno())
            except BaseException:
                temporary.close()
                temp.unlink(missing_ok=True)
                raise
        try:
            self.verify(name, expected)
            if expected is None:
                # 이미 있는 대상을 덮어쓸 수 없는 방법으로 최초 등록한다.
                os.link(temp, file)
            else:
                os.replace(temp, file)
        finally:
            temp.unlink(missing_ok=True)

    def commit(self):
        if not self.after:
            return
        backup = self.root.parent / 'out/ReadableData/Backup' / uuid4().hex
        for name, raw in self.before.items():
            self.verify(name, raw)
            if name in self.after and raw is not None:
                target = backup / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(raw)
        written = []
        try:
            for name, raw in self.after.items():
                self.atomic(name, raw, self.before[name])
                written.append(name)
            for name, raw in self.before.items():
                self.verify(name, self.after.get(name, raw))
        except BaseException:
            for name in reversed(written):
                try:
                    self.verify(name, self.after[name])
                    if self.before[name] is None:
                        self.path(name).unlink()
                    else:
                        self.atomic(name, self.before[name], self.after[name])
                except (OSError, ValueError):
                    print(f'동시 변경 보존, 이전 사본 확인 {backup / name}')
            raise
