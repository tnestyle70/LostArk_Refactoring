"""맵별 저작 자료와 원본 배치 명부를 만든다. 기본 검사는 읽기 전용이다."""
import argparse
from collections import defaultdict
import json
import math
from pathlib import Path
import re
import shutil
import tempfile


# 숫자는 원본 장면의 식별자다. 대표 직업과 실제 배경의 대응은 카메라 문서와 대조한다.
CLASS_BACKGROUNDS = {
    "WARLORD": ("01", "워로드"),
    "LANCE_MASTER": ("03", "창술사"),
    "ARTIST": ("08", "도화가"),
    "GUARDIANKNIGHT": ("10", "가디언나이트"),
    "DIMENSIONMASTER": ("12", "차원술사"),
}
CINEMATICS = "Camera/ClassSelection.cinematics.json"
DEFAULT_BACKGROUND = "LV_LOBBY_CLASSSELECT_SL10"
AREAS = {
    "LV_BER_BERNCASTLE": ("Bern", "베른 성"),
    "LV_LUT_HEARTRB_ED": ("Valtan", "발탄"),
    "LV_LUT_MIDNIGHTC_ED": ("KoukuSaydon", "쿠크세이튼"),
    "LV_OCN_EVENTIS_MHP": ("Maharaka", "마하라카"),
    "LV_PVP_COLOSSEUM": ("Colosseum", "콜로세움"),
    "LV_DEV_TRAINING_GROUND": ("TrainingGround", "개발용 훈련장"),
    "LV_SHS_RCARENA_D": ("TrainingMap", "원형 경기장 원본 (맵 도구)"),
    "LV_LOBBY_CLASSSELECT_SL00": ("CharacterSelect", "캐릭터·클래스 선택"),
    **{f"LV_LOBBY_CLASSSELECT_SL{n}": (f"ClassSelect{n}", f"{name} 선택 배경")
       for n, name in CLASS_BACKGROUNDS.values()},
}
CATALOG = Path("Catalog/Maps.json")
PLACEMENT = re.compile(r'(\d+) "([^"]+)" "([^"]+)" "([^"]+)" "([^"]+)" (.+)')
WORLD = {
    "Gameplay.world.json": ("lostark.world-gameplay", 6),
    "SpawnGroups.world.json": ("lostark.world-spawn-groups", 1),
    "EncounterProps.world.json": ("lostark.world-encounter-props", 1),
    "StageMarkers.json": ("lostark.kouku-stage-markers", 1),
}


def require(ok, context):
    if not ok:
        raise ValueError(str(context))


def encode(value):
    return (json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + "\n").encode()


def read_json(path):
    def unique(pairs):
        values = dict(pairs)
        require(len(values) == len(pairs), f"{path}: duplicate key")
        return values

    def invalid(value):
        raise ValueError(f"{path}: {value}")

    return json.loads(path.read_text("utf-8-sig"), object_pairs_hook=unique, parse_constant=invalid)


def check_document(path, area, schema, version):
    doc = read_json(path)
    require(doc["schema"] == schema and doc["formatVersion"] == version
            and doc["areaId"] == area, path)
    if schema == "lostark.world-gameplay":
        seen = set()
        for row in doc["placements"]:
            key = row["placementId"]
            pos = row["position"]
            require(isinstance(key, str) and key and key not in seen and row["kind"]
                    and len(pos) == 3 and all(math.isfinite(x) for x in pos), f"{path}: {key}")
            seen.add(key)
    return doc


def placements(path, area):
    # 정수 ID의 64비트 정밀도를 보존한다. 명부 한 행은 같은 패키지의 동일 자산 한 종류다.
    groups = defaultdict(dict)
    ids, sources = set(), set()
    with path.open(encoding="utf-8-sig") as src:
        header = re.fullmatch(r'LOSTARK_MAP_PLACEMENTS 2 "([^"]+)" (\d+)', src.readline().strip())
        require(header and header[1] == area, path)
        for line_no, line in enumerate(src, 2):
            match = PLACEMENT.fullmatch(line.strip())
            require(match, f"{path}:{line_no}")
            key, source, level, _, asset, transform = match.groups()
            fields = transform.split()
            require(0 < int(key) < 2**64 and int(key) not in ids and source not in sources
                    and len(fields) == 11 and fields[-1] in {"0", "1"}
                    and all(math.isfinite(float(x)) for x in fields[:-1]), f"{path}:{line_no}")
            ids.add(int(key))
            sources.add(source)
            stats = groups[level].setdefault(asset, [0, 0, key, line_no])
            stats[0] += 1
            stats[1] += int(fields[-1])
        require(int(header[2]) == len(ids), path)
    return groups, len(ids)


def package_indexes(area, groups):
    result = {}
    for level, assets in sorted(groups.items()):
        tag = level.removeprefix(area).lstrip("_").removeprefix("T_") or "Base"
        require(re.fullmatch(r"[A-Za-z0-9_]+", tag), level)
        tag = re.sub(r"^SL(?=\d)", "SUBLEVEL", tag)
        name = "Placements/" + tag.title().replace("_", "") + ".tsv"
        require(name not in result, level)
        lines = ["이름\t전체\t표시\t첫 배치 ID\t원본 행\t자산 ID"]
        for asset, stats in assets.items():
            label = re.sub(r"^(MAP|ENV)_[A-F0-9]+_", "", asset).replace("_", " ").title()
            lines.append("\t".join(map(str, [label, *stats, asset])))
        index = {"package": level, "index": name, "count": sum(x[0] for x in assets.values())}
        result[name] = index, ("\n".join(lines[:1] + sorted(lines[1:])) + "\n").encode()
    return result


def sequence_indexes(path, area):
    doc = check_document(path, area, "lostark.world-sequences", 3)
    for field, key in (("templates", "sequenceId"), ("instances", "instanceId"),
                       ("objectResources", "objectId")):
        ids = [row[key] for row in doc[field]]
        require(all(isinstance(key, str) and key for key in ids) and len(set(ids)) == len(ids),
                f"{path}: duplicate or empty {key}")

    instances = defaultdict(list)
    templates = {row["sequenceId"] for row in doc["templates"]}
    for row in doc["instances"]:
        require(row["templateId"] in templates, f"{path}: unknown template {row['templateId']}")
        instances[row["templateId"]].append(row["instanceId"])

    def table(head, rows):
        def clean(value):
            return str(value).replace("\t", " ").replace("\r", " ").replace("\n", " ")

        lines = ["\t".join(clean(cell) for cell in row) for row in rows]
        return ("\n".join([head, *sorted(lines)]) + "\n").encode()

    # 긴 트랙 키 대신 이름으로 검색하고 같은 폴더의 Scene 파일에서 원본 ID로 해당 행을 찾는다.
    return {
        "Placements/Sequences.tsv": table(
            "시퀀스 이름\t분류\t길이(ms)\t시퀀스 ID\t인스턴스 ID",
            ([row["displayName"], row["category"], row["durationMs"], row["sequenceId"],
              ", ".join(instances[row["sequenceId"]])] for row in doc["templates"])),
        "Placements/Objects.tsv": table(
            "오브젝트 이름\t오브젝트 ID\t모델 경로\t기본 동작",
            ([row["displayName"], row["objectId"], row["modelAssetId"],
              row.get("defaultMotionInstanceId") or row.get("sequenceInstanceId") or ""]
             for row in doc["objectResources"])),
    }


def check_navigation(path, area):
    if path.suffix == ".json":
        grid = check_document(path, area, "lostark.navigation-grid-authoring", 1)
        require(min(grid["width"], grid["height"], grid["cellSize"]) > 0, path)
        return
    lines = path.read_text("utf-8-sig").splitlines()
    head = lines[0].split()
    kind = path.suffix[4:].upper()
    region = path.stem.partition(".")[2]
    key = area + ("." + region if region else "")
    require(head[0] == "LOSTARK_NAVGRID_" + kind and head[2] == f'"{key}"', path)
    count = int(head[-1])
    if kind == "REGIONS":
        require(head[1] == "1" and len(lines) == count + 1
                and all(re.fullmatch(r'REGION "[\w.-]+" [0-9]+(?:[.][0-9]+)?', line) for line in lines[1:]), path)
        return
    width, height = map(int, head[3:5])
    require(width > 0 and height > 0 and float(head[5]) > 0, path)
    if kind == "BLOCKERS":
        require(head[1] == "1", path)
        offset = 1
        for _ in range(count):
            region = lines[offset].split()
            require(region[0] == "REGION", path)
            size = int(region[-1])
            require(size > 0, path)
            for cell in lines[offset + 1:offset + size + 1]:
                x, y = map(int, cell.split())
                require(0 <= x < width and 0 <= y < height, path)
            offset += size + 1
        require(offset == len(lines), path)
        return
    require(kind == "PAINT" and head[1] in {"2", "3"} and len(lines) == count + 1, path)
    seen = set()
    for line in lines[1:]:
        x, y, mode, *value = line.split()
        cell = int(x), int(y)
        require(0 <= cell[0] < width and 0 <= cell[1] < height and cell not in seen
                and mode in {"BLOCKED", "WALKABLE", "HEIGHT"}
                and ((mode != "HEIGHT" and not value)
                     or (head[1] == "3" and len(value) == 1 and math.isfinite(float(value[0])))),
                f"{path}: {line}")
        seen.add(cell)


def catalog(data):
    source = read_json(data / "Maps/MapCatalog.json")
    rows = {row["id"]: row for row in source["areas"]}
    require(source["schema"] == "lostark.map-catalog" and source["formatVersion"] == 1
            and len(rows) == len(source["areas"]) and rows.keys() == AREAS.keys(), "MapCatalog.json")
    return rows


def original(data, area, row):
    path = Path("Maps/Authoring") / area / f"{area}.mapplacements"
    require(row["sourcePlacements"] == "Data/" + path.as_posix(), area)
    return data / path


def navigation_name(path, area):
    # 맵 이름은 상위 폴더가 표현한다. 구역 식별자와 원본 헤더의 Area ID는 그대로 둔다.
    if path.name == area + ".navgrid.json":
        return "Grid.navgrid.json"
    prefix = {".navregions": "Regions", ".navpaint": "Paint", ".navblockers": "Blockers"}
    region = path.stem.removeprefix(area)
    return prefix[path.suffix] + region + path.suffix


def scene_name(path, folder):
    return folder + (".mapplacements" if path.suffix == ".mapplacements" else ".worldsequences.json")


def originals(data, area):
    for name in WORLD:
        world = data / "Worlds" / area / name
        if world.is_file():
            yield "World/" + name, world
    for nav in sorted((data / "Navigation").glob(area + ".*")):
        if nav.suffix in {".navpaint", ".navregions", ".navblockers"} or nav.name.endswith(".navgrid.json"):
            yield "Navigation/" + navigation_name(nav, area), nav


def sequence_source(root, area):
    # 논리 경로를 사용하는 조합 문서는 기존 ID를 유지하고 실제 읽기와 해시는 같은 Scene을 사용한다.
    data = root / "Data"
    table = data / CATALOG
    leaf = f"{area}.worldsequences.json"
    if not table.exists():
        require(not any((data / "Maps").glob("*/Map.json")), table)
        return data / "Maps/Authoring" / area / leaf
    routes = read_json(table)
    folder = routes["areas"][area]["folder"]
    require(routes["schema"] == "lostark.map-folders" and routes["formatVersion"] == 1
            and folder == AREAS[area][0], table)
    scene = data / "Maps" / folder / "Placements/Scene" / (folder + ".worldsequences.json")
    require(scene.is_file() and scene.resolve().is_relative_to(data.resolve()), scene)
    return scene


def class_selection(camera):
    require(camera["areaId"] == "LV_LOBBY_CLASSSELECT_SL00", CINEMATICS)
    scenes = {scene["classId"]: scene for scene in camera["scenes"]}
    require(len(scenes) == len(camera["scenes"]) and scenes.keys() == CLASS_BACKGROUNDS.keys(), CINEMATICS)
    backgrounds = {}
    for job, (number, name) in CLASS_BACKGROUNDS.items():
        # LevelRegistry의 캐릭터 선택 레벨은 배경을 생략한 장면에 SL10을 쓴다.
        area = scenes[job].get("backgroundAreaId", DEFAULT_BACKGROUND)
        require(area == "LV_LOBBY_CLASSSELECT_SL" + number, f"{CINEMATICS}: {job}")
        backgrounds[name] = f"Maps/{AREAS[area][0]}/Map.json"
    return {"cinematics": CINEMATICS, "backgrounds": backgrounds}


def documents(data, rows):
    routes, maps, development = {}, {}, {}
    selection = class_selection(read_json(data / CINEMATICS))
    backgrounds = set(selection["backgrounds"].values())
    for area, (folder, title) in AREAS.items():
        routes[area] = {"folder": folder, "title": title}
        root = Path("Maps") / folder
        row = rows[area]
        # 화면 목록은 하나로 묶고, 실행 중 장면을 찾는 areas는 기존 경로를 유지한다.
        path = (root / "Map.json").as_posix()
        if path not in backgrounds:
            listing = development if row["kind"] == "development" else maps
            require(title not in listing, title)
            listing[title] = path
        details = {}
        if folder == "CharacterSelect":
            details["classSelection"] = selection
        elif folder == "TrainingGround":
            details["purpose"] = "개발 레벨에서 플레이어 스폰과 이동을 시험하는 소형 훈련장"
        elif folder == "TrainingMap":
            details["purpose"] = "맵 도구에서 원형 경기장의 전체 배치를 편집하는 장면. 스폰과 길찾기 없음"
        source = original(data, area, row)
        groups, count = placements(source, area)
        packages = package_indexes(area, groups)
        docs = dict(originals(data, area))
        for name, path in docs.items():
            if name.startswith("World/"):
                check_document(path, area, *WORLD[path.name])
            else:
                check_navigation(path, area)
            yield root / name, path.read_bytes()
        for name, (_, contents) in packages.items():
            yield root / name, contents
        scene = [source]
        sequence = source.with_suffix(".worldsequences.json")
        indexes = {}
        if sequence.exists():
            indexes = sequence_indexes(sequence, area)
            for name, contents in indexes.items():
                yield root / name, contents
            scene.append(sequence)
        for path in scene:
            yield root / "Placements/Scene" / scene_name(path, folder), path.read_bytes()
        sources = sorted((data / "Navigation").glob(area + ".*navsource"))
        yield root / "Map.json", encode({
            "title": title, "areaId": area, "kind": row["kind"],
            **details,
            "world": [name for name in docs if name.startswith("World/")],
            "navigation": [name for name in docs if name.startswith("Navigation/")],
            "terrain": ["Data/Navigation/" + p.name for p in sources],
            "scene": ["Placements/Scene/" + scene_name(p, folder) for p in scene],
            **({"originalIndexes": list(indexes)} if indexes else {}),
            "placements": {"original": row["sourcePlacements"], "originalCount": count,
                           "catalogCount": row["placementCount"],
                           "packages": [index for index, _ in packages.values()]},
            "resources": {k: v for k, v in row.items() if k.startswith("source") and k not in {"sourcePlacements", "sourceSequences"}},
        })
    yield CATALOG, encode({
        "schema": "lostark.map-folders", "formatVersion": 1,
        "maps": maps, "development": development, "areas": routes,
    })


def validate(data, rows, exact):
    total = 0
    for relative, expected in documents(data, rows):
        path = data / relative
        require(path.resolve().is_relative_to(data.resolve()), path)
        if relative.parent.name not in {"World", "Navigation", "Scene"}:
            # Git의 Windows 체크아웃에서는 새 색인만 CRLF가 될 수 있다. 저작 원본 사본은 바이트로 비교한다.
            require(path.read_bytes().replace(b"\r\n", b"\n") == expected, f"diff: {relative}")
        elif exact:
            require(path.read_bytes() == expected, f"diff: {relative}")
        elif relative.parent.name == "Scene":
            require(path.is_file(), path)
        elif relative.parent.name == "World":
            area = next(key for key, (folder, _) in AREAS.items() if folder == relative.parts[1])
            check_document(path, area, *WORLD[path.name])
        else:
            area = next(key for key, (folder, _) in AREAS.items() if folder == relative.parts[1])
            check_navigation(path, area)
        total += 1
    for area, (folder, _) in AREAS.items():
        source = original(data, area, rows[area])
        root = data / "Maps" / folder
        scene = root / "Placements/Scene"
        require(scene.is_dir() and scene.resolve().is_relative_to(data.resolve()), scene)
        if not exact:
            active = scene / scene_name(source, folder)
            placements(active, area)
            sequences = active.with_suffix(".worldsequences.json")
            if sequences.exists():
                sequence_indexes(sequences, area)
            require(sequences.exists() == source.with_suffix(".worldsequences.json").exists(), sequences)
        for path in (root / "Navigation").glob("*"):
            if path.is_file() and path.suffix in {".navpaint", ".navregions", ".navblockers"}:
                require(path.name == navigation_name(path, path.stem.split(".")[0]), path)
                check_navigation(path, area)
    print(f"maps: {len(rows)} areas, {total} documents, {'original parity' if exact else 'validated'}")


def export(data, rows):
    # 신규 폴더를 완성한 뒤 경로 목록을 마지막에 노출한다. 기존 편집본은 교체하지 않는다.
    paths = [Path("Maps") / folder for folder, _ in AREAS.values()] + [CATALOG]
    for relative in paths:
        target = data / relative
        require(target.resolve().is_relative_to(data.resolve()) and not target.is_symlink(), target)
        require(not target.exists(), f"already exists: {relative}")
    with tempfile.TemporaryDirectory(dir=data) as tmp:
        stage = Path(tmp)
        for relative, body in documents(data, rows):
            path = stage / relative
            path.parent.mkdir(exist_ok=True, parents=True)
            with path.open("xb") as out:
                out.write(body)
        for relative in paths:
            target = data / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            require(not target.exists(), target)
            (stage / relative).rename(target)


def prepare(data, rows, folder):
    area = next(key for key, (name, _) in AREAS.items() if name == folder)
    dest = data / "Maps" / folder / "Placements/Scene"
    require(not dest.exists(), f"already exists: {dest}")
    routes = read_json(data / CATALOG)
    require(routes["schema"] == "lostark.map-folders" and routes["formatVersion"] == 1
            and routes["areas"][area]["folder"] == folder, data / CATALOG)
    require(dest.parent.resolve().is_relative_to(data.resolve()), dest)
    source = original(data, area, rows[area])
    placements(source, area)
    sequence = source.with_suffix(".worldsequences.json")
    if sequence.exists():
        sequence_indexes(sequence, area)
    # 맵 도구는 같은 폴더의 시퀀스를 함께 연다. 복제 도중에는 두 문서를 공개하지 않는다.
    with tempfile.TemporaryDirectory(dir=dest.parent) as directory:
        stage = Path(directory) / "Scene"
        stage.mkdir()
        for path in (source, source.with_suffix(".worldsequences.json")):
            if path.is_file():
                shutil.copyfile(path, stage / scene_name(path, folder))
                require((stage / scene_name(path, folder)).read_bytes() == path.read_bytes(), path)
        require((stage / scene_name(source, folder)).is_file() and not dest.exists(), source)
        stage.rename(dest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    actions = parser.add_mutually_exclusive_group(required=True)
    for action in ("export", "check", "validate"):
        actions.add_argument("--" + action, action="store_true")
    actions.add_argument("--prepare", choices=[folder for folder, _ in AREAS.values()])
    args = parser.parse_args()
    data = args.root.resolve(strict=True) / "Data"
    rows = catalog(data)
    if args.export:
        export(data, rows)
    if args.prepare:
        prepare(data, rows, args.prepare)
    validate(data, rows, args.check or args.export)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, IndexError, TypeError, OSError) as error:
        raise SystemExit(f"maps: {error}") from error
