"""발탄 패턴별 편집 문서와 기존 세 저작 문서 사이의 무손실 변환."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
GAMEPLAY = Path("Data/Valtan/Valtan.gameplay.json")
PRESENTATION = Path("Data/Valtan/Valtan.presentation.json")
BINDINGS = Path("Data/Effects/V2/Bindings/BOSS_VALTAN.effectv2bindings.json")
OWNERS = (GAMEPLAY, PRESENTATION, BINDINGS)
BASE = Path("Data/Bosses/Valtan")
INDEX = BASE / "Boss.json"
COMPAT = BASE / "Compatibility/BindingIds.json"
LEGACY = BASE / "LegacyEffects.json"
NONE = {"shape": {"kind": "NONE"}}
STAGE_KEYS = ("stageId", "actionId")
VISUAL_KEYS = ("sourceSequenceIndex", "presentationSources")
VISUAL_STAGE = ("sequenceRole", "animation", "effectCues", "cameraInvocations", "bodyVisibility")


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _unique_pairs(pairs):
    obj = {}
    for key, value in pairs:
        _require(key not in obj, f"중복 JSON 키 {key}")
        obj[key] = value
    return obj


def _parse(payload, label):
    try:
        obj = json.loads(payload.decode("utf-8-sig"), object_pairs_hook=_unique_pairs)
        json.dumps(obj, allow_nan=False)
        return obj
    except (ValueError, UnicodeError) as exc:
        raise ValueError(f"{label} · {exc}") from exc


def _dumps(value, *, sort=False):
    return json.dumps(value, ensure_ascii=False, allow_nan=False, sort_keys=sort)


def _format(value, level=0):
    # TRS 숫자 세 개와 분기 한 건은 한 줄로, 타이밍과 이벤트 묶음은 단위별로 읽는다.
    if not isinstance(value, (list, dict)) or not value:
        return _dumps(value)
    is_list = isinstance(value, list)
    items = value if is_list else value.values()
    if all(not isinstance(item, (list, dict)) for item in items):
        line = _dumps(value)
        if len(line) <= 120 or is_list and len(value) <= 4:
            return line
    start, end = ("[", "]") if is_list else ("{", "}")
    pad = "  " * level
    lines = []
    for key, item in (enumerate(value) if is_list else value.items()):
        prefix = "" if is_list else _dumps(key) + ": "
        lines.append(pad + "  " + prefix + _format(item, level + 1))
    return start + "\n" + ",\n".join(lines) + "\n" + pad + end


def _encode(doc):
    return (_format(doc) + "\n").encode("utf-8")


def _read(root, path):
    source = root / path
    _require(source.resolve() == source.absolute(), f"링크를 경유한 경로 {path}")
    return source.read_bytes()


def _snapshot(root):
    return {path: _read(root, path) for path in OWNERS}


def _pattern_path(key):
    _require(re.fullmatch(r"[A-Za-z0-9_.-]{1,160}", key), f"잘못된 발탄 patternId {key}")
    # 기존 Create New Pattern이 허용하는 소문자·마침표도 받는다. 장치 이름은 접두어로 피한다.
    filename = key if key.startswith("VALTAN_") else "Pattern_" + key
    return BASE / "Patterns" / f"{filename}.json"


def _omit(row, keys):
    return {k: v for k, v in row.items() if k not in keys}


def _scope(pattern_id, stage):
    return {"patternId": pattern_id, **{key: stage[key] for key in STAGE_KEYS}}


def _scope_key(scope):
    return scope["patternId"], scope["stageId"], scope["actionId"]


def _alias(row, reserved):
    # 이름으로 표현된 기존 ID는 그대로 쓴다. 자동 생성된 해시만 기계용 역색인에 남긴다.
    old = row["bindingId"]
    if not re.search(r"(?:^|\.)[a-fA-F0-9]{12,}(?:\.|$)", old):
        return old
    scope = row["scope"]
    resource = row["resource"]["id"].removeprefix("boss.valtan.")
    subject = scope["patternId"].removeprefix("VALTAN_")
    name = f"{subject}.{scope['stageId']}.{resource}.{row['anchor']['slotId']}".lower()
    alias = name
    suffix = 1
    while alias in reserved:
        suffix += 1
        alias = f"{name}.{suffix}"
    return alias


def _split_effects(bindings, previous_ids):
    # 전체 배치 순서는 원래 문서의 순서다. 같은 단계의 같은 자원도 서로 다른 배치로 유지한다.
    reserved = {row["bindingId"] for row in bindings}
    _require(len(reserved) == len(bindings), "중복 V2 bindingId")
    retained = {binding_id: name for name, binding_id in previous_ids.items()}
    reserved.update(retained.values())
    groups = defaultdict(list)
    order, aliases = [], {}
    for row in bindings:
        alias = retained.get(row["bindingId"]) or _alias(row, reserved)
        reserved.add(alias)
        order.append(alias)
        if alias != row["bindingId"]:
            aliases[alias] = row["bindingId"]
        groups[_scope_key(row["scope"])].append(
            {"bindingId": alias, **_omit(row, ("bindingId", "scope"))}
        )
    return groups, order, aliases


def _combine_stage(pattern_id, logic, visual, groups):
    scope = _scope(pattern_id, logic)
    _require(_scope(pattern_id, visual) == scope, f"단계 ID 불일치 {scope}")
    hit = logic["hit"]
    return {
        "stageId": logic["stageId"],
        "actionId": logic["actionId"],
        "stageKind": logic["stageKind"],
        "motion": logic["motion"],
        "durationMs": logic["durationMs"],
        **_omit(visual, STAGE_KEYS),
        "effects": groups.pop(_scope_key(scope), []),
        "colliders": [] if hit == NONE else [hit],
        "logic": logic["events"],
        "branches": logic["branches"],
        "next": logic["defaultNextActionId"],
        **_omit(logic, (*STAGE_KEYS, "stageKind", "motion", "durationMs", "hit",
                        "events", "branches", "defaultNextActionId")),
    }


def split(source, previous_ids=None):
    gameplay, presentation, bindings = [_parse(source[p], p) for p in OWNERS]
    groups, order, aliases = _split_effects(bindings["bindings"], previous_ids or {})
    paths, docs = [], {}
    for logic, visual in zip(gameplay["patterns"], presentation["patterns"], strict=True):
        key = logic["patternId"]
        _require(visual["patternId"] == key and key not in paths, f"패턴 ID 불일치 또는 중복 {key}")
        _require(_pattern_path(key) not in docs, f"패턴 파일명 충돌 {key}")
        paths.append(key)
        stages = [
            _combine_stage(key, stage, picture, groups)
            for stage, picture in zip(logic["stages"], visual["stages"], strict=True)
        ]
        docs[_pattern_path(key)] = {
            **_omit(logic, ("stages",)),
            **_omit(visual, ("patternId", "stages")),
            "stages": stages,
        }

    # 구형 전투의 세 패턴에 남은 배치는 현행 단계에 임의로 붙이지 않는다.
    docs[LEGACY] = [
        {"patternId": p, "stageId": s, "actionId": a, "effects": rows}
        for (p, s, a), rows in groups.items()
    ]
    docs[INDEX] = {
        "schema": "lostark.valtan-readable",
        "version": 1,
        "patterns": paths,
        "gameplay": _omit(gameplay, ("patterns",)),
        "presentation": _omit(presentation, ("patterns",)),
        "effects": _omit(bindings, ("bindings",)),
    }
    docs[COMPAT] = {
        "sources": {p.as_posix(): hashlib.sha256(_dumps(obj, sort=True).encode()).hexdigest()
                    for p, obj in zip(OWNERS, (gameplay, presentation, bindings), strict=True)},
        "order": order,
        "ids": aliases,
    }
    return docs


def _check_effects(effects, scope, aliases, collected):
    for row in effects:
        key = row["bindingId"]
        _require(key not in collected, f"V2 배치 중복 {key}")
        _require("scope" not in row, f"{key} · 소속은 단계의 ID로 결정한다")
        # V2의 기본 TRS 단위와 순서를 바꾸지 않는다. bool도 Python에서는 정수이므로 따로 거른다.
        trs = row["anchor"]["localTransform"]
        for field in ("translation", "rotation", "scale"):
            values = trs[field]
            valid = isinstance(values, list) and len(values) == 3 and all(
                type(n) in (int, float) and math.isfinite(n) for n in values
            )
            _require(valid, f"{key} · {field}에는 유한한 수 세 개가 필요하다")
        collected[key] = {"bindingId": aliases.get(key, key), "resource": row["resource"],
                          "scope": scope, **_omit(row, ("bindingId", "resource"))}


def _separate_stage(pattern_id, stage, aliases, collected):
    scope = _scope(pattern_id, stage)
    _check_effects(stage["effects"], scope, aliases, collected)
    boxes = stage["colliders"]
    _require(isinstance(boxes, list) and len(boxes) <= 1, f"{scope} · 충돌 묶음은 최대 한 개")
    logic = {
        **{name: stage[name] for name in (*STAGE_KEYS, "stageKind", "durationMs")},
        "defaultNextActionId": stage["next"],
        "hit": boxes[0] if boxes else NONE,
        "motion": stage["motion"],
        "events": stage["logic"],
        "branches": stage["branches"],
        **_omit(stage, (*STAGE_KEYS, *VISUAL_STAGE, "stageKind", "durationMs", "next",
                        "colliders", "motion", "logic", "branches", "effects")),
    }
    visual = {name: stage[name] for name in (*STAGE_KEYS, *VISUAL_STAGE) if name in stage}
    return logic, visual


def assemble(docs):
    index, compat = docs[INDEX], docs[COMPAT]
    aliases = compat["ids"]
    effects = {}
    gameplay = {**index["gameplay"], "patterns": []}
    presentation = {**index["presentation"], "patterns": []}
    for key in index["patterns"]:
        pattern = docs[_pattern_path(key)]
        _require(key == pattern["patternId"], f"패턴 파일명과 ID 불일치 {key}")
        logic = {**_omit(pattern, (*VISUAL_KEYS, "stages")), "stages": []}
        visual = {"patternId": key, **{name: pattern[name] for name in VISUAL_KEYS}, "stages": []}
        for stage in pattern["stages"]:
            rule, picture = _separate_stage(key, stage, aliases, effects)
            logic["stages"].append(rule)
            visual["stages"].append(picture)
        gameplay["patterns"].append(logic)
        presentation["patterns"].append(visual)
    for row in docs[LEGACY]:
        _check_effects(row["effects"], _scope(row["patternId"], row), aliases, effects)
    _require(set(effects) == set(compat["order"]), "V2 배치 ID 누락 또는 미등록")
    bindings = {**index["effects"], "bindings": [effects[key] for key in compat["order"]]}
    return dict(zip(OWNERS, (gameplay, presentation, bindings), strict=True))


def _validate_owners(root, owners):
    # 새 스키마의 별도 전투 규칙을 만들지 않고 제품의 단계 연결·분기·시계 검사에 그대로 넘긴다.
    from Tools.ValtanPipeline import valtan_tuning_pipeline as pipeline
    from Tools.ValtanPipeline import promote_valtan_animation_chains as writer

    world = _parse(_read(root, Path(pipeline.WORLD_SET_REL)), pipeline.WORLD_SET_REL)
    combat = _parse(_read(root, Path(pipeline.COMBAT_AUTHORING_REL)), pipeline.COMBAT_AUTHORING_REL)
    pipeline.join_v2_authoring(owners[GAMEPLAY], owners[PRESENTATION], world, combat)
    writer._validate_source_sidecar(BINDINGS.as_posix(), _encode(owners[BINDINGS]))


def _compare(actual, expected, label):
    _require(_dumps(actual, sort=True) == _dumps(expected, sort=True), f"{label} · 원본과 값, 자료형 또는 순서가 다르다")


def _read_split(root, reference):
    names = {p.name for p in reference if p.parent.name == "Patterns"}
    present = {p.name for p in (root / BASE / "Patterns").glob("*.json")}
    _require(names == present, "Patterns 파일 목록과 기존 소유자 불일치")
    files = {path: _read(root, path) for path in reference}
    docs = {path: _parse(data, path) for path, data in files.items()}
    _compare(docs[COMPAT], reference[COMPAT], "기존 세 문서가 바뀌었거나 호환 색인이 변경되었다")
    _compare(docs[INDEX]["patterns"], reference[INDEX]["patterns"], "고정 패턴 순서")
    return files, docs


def checked(root, *, require_equal):
    source = _snapshot(root)
    reference = split(source)
    files, docs = _read_split(root, reference)
    owners = assemble(docs)
    _validate_owners(root, owners)
    # 잘못된 키를 버리거나, 단계와 다른 소속을 적거나, 저장 시 순서가 사라지는 변경은 거절한다.
    projected = split({path: _encode(value) for path, value in owners.items()}, docs[COMPAT]["ids"])
    for path in reference:
        if path == COMPAT:
            continue
        _compare(docs[path], projected[path], path)
    if require_equal:
        for path in OWNERS:
            _compare(owners[path], _parse(source[path], path), path)
    _require(source == _snapshot(root), "검사 중 기존 저작 문서가 변경되었다")
    _require(all(_read(root, path) == data for path, data in files.items()), "검사 중 분할 문서가 변경되었다")
    return owners, source, files


def _export(root):
    source = _snapshot(root)
    docs = split(source)
    owners = assemble(docs)
    _validate_owners(root, owners)
    for path in OWNERS:
        _compare(owners[path], _parse(source[path], path), path)
    out = root / BASE
    _require(out.resolve() == out.absolute(), f"링크를 경유한 경로 {out}")
    _require(not out.exists(), f"기존 폴더를 덮어쓸 수 없다 · {out}")
    import tempfile
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent, prefix=".valtan-") as folder:
        stage = Path(folder) / "Valtan"
        for path, doc in docs.items():
            target = stage / path.relative_to(BASE)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(_encode(doc))
        _require(source == _snapshot(root), "내보내기 도중 입력이 바뀌었다")
        stage.rename(out)


def _summary(owners):
    patterns = owners[GAMEPLAY]["patterns"]
    stages = [stage for pattern in patterns for stage in pattern["stages"]]
    print(f"Valtan: {len(patterns)} patterns, {len(stages)} stages, "
          f"{sum(len(st['branches']) for st in stages)} branches, "
          f"{len(owners[BINDINGS]['bindings'])} V2 bindings")


def augment_transaction(root, targets, baselines):
    """기존 Save와 분할본 Apply 양쪽을 같은 원자 교체와 복구 목록에 넣는다."""
    if not any(root / path in targets for path in OWNERS):
        return {}
    source = _snapshot(root)
    original = split(source)
    files, docs = _read_split(root, original)
    candidate = {path: targets.get(root / path, payload) for path, payload in source.items()}
    projected = split(candidate)
    _require(original.keys() <= projected.keys(), "패턴 삭제에는 별도 보존 절차가 필요하다")
    reassembled = assemble(projected)
    for path in OWNERS:
        _compare(reassembled[path], _parse(candidate[path], path), path)

    # 편집기에서 직접 적용한 경우에만 분할본에 변경이 있다. 해당 편집분과 실제 저장 후보를 재대조한다.
    if root / COMPAT in targets:
        rebuilt = assemble(docs)
        for path in OWNERS:
            _compare(rebuilt[path], reassembled[path], path)
        _compare(_parse(targets[root / COMPAT], COMPAT), projected[COMPAT], COMPAT)
    else:
        for path in original:
            _compare(docs[path], original[path], f"미반영 편집이 있다 · {path}")

    for path, doc in projected.items():
        if path in docs and _dumps(docs[path], sort=True) == _dumps(doc, sort=True):
            continue
        target = root / path
        _require(target.resolve() == target.absolute(), f"링크를 경유한 경로 {path}")
        if target in targets:
            _require(path == COMPAT and baselines[target] == files[path], f"저장 대상 충돌 {path}")
        targets[target] = _encode(doc)
        baselines[target] = files.get(path)
    # 교체하지 않는 입력도 스테이징 이후에 한 번 더 확인한다.
    return {root / path: data for path, data in {**source, **files}.items()}


def _apply(root, revision):
    from Tools.ValtanPipeline import promote_valtan_animation_chains as writer
    from Tools.ValtanPipeline import valtan_tuning_pipeline as pipeline

    _require(revision and re.fullmatch("[0-9a-f]{64}", revision), "열었던 발탄 원본 세대가 필요하다")
    with writer._exclusive_transaction_lock(root, operation="ApplyReadable"):
        # 기존 SaveAuthoring은 별도 잠금을 사용한다. 활성 초안이 있다면 원본만 갱신해 가리지 않는다.
        folder = pipeline.staging_root(root, root / "Intermediate/ValtanTuningAuthoring", "AuthoringRoot")
        folder.mkdir(parents=True, exist_ok=True)
        pipeline._recover_durable_transaction(root, folder, "authoring")
        descriptor, _, _ = pipeline._acquire_transaction_lock(folder, "authoring")
        try:
            current = pipeline.source_manifest(root)
            _require(current["sourceManifestId"] == revision, "열었던 원본이 변경되었다. 다시 열어야 한다")
            if (folder / "current-authoring.json").exists():
                head = pipeline._validated_authoring_head(root, folder, current, pipeline.load_pipeline_documents(root))
                _require(head == revision, "저장된 별도 발탄 초안을 먼저 처리해야 한다")
            return _apply_locked(root, current, writer, pipeline)
        finally:
            os.close(descriptor)
            (folder / ".save.lock").unlink(missing_ok=True)


def _apply_locked(root, current, writer, pipeline):
    owners, source, files = checked(root, require_equal=False)
    targets, baselines = {}, {}
    for path, value in owners.items():
        if _dumps(_parse(source[path], path), sort=True) != _dumps(value, sort=True):
            targets[root / path] = _encode(value)
            baselines[root / path] = source[path]
    if targets:
        candidate = {p: targets.get(root / p, data) for p, data in source.items()}
        targets[root / COMPAT] = _encode(split(candidate)[COMPAT])
        baselines[root / COMPAT] = files[COMPAT]
        _require(pipeline.source_manifest(root) == current, "검사 뒤 기존 발탄 세대가 변경되었다")
        _require(all(_read(root, p) == data for p, data in files.items()), "검사 뒤 분할본이 변경되었다")
        writer._atomic_commit(targets, expected_baselines=baselines,
                              repository_root=root, lock_already_held=True)
    return owners


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository-root", type=Path, default=ROOT)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--export", action="store_true", help="분할 폴더가 없을 때 최초 생성")
    mode.add_argument("--check", action="store_true", help="기존 세 원본과 재조립 결과 전체 대조")
    mode.add_argument("--validate", action="store_true", help="편집 중인 분할본의 재조립과 저장 규칙 검사")
    mode.add_argument("--apply", action="store_true", help="지정한 세대에 확인한 편집 내용 저장")
    parser.add_argument("--expected-revision")
    args = parser.parse_args()
    root = args.repository_root.resolve()
    try:
        if args.export:
            _export(root)
        if args.apply:
            owners = _apply(root, args.expected_revision)
        else:
            owners, _, _ = checked(root, require_equal=not args.validate)
        _summary(owners)
        return 0
    except (OSError, ValueError, RuntimeError, KeyError, TypeError, OverflowError, IndexError, AttributeError) as exc:
        print(f"Valtan: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
