"""쿠크의 편집 파일과 기존 게시 입력을 왕복한다. 게시·덮어쓰기는 수행하지 않는다."""
from __future__ import annotations

import argparse
import json
import re
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LEGACY = Path("Data/KoukuSaydon/KoukuSaydonComposition.json")
SPLIT = Path("Data/Bosses/KoukuSaydon")
GATES = {"GATE1": "Gate1", "GATE2": "Gate2", "GATE3": "Gate3", "BINGO": "Gate3/Bingo"}
COMMON = ("madnessPolicy", "playAllPatternIds", "summons", "worlds", "sceneProfiles",
          "presentationResources", "folders", "bundles", "patternFlows")
SCHEMA = "lostark.kouku.authoring.v1"


def _pairs(rows):
    out = {}
    for key, value in rows:
        if key in out:
            raise ValueError(f"중복 필드 {key}")
        out[key] = value
    return out


def read(path):
    if path.is_symlink() or path.stat().st_size > 16 * 1024 * 1024:
        raise ValueError(f"읽기 범위 위반 {path}")
    return json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=_pairs,
                      parse_constant=lambda v: (_ for _ in ()).throw(ValueError(v)))


def _write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(data, stream, ensure_ascii=False, indent=2, allow_nan=False)
        stream.write("\n")


def _opaque(value):
    return bool(re.search(r"[0-9a-fA-F]{12}|KOUKUSAYDON_G1|koukusaydon\.g1", value))


def _walk(value, convert, field=""):
    if isinstance(value, dict):
        return {k: _walk(v, convert, k) for k, v in value.items()}
    if isinstance(value, list):
        return [_walk(v, convert, field) for v in value]
    if isinstance(value, str) and value and (
            field.endswith(("Id", "Ids", "Revision")) and field != "gateId"
            or field in ("soundEvent", "visuals", "randomVolleyOccurrenceSets")
            or field == "displayName" and (value.startswith("@") or _opaque(value))):
        return convert(value, field)
    return value


def _unique(rows, key):
    result = {}
    for row in rows:
        name = row[key]
        if not isinstance(name, str) or not name or name in result:
            raise ValueError(f"{key}가 비었거나 중복됨 {name}")
        result[name] = row
    return result


def _folder(pattern):
    number = int(pattern["patternId"].rsplit("_", 1)[-1])
    title = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", pattern["displayName"])[:40].rstrip(". ")
    return f'{GATES[pattern["gateId"]]}/{number:03}_{title}'


def normalized(value):
    # bool과 1, 정수와 소수 표기를 별도 값으로 비교한다. 객체의 필드 순서만 무시한다.
    return json.dumps(value, sort_keys=True, ensure_ascii=False, allow_nan=False)


def export(source, dest):
    if dest.exists() or dest.is_symlink():
        raise FileExistsError(f"기존 저작 폴더 보존 {dest}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        staged = Path(tmp) / "KoukuSaydon"
        _split(source, staged)
        if normalized(assemble(staged)) != normalized(source):
            raise ValueError("분할 도중 원본 전체 값 또는 배열 순서가 달라짐")
        staged.rename(dest)


def _split(source, dest):
    # 참조 이름은 편집용이다. 동명이인이어도 이미 발급한 원래 ID는 바꾸지 않는다.
    refs, inverse = {}, {}
    def label(raw, name):
        if raw not in inverse:
            alias = "@" + name
            if alias in refs:
                alias += f" ({len(refs) + 1})"
            if alias in refs:
                raise ValueError(f"이름 중복 {alias}")
            refs[alias], inverse[raw] = raw, alias
        return inverse[raw]

    for section, key in (("patterns", "patternId"), ("logics", "logicId"), ("summons", "summonId"),
                         ("presentationResources", "resourceId"), ("worlds", "worldId"),
                         ("sceneProfiles", "sceneProfileId"), ("folders", "folderId"), ("bundles", "bundleId")):
        for row in source[section]:
            title = row.get("displayName", "")
            if not title or _opaque(title):
                title = f"{row.get('kind', section)} {len(refs) + 1}"
            label(row[key], title)

    for pattern in source["patterns"]:
        title = pattern["displayName"]
        for key, group in (("logicOccurrences", "판정"), ("presentationOccurrences", "연출"),
                           ("worldOccurrences", "배경"), ("summonOccurrences", "소환"),
                           ("sceneProfileOccurrences", "장면")):
            for number, row in enumerate(pattern[key], 1):
                label(row["occurrenceId"], f"{title} / {group} {number}")

    def encode(raw, key):
        return label(raw, f"{key.removesuffix('Id')} {len(refs) + 1}")

    # 한 패턴만 쓰는 정의를 그 패턴에 둔다. 여러 패턴에서 참조해도 정의는 항상 한 번만 기록한다.
    owners = defaultdict(set)
    uses_resource = defaultdict(set)
    for pattern in source["patterns"]:
        for occ in pattern["logicOccurrences"]:
            owners[occ["logicId"]].add(pattern["patternId"])
        for occ in pattern["presentationOccurrences"]:
            uses_resource[occ["resourceId"]].add(pattern["patternId"])
    resources = defaultdict(list)
    for resource in source["presentationResources"]:
        uses = uses_resource[resource["resourceId"]]
        resources[next(iter(uses)) if len(uses) == 1 else None].append(resource)
    definitions = defaultdict(list)
    for logic in source["logics"]:
        uses = owners[logic["logicId"]]
        definitions[next(iter(uses)) if len(uses) == 1 else None].append(logic)

    revision = source["revision"]
    generation = dest / f"Revision_{revision}"
    dest.mkdir(parents=True, exist_ok=False)
    folders = []
    for pattern in source["patterns"]:
        folder = _folder(pattern)
        folders.append(folder)
        row = dict(pattern)
        stages, effects = row.pop("stages"), row.pop("presentationOccurrences")
        doc = {"displayName": row.pop("displayName"), "gateId": row.pop("gateId"),
               "patternId": row.pop("patternId"), "logicOccurrences": row.pop("logicOccurrences"),
               "logics": definitions[pattern["patternId"]], **row}
        for filename, content in (("Pattern", doc), ("Motion", {"stages": stages}),
                                  ("Presentation", {"presentationOccurrences": effects,
                                                    "presentationResources": resources[pattern["patternId"]]})):
            _write(generation / folder / (filename + ".json"), _walk(content, encode))
    for key in (*COMMON, "logics"):
        value = definitions[None] if key == "logics" else source[key]
        if key == "presentationResources":
            value = resources[None]
        _write(generation / "Common" / (key + ".json"), _walk({key: value}, encode))
    header = {k: v for k, v in source.items() if k not in (*COMMON, "patterns", "logics")}
    _write(generation / "_internal/Bindings.json", {
        "header": header, "patterns": folders, "references": refs,
        "resourceOrder": [row["resourceId"] for row in source["presentationResources"]],
        "logicOrder": [row["logicId"] for row in source["logics"]]})
    _write(dest / "Active.json", {"schema": SCHEMA, "revision": revision})


def assemble(dest, reader=read):
    if dest.is_symlink() or getattr(dest, "is_junction", lambda: False)():
        raise ValueError(f"쿠크 저작 폴더 링크 거절 {dest}")
    active = reader(dest / "Active.json")
    version = active["revision"]
    if active["schema"] != SCHEMA or type(version) is not int or not 0 < version <= 0xffffffff:
        raise ValueError("잘못된 쿠크 저작 버전")
    edition = active.get("edition", 1)
    if type(edition) is not int or not 1 <= edition <= 0xffffffff:
        raise ValueError("잘못된 쿠크 세대 번호")
    root = dest / (f"Revision_{version}" + (f"_{edition}" if edition != 1 else ""))
    remaining = 32 * 1024 * 1024

    def load(relative):
        nonlocal remaining
        if "\\" in relative or ":" in relative or any(p in ("", ".", "..") for p in relative.split("/")):
            raise ValueError(f"잘못된 저작 경로 {relative}")
        path = root / relative
        remaining -= path.stat().st_size
        if remaining < 0 or path.resolve() != dest.resolve() / root.name / relative:
            raise ValueError(f"저작 폴더 이탈 {path}")
        return reader(path)

    bindings = load("_internal/Bindings.json")
    document = dict(bindings["header"])
    if type(document["revision"]) is not int or document["revision"] != version or document["schema"] != "lostark.kouku-saydon-composition":
        raise ValueError("저작 버전 또는 문서 종류 불일치")
    refs = bindings["references"]
    if any(not k.startswith("@") or not isinstance(v, str) or not v for k, v in refs.items()):
        raise ValueError("잘못된 별칭 표")
    if len(set(refs.values())) != len(refs):
        raise ValueError("한 ID에 두 이름이 등록됨")

    def decode(alias, field):
        if not alias.startswith("@") or alias not in refs:
            raise ValueError(f"알 수 없는 참조 {field}={alias}")
        return refs[alias]

    def part(path, key):
        row = load(path)
        if set(row) != {key}:
            raise ValueError(f"{path}에서 {key} 필드만 허용")
        return _walk(row, decode)[key]

    for key in COMMON:
        document[key] = part(f"Common/{key}.json", key)
    logics = part("Common/logics.json", "logics")
    patterns = []
    for folder in bindings["patterns"]:
        row = _walk(load(folder + "/Pattern.json"), decode)
        if not re.fullmatch(re.escape(GATES[row["gateId"]]) + "/[^/]+", folder):
            raise ValueError(f"관문 폴더 불일치 {folder}")
        if "stages" in row or "presentationOccurrences" in row:
            raise ValueError(f"중복 시트 {folder}")
        logics.extend(row.pop("logics"))
        row["stages"] = part(folder + "/Motion.json", "stages")
        visual = _walk(load(folder + "/Presentation.json"), decode)
        if set(visual) != {"presentationOccurrences", "presentationResources"}:
            raise ValueError(f"연출 시트 필드 불일치 {folder}")
        row["presentationOccurrences"] = visual["presentationOccurrences"]
        document["presentationResources"].extend(visual["presentationResources"])
        patterns.append(row)
    resources = _unique(document["presentationResources"], "resourceId")
    order = bindings["resourceOrder"]
    if len(order) != len(resources) or set(order) != set(resources):
        raise ValueError("연출 순서표와 정의 목록이 다름")
    document["presentationResources"] = [resources[key] for key in order]
    order = bindings["logicOrder"]
    by_id = _unique(logics, "logicId")
    if len(order) != len(by_id) or set(order) != set(by_id):
        raise ValueError("논리 순서표와 실제 정의 목록이 다름")
    document["patterns"] = patterns
    document["logics"] = [by_id[key] for key in order]
    validate(document)
    if read(dest / "Active.json") != active:
        raise ValueError("조립 도중 쿠크 활성 세대가 바뀜")
    return document


def validate(doc):
    logic = _unique(doc["logics"], "logicId")
    resources = _unique(doc["presentationResources"], "resourceId")
    for pattern in _unique(doc["patterns"], "patternId").values():
        for section, key, index in (("logicOccurrences", "logicId", logic),
                                    ("presentationOccurrences", "resourceId", resources)):
            for occ in _unique(pattern[section], "occurrenceId").values():
                for field in ("startMs", "durationMs"):
                    if type(occ[field]) is not int or not 0 <= occ[field] <= 0xffffffff:
                        raise ValueError(f"{occ['occurrenceId']} {field} 밀리초 범위 위반")
                if occ[key] not in index:
                    raise ValueError(f"{occ['occurrenceId']}에서 정의를 찾지 못함")
                for branch in ("onSuccessLogicIds", "onFailLogicIds", "onTimeoutLogicIds"):
                    if any(ref not in logic for ref in occ.get(branch, ())):
                        raise ValueError(f"{occ['occurrenceId']} {branch} 대상 누락")


def load_source(root, reader=read):
    folder = Path(root) / SPLIT
    if folder.exists() or folder.is_symlink():
        return assemble(folder, reader)
    return reader(Path(root) / LEGACY)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT)
    mode = parser.add_mutually_exclusive_group(required=True)
    for op in ("export", "check", "validate"):
        mode.add_argument("--" + op, action="store_true")
    args = parser.parse_args()
    folder = args.root / SPLIT
    if args.export:
        source = read(args.root / LEGACY)
        validate(source)
        export(source, folder)
    doc = assemble(folder)
    if args.check or args.export:
        if normalized(doc) != normalized(read(args.root / LEGACY)):
            raise ValueError("원본 전체 값 또는 배열 순서가 달라짐")
    counts = {gate: sum(p["gateId"] == gate for p in doc["patterns"]) for gate in GATES}
    print(json.dumps({"revision": doc["revision"], "patterns": counts, "logics": len(doc["logics"]),
                      "presentationResources": len(doc["presentationResources"])}))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError, TypeError, AttributeError, RecursionError) as exc:
        sys.exit(f"KoukuSaydon: {exc}")
