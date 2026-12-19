"""Resolve saved Effect IDs and historical catalog paths into authoring file paths."""
import fnmatch
import json
import re
from functools import lru_cache
from pathlib import Path


_STEM = re.compile(r"effect\.[a-z0-9_-]+(?:\.[a-z0-9_-]+)*\Z")
_SUFFIXES = {"Authored": ".effect.json", "Sequences": ".effectsequence.json"}


def _unique_keys(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate Effect authoring path key: {key}")
        result[key] = value
    return result


@lru_cache(maxsize=8)
def _load(index, stamp, size):
    # 수정 중인 인덱스는 기존 캐시가 대신하지 않는다. 양방향 중복을 먼저 검사한다.
    if size > 4 * 1024 * 1024:
        raise ValueError(f"Effect authoring path index exceeds its size limit: {index}")
    document = json.loads(index.read_bytes(), object_pairs_hook=_unique_keys)
    if (not isinstance(document, dict) or document.keys() != {"schema", "formatVersion", "paths"}
            or document["schema"] != "lostark.effect-authoring-paths"
            or type(document["formatVersion"]) is not int or document["formatVersion"] != 1
            or not isinstance(document["paths"], dict)):
        raise ValueError(f"Invalid Effect authoring path index: {index}")
    forward = document["paths"]
    reverse = {}
    for asset, stem in forward.items():
        if (not _STEM.fullmatch(asset) or not isinstance(stem, str) or not _STEM.fullmatch(stem)
                or stem in reverse or stem in forward):
            raise ValueError(f"Conflicting or invalid Effect authoring path: {asset}: {stem}")
        reverse[stem] = asset
    return forward, reverse


def _names(directory):
    if directory.name not in _SUFFIXES or directory.parent.name != "Effects":
        return {}, {}
    index = directory.parent / "EffectAuthoringPaths.json"
    try:
        stat = index.stat()
    except FileNotFoundError:
        return {}, {}
    return _load(index.resolve(), stat.st_mtime_ns, stat.st_size)


def resolve_effect_path(path):
    """Return the physical document or sequence path; preserve standalone evidence roots."""
    path = Path(path)
    suffix = _SUFFIXES.get(path.parent.name)
    if not suffix or not path.name.endswith(suffix):
        return path
    stem = path.name[:-len(suffix)]
    forward, reverse = _names(path.parent)
    asset = reverse.get(stem, stem)
    registered = forward.get(asset)
    if registered is None:
        return path
    canonical = path.with_name(registered + suffix)
    legacy = path.with_name(asset + suffix)
    if legacy.exists():
        if canonical.exists():
            raise ValueError(f"Two Effect files claim {asset}: {legacy} and {canonical}")
        return legacy
    return canonical


def effect_id_from_path(path):
    """Resolve the saved ID when a filesystem scan starts from the physical name."""
    path = Path(path)
    suffix = _SUFFIXES.get(path.parent.name, ".effect.json")
    stem = path.name.removesuffix(suffix)
    return _names(path.parent)[1].get(stem, stem)


def glob_effect_paths(directory, pattern):
    """Search physical names and historical ID patterns without returning a file twice."""
    directory = Path(directory)
    suffix = _SUFFIXES.get(directory.name)
    if directory.parent.name != "Effects" or not suffix or not pattern.endswith(suffix):
        return directory.glob(pattern)
    forward, reverse = _names(directory)

    def matching():
        for path in directory.glob("*" + suffix):
            stem = path.name[:-len(suffix)]
            asset = reverse.get(stem, stem)
            if fnmatch.fnmatchcase(path.name, pattern) or fnmatch.fnmatchcase(asset + suffix, pattern):
                yield resolve_effect_path(path) if asset in forward else path

    return matching()
