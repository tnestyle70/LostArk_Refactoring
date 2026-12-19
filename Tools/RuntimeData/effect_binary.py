"""게시 시에만 저작 경로를 해석한다. 제품은 색인에서 실제 파일명과 원문 지문을 얻는다."""
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Tools/EffectPipeline"))
from effect_authoring_paths import resolve_effect_path
sys.path.pop(0)

HEADER = struct.Struct("<8sII32s32s32s")
KIND = "DIRECT_AUTHORED_DOCUMENT"
SCHEMA = ROOT / "Client/Private/Effect_RuntimeBinary_Fields.inl"
U32 = struct.Struct("<I").pack


@dataclass(frozen=True)
class Entry:
    asset: str
    logical: str
    source: Path
    digest: bytes
    size: int

    def encode(self):
        row = bytearray()
        for value in (self.asset, KIND, self.logical, "Effects/Authored/" + self.source.name):
            data = value.encode("utf-8")
            row += U32(len(data)) + data
        return row + self.digest + U32(self.size)


def unique(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError("duplicate catalog key")
    return result


def identity(path):
    if not 0 < path.stat().st_size <= 64 << 20:
        raise ValueError(f"invalid effect size: {path}")
    source = path.read_bytes()
    return sha256(source).digest(), len(source)


def valid_id(value):
    return (isinstance(value, str) and len(value) <= 256 and
            re.fullmatch(r"[a-zA-Z0-9_-]+(?:\.[a-zA-Z0-9_-]+)*", value))


def read_catalog(root):
    folder = root / "Data/Effects"
    catalog = folder / "EffectCatalog.json"
    if not 0 < catalog.stat().st_size <= 16 << 20:
        raise ValueError("invalid catalog size")
    raw = catalog.read_bytes()
    doc = json.loads(raw.decode("utf-8"), object_pairs_hook=unique)
    if (not isinstance(doc, dict) or doc.keys() != {"schema", "formatVersion", "effects"} or
            doc["schema"] != "lostark.effect-catalog" or type(doc["formatVersion"]) is not int or
            doc["formatVersion"] != 1 or not isinstance(doc["effects"], list) or
            not 0 < len(doc["effects"]) <= 100_000):
        raise ValueError("unsupported effect catalog")
    entries = []
    ids, names, paths = set(), set(), set()
    for row in doc["effects"]:
        if (not isinstance(row, dict) or row.keys() != {"effectAssetId", "payloadKind", "authoringPath"}
                or row["payloadKind"] != KIND or not valid_id(row["effectAssetId"])):
            raise ValueError(f"unsupported effect catalog row: {row}")
        asset, name = row["effectAssetId"], row["authoringPath"]
        if (not isinstance(name, str) or not name.startswith("Effects/Authored/")
                or not name.endswith(".effect.json") or not valid_id(name[17:-12])):
            raise ValueError(f"invalid effect path: {name}")
        path = resolve_effect_path(root / "Data" / name).resolve(strict=True)
        if (path.parent != folder / "Authored" or not valid_id(path.name[:-12]) or
                asset in ids or name.lower() in names or path.name.lower() in paths):
            raise ValueError(f"unsafe or duplicate effect: {name}")
        ids.add(asset)
        names.add(name.lower())
        paths.add(path.name.lower())
        entries.append(Entry(asset, name, path, *identity(path)))
    payload = b"".join(entry.encode() for entry in entries)
    prefix = b"LAIDX001" + U32(len(entries)) + U32(len(raw)) + sha256(raw).digest()
    if len(payload) + 80 > 32 << 20:
        raise ValueError("effect index too large")
    return entries, prefix + sha256(prefix + payload).digest() + payload


def known_rejection(entry):
    # 이관 전에도 재생되지 않던 문서만 원문 지문과 거절 사유를 함께 고정한다.
    previous = REJECTIONS.get(entry.asset)
    if previous and previous["source"] == entry.digest.hex():
        return previous["reason"]
    return None


REJECTIONS = json.loads(Path(__file__).with_name("known_rejections.json").read_bytes())


def rejection_record(entry, schema):
    reason = known_rejection(entry).encode("utf-8")
    prefix = b"LAREJ001" + U32(1) + U32(len(reason)) + entry.digest + schema
    return prefix + sha256(prefix + reason).digest() + reason


def matches(target, entry, schema):
    try:
        with target.open("rb") as stream:
            header = stream.read(HEADER.size)
            if len(header) != HEADER.size:
                return False
            magic, version, length, source, fields, expected = HEADER.unpack(header)
            if magic == b"LAREJ001" and known_rejection(entry):
                expected_record = rejection_record(entry, schema)
                return header + stream.read(len(expected_record)) == expected_record
            if (magic != b"LAEFF001" or version != 1 or source != entry.digest or fields != schema
                    or not 0 < length <= 256 << 20 or os.fstat(stream.fileno()).st_size != HEADER.size + length):
                return False
            digest = sha256(header[:80])
            while chunk := stream.read(1 << 20):
                digest.update(chunk)
            return digest.digest() == expected
    except FileNotFoundError:
        return False


def compile_jobs(jobs, scratch, workers, root):
    # 프로세스마다 여러 문서를 순차 처리해 파일마다 라이브러리를 다시 로드하지 않는다.
    config = "Debug" if (ROOT / "Client/Default/x64/Debug/ClientGame.lib").exists() else "Release"
    command = Path(__file__).with_name("Build-EffectCompiler.cmd")
    result = subprocess.run([command, config, scratch], cwd=ROOT, capture_output=True)
    if result.returncode:
        raise ValueError("Build Client first. EffectCompiler build failed:\n" +
                         (result.stdout + result.stderr).decode(errors="replace")[-2500:])
    env = dict(os.environ, LOSTARK_PROJECT_DATA_ROOT=str(root / "Data"),
               LOSTARK_RESOURCE_ROOT=str(root / "Client/Bin/Resources"),
               PATH=str(ROOT / "Client/Bin" / config) + os.pathsep + os.environ["PATH"])

    def run(index):
        manifest = scratch / f"jobs-{index}.tsv"
        with manifest.open("w", encoding="utf-8", newline="\n") as output:
            for entry, target in jobs[index::workers]:
                output.write(f"{entry.asset}\t{entry.source}\t{target}\n")
        proc = subprocess.run([scratch / "EffectCompiler.exe", manifest], cwd=ROOT / "Client/Default",
                              env=env, capture_output=True)
        if proc.returncode == 4:
            # 도구 자체 오류나 새로 생긴 파싱 실패는 전체 교체를 중단한다.
            failures = proc.stderr.decode("utf-8").splitlines()
            pending = {item.asset: (item, path) for item, path in jobs[index::workers]}
            schema = bytes.fromhex(SCHEMA.read_text("utf-8").splitlines()[0].split()[-1])
            for line in failures:
                asset, _, message = line.partition(": ")
                if asset not in pending or message != known_rejection(pending[asset][0]):
                    raise ValueError(line)
                entry, path = pending.pop(asset)
                path.write_bytes(rejection_record(entry, schema))
            if failures:
                return
        if proc.returncode:
            raise ValueError(f"EffectCompiler exit {proc.returncode}\n" +
                             (proc.stdout + proc.stderr).decode(errors="replace")[:3500])

    workers = min(workers, len(jobs))
    with ThreadPoolExecutor(max_workers=workers) as pool:
        list(pool.map(run, range(workers)))


def promote(files, scratch):
    # 색인은 마지막에 교체한다. 도중에 실패하면 이번에 바꾼 파일만 역순으로 복구한다.
    done = []
    try:
        for stage, target in files:
            previous = None
            if target.is_symlink() or (target.exists() and not target.is_file()):
                raise ValueError(f"unsafe binary target: {target}")
            if target.exists():
                previous = scratch / f"old-{len(done)}"
                shutil.copyfile(target, previous)
            os.replace(stage, target)
            done.append((target, previous))
    except BaseException:
        for target, previous in reversed(done):
            if previous:
                os.replace(previous, target)
            else:
                target.unlink(missing_ok=True)
        raise


def publish_effects(root, mode, workers, force=False, source=None, output=None):
    root = Path(root).resolve(strict=True)
    folder = root / "Data/Effects"
    index = folder / "EffectCatalog.json.lbin"
    entries, data = read_catalog(root)
    if source:
        source = resolve_effect_path(Path(source).resolve()).resolve(strict=True)
        if not any(e.source == source for e in entries):
            raise ValueError(f"unregistered effect: {source}")
    if output:
        output = Path(output).absolute()
        if output.suffix != ".lbin" or output == index or output.parent.resolve() == folder / "Authored":
            raise ValueError("use --input without --output for a catalog update")
    check = subprocess.run([sys.executable, "-I", "-B", Path(__file__).with_name("generate_effect_fields.py"),
                            "--check"], capture_output=True)
    if check.returncode:
        raise ValueError("regenerate Effect_RuntimeBinary_Fields.inl and rebuild Client")
    schema = bytes.fromhex(SCHEMA.read_text("utf-8").splitlines()[0].split()[-1])
    results = []
    with tempfile.TemporaryDirectory(dir=output.parent if output else folder, prefix=".effect-") as name:
        scratch = Path(name)
        jobs, files = [], []
        for entry in entries:
            if output and entry.source != source:
                continue
            target = output or Path(str(entry.source) + ".lbin")
            if target.is_symlink():
                raise ValueError(f"unsafe target: {target}")
            if source and entry.source != source:
                if not matches(target, entry, schema):
                    raise ValueError(f"run --batch effect first: {target}")
                continue
            if not force and mode != "validate" and matches(target, entry, schema):
                results.append("checked" if mode == "check" else "current")
                continue
            if mode == "check":
                raise ValueError(f"missing, stale, or corrupt effect binary: {target}")
            stage = scratch / f"{len(jobs)}.lbin"
            jobs.append((entry, stage))
            files.append((stage, target))
            results.append("validated" if mode == "validate" else "published")
        if jobs:
            compile_jobs(jobs, scratch, workers, root)
            for entry, stage in jobs:
                if not matches(stage, entry, schema):
                    raise ValueError(f"compiler output does not match {entry.asset}")
        if not output:
            if index.is_symlink():
                raise ValueError("unsafe index target")
            if mode == "validate":
                results.append("validated")
            elif index.exists() and index.stat().st_size == len(data) and index.read_bytes() == data:
                results.append("checked" if mode == "check" else "current")
            elif mode == "check":
                raise ValueError("missing or stale effect index")
            else:
                stage = scratch / "index.lbin"
                stage.write_bytes(data)
                files.append((stage, index))
                results.append("published")
        if read_catalog(root) != (entries, data):
            raise ValueError("effect catalog or source changed during publication")
        if mode == "build":
            promote(files, scratch)
        for entry in entries:
            if (not source or source == entry.source) and known_rejection(entry):
                target = output or Path(str(entry.source) + ".lbin")
                if mode == "validate":
                    target = next(stage for item, stage in jobs if item == entry)
                with target.open("rb") as stream:
                    if stream.read(8) == b"LAREJ001":
                        print(f"Unavailable effect: {entry.asset}: {known_rejection(entry)}", file=sys.stderr)
                        results.append("unavailable")
    return results
