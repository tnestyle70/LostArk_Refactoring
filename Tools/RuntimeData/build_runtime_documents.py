"""맵 문서와 이펙트 구조체를 제품용 바이너리로 게시한다."""

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor


ROOT = Path(__file__).resolve().parents[2]
MAGIC = b"LADOC001"
HEADER = struct.Struct("<8sII32s32s")
U32 = struct.Struct("<I").pack
NUMBER = struct.Struct("<Bd").pack
LIMITS = {"map": (1, 128 << 20, 8_000_000), "layer": (3, 64 << 20, 3_000_000)}
MAX_BINARY = 256 << 20
# Loading_MapCatalog에서 Read_RowCount가 받는 순서와 상한이다.
MAP_ARRAYS = {"materials": 32768, "placementWind": 65536, "placementLighting": 65536}
ABSENT = 0xFFFFFFFF


class IntegerToken(float):
    """원문의 정수 표기와 -0을 유지한다. 엔진 내부 수치는 양쪽 모두 double이다."""

    __slots__ = ()


def floating_point(token):
    value = float(token)
    if value == 0.0 and re.search(r"[1-9]", token.lower().split("e", 1)[0]):
        raise ValueError("number underflows binary64")
    return value


def reject_constant(token):
    raise ValueError(f"non-finite JSON number: {token}")


def unique_object(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError("duplicate JSON key")
    return result


def parse(source):
    # UTF-8만 허용한다. json.loads(bytes)의 UTF-16/32 및 BOM 자동 판별을 피한다.
    return json.loads(source.decode("utf-8"), object_pairs_hook=unique_object,
                      parse_int=IntegerToken, parse_float=floating_point, parse_constant=reject_constant)


class Encoder:
    def __init__(self, limit):
        self.remaining = limit
        self.indices = {}
        self.strings = bytearray()
        self.tree = bytearray()

    def intern(self, text):
        index = self.indices.get(text)
        if index is None:
            index = len(self.indices)
            self.indices[text] = index
            encoded = text.encode("utf-8")
            self.strings += U32(len(encoded))
            self.strings += encoded
        return U32(index)

    def value(self, node, depth):
        self.remaining -= 1
        if depth > 64 or self.remaining < 0:
            raise ValueError("JSON depth or value count exceeds the engine limit")
        tree = self.tree
        if node is None:
            tree.append(0)
        elif type(node) is bool:
            tree.append(2 if node else 1)
        elif isinstance(node, float):
            if not math.isfinite(node):
                raise ValueError("number overflows binary64")
            tree += NUMBER(3 if type(node) is IntegerToken else 4, node)
        elif isinstance(node, str):
            tree.append(5)
            tree += self.intern(node)
        elif isinstance(node, list):
            tree.append(6)
            tree += U32(len(node))
            for child in node:
                self.value(child, depth + 1)
        else:
            tree.append(7)
            tree += U32(len(node))
            for key, child in node.items():
                tree += self.intern(key)
                self.value(child, depth + 1)
        if HEADER.size + 4 + len(tree) + len(self.strings) > MAX_BINARY:
            raise ValueError("binary exceeds 256 MiB")

    def document(self, root, kind):
        if not isinstance(root, dict):
            raise ValueError("document root must be an object")
        if kind == "layer":
            self.value(root, 0)
            return
        # 맵은 큰 배열 세 개만 행 단위로 읽는다. 없는 배열과 빈 배열을 구분한다.
        self.value({key: value for key, value in root.items() if key not in MAP_ARRAYS}, 0)
        for key, maximum in MAP_ARRAYS.items():
            if key not in root:
                self.tree += U32(ABSENT)
                continue
            rows = root[key]
            if not isinstance(rows, list) or len(rows) > maximum:
                raise ValueError(f"{key} must be an array with at most {maximum} rows")
            self.remaining -= 1
            if self.remaining < 0:
                raise ValueError("JSON value count exceeds the engine limit")
            self.tree += U32(len(rows))
            for row in rows:
                if not isinstance(row, dict):
                    raise ValueError(f"{key} contains a non-object row")
                self.value(row, 2)


def encode(source, kind):
    kind_id, max_bytes, max_values = LIMITS[kind]
    if len(source) > max_bytes:
        raise ValueError("source exceeds the engine byte limit")
    writer = Encoder(max_values)
    writer.document(parse(source), kind)
    prefix = MAGIC + U32(kind_id) + U32(len(source)) + hashlib.sha256(source).digest()
    parts = (U32(len(writer.indices)), writer.strings, writer.tree)
    if HEADER.size + sum(map(len, parts)) > MAX_BINARY:
        raise ValueError("binary exceeds 256 MiB")
    digest = hashlib.sha256(prefix)
    for part in parts:
        digest.update(part)
    return b"".join((prefix, digest.digest(), *parts))


def read_source(path, kind):
    with path.open("rb") as stream:
        limit = LIMITS[kind][1]
        if os.fstat(stream.fileno()).st_size > limit:
            raise ValueError("source exceeds the engine byte limit")
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError("source grew beyond the engine byte limit")
    return data


def matches(path, source, kind):
    """증분 게시 전에 원문과 바이너리 양쪽의 해시를 확인한다."""
    try:
        with path.open("rb") as stream:
            length = os.fstat(stream.fileno()).st_size
            if not HEADER.size < length <= MAX_BINARY:
                return False
            header = stream.read(HEADER.size)
            if len(header) != HEADER.size:
                return False
            magic, code, size, original, expected = HEADER.unpack(header)
            if (magic != MAGIC or code != LIMITS[kind][0] or size != len(source)
                    or original != hashlib.sha256(source).digest()):
                return False
            digest = hashlib.sha256(header[:48])
            while chunk := stream.read(1 << 20):
                digest.update(chunk)
            return digest.digest() == expected
    except FileNotFoundError:
        return False


def publish(path, kind, output=None, mode="build", force=False):
    path = Path(path)
    target = Path(output) if output else Path(str(path) + ".lbin")
    if target.suffix.lower() != ".lbin" or target.resolve() == path.resolve() or target.is_symlink():
        raise ValueError("output must be a separate .lbin file")
    source = read_source(path, kind)
    if mode == "build" and not force and matches(target, source, kind):
        if read_source(path, kind) != source:
            raise ValueError("source changed while checking the cache")
        return "current"
    binary = encode(source, kind)
    if mode == "validate":
        return "validated"
    if mode == "check":
        if (not target.is_file() or target.stat().st_size != len(binary) or target.read_bytes() != binary
                or read_source(path, kind) != source):
            raise ValueError(f"missing or stale binary: {target}")
        return "checked"
    # JSON을 갱신한 편집기가 있으면 직전 바이너리를 유지한다. 제품은 게시한 바이너리만 읽는다.
    stream = tempfile.NamedTemporaryFile(dir=target.parent, prefix=".ladoc-", delete=False)
    temporary = Path(stream.name)
    try:
        with stream:
            stream.write(binary)
            stream.flush()
            os.fsync(stream.fileno())
        if read_source(path, kind) != source:
            raise ValueError("source changed during publication")
        os.replace(temporary, target)
    finally:
        temporary.unlink(missing_ok=True)
    return "published"


def batch_inputs(root, batch):
    if batch in ("map", "all"):
        maps = sorted((root / "Client/Bin/DataFiles/Map").glob("*.mapmaterials.json"))
        if not maps:
            raise ValueError("no published map material documents")
        for path in maps:
            yield path, "map"
        for path in sorted(maps[0].parent.glob("*.json")):
            if path.name.endswith((".maplights.json", ".mapeffects.json", ".mapwater.json",
                                   ".mapmotions.json", ".worldsequences.json", ".camerashots.json")):
                yield path, "layer"


def build_one(args):
    path, kind, output, mode, force = args
    try:
        return publish(path, kind, output, mode, force)
    except (OSError, ValueError, RecursionError) as error:
        raise ValueError(f"{path}: {error}") from error


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--input", type=Path)
    source.add_argument("--batch", choices=("map", "effect", "all"))
    parser.add_argument("--kind", choices=(*LIMITS, "effect"))
    parser.add_argument("--output", type=Path)
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--workers", type=int, default=1)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_const", dest="mode", const="check")
    mode.add_argument("--validate", action="store_const", dest="mode", const="validate")
    mode.add_argument("--force", action="store_true")
    parser.set_defaults(mode="build")
    args = parser.parse_args(argv)
    if not 1 <= args.workers <= 16:
        parser.error("--workers must be between 1 and 16")
    if args.input and not args.kind:
        parser.error("--input requires --kind")
    if args.batch and (args.kind or args.output):
        parser.error("--kind and --output are only valid with --input")
    try:
        inputs = list(batch_inputs(args.root, args.batch)) if args.batch else [(args.input, args.kind)]
        jobs = [(path, kind, args.output, args.mode, args.force) for path, kind in inputs if kind != "effect"]
        if args.workers == 1 or len(jobs) <= 1:
            results = list(map(build_one, jobs))
        else:
            with ProcessPoolExecutor(max_workers=args.workers) as pool:
                results = list(pool.map(build_one, jobs))
        if args.kind == "effect" or args.batch in ("all", "effect"):
            sys.path.insert(0, str(Path(__file__).resolve().parent))
            from effect_binary import publish_effects
            results.extend(publish_effects(args.root, args.mode, args.workers, args.force, args.input, args.output))
        print(json.dumps({key: results.count(key) for key in sorted(set(results))}))
        return 0
    except (OSError, ValueError, RecursionError) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
