"""베른 catalog 전체의 실제 geometry를 순차 베이크하고 검증된 LOD 패키지만 설치한다.

원본 모델/재질/배치를 수정하지 않는다. Native baker는 제품의 CPU decoder와
StaticMeshLod 생성·검증을 사용한다. 설치물은 원본 VB를 공유하는 파생 IB다.
"""
from __future__ import annotations

import argparse
from contextlib import contextmanager
import ctypes
import hashlib
import json
import math
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import time
import uuid

REPORT_VERSION = 2
CODEC_VERSION = 6
RANGE_COUNT = 11
PROTECTED_FIRST = 6
PROTECTED_DENOMINATORS = (2, 3, 4, 6, 8)
ALGORITHM = 'protected-variants-v6-uv100-normal1-lockborder-error0.004'
QUALITY_NOTE = ('Quantitative protected candidate, not a guarantee of visual quality. '
                'Original material rendering and user image review are still required. '
                'Counts are mesh/policy source geometry, not visible-frame GPU work or game FPS.')


class NativeBoundError(RuntimeError):
    """시간/메모리 예산 초과는 다음 모델도 시작하지 않고 전체 작업을 멈춘다."""


# 대표 호출 위치 · build_bern_model_lowpoly.py의 main
# iter(lambda: source.read(1024 * 1024), b'')에서 block를 순서대로 읽어 value.update 호출로 결과를 누적한다.
def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open('rb') as source:
        for block in iter(lambda: source.read(1024 * 1024), b''):
            value.update(block)
    return value.hexdigest()


# 대표 호출 위치 · analyze_bern_lod_variants.py의 main (path에 args.output 전달)
# 전달받은 value 값을 json.dump 호출에 넘겨 하위 처리를 수행한다.
def atomic_json(path: Path, value: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + f'.{os.getpid()}.tmp')
    with temporary.open('w', encoding='utf-8', newline='\n') as output:
        json.dump(value, output, ensure_ascii=False, indent=2, allow_nan=False)
        output.write('\n')
        output.flush()
        os.fsync(output.fileno())
    os.replace(temporary, path)


# 대표 호출 위치 · build_bern_model_lowpoly.py의 main
@contextmanager
def exclusive_lock(directory: Path, name: str):
    """같은 output/설치 위치의 협력 writer를 전체 작업 동안 직렬화한다."""
    directory.mkdir(parents=True, exist_ok=True)
    lock = directory / name
    token = f'{os.getpid()}:{uuid.uuid4()}'
    try:
        handle = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
    except FileExistsError as error:
        raise RuntimeError(f'Another bake/install owns {lock}; no files overwritten') from error
    try:
        with os.fdopen(handle, 'w', encoding='utf-8') as stream:
            stream.write(token)
            stream.flush()
            os.fsync(stream.fileno())
        yield
    finally:
        if lock.is_file() and lock.read_text(encoding='utf-8') == token:
            lock.unlink()


# 대표 호출 위치 · inventory (root에 mapset.parent 전달)
# 전달받은 root 값을 path.is_relative_to 호출에 넘겨 하위 처리를 수행한다.
def inside(root: Path, relative: str) -> Path:
    path = (root / relative).resolve()
    if path == root or not path.is_relative_to(root):
        raise ValueError(f'Path escapes its root: {relative}')
    return path


# 호출 위치 · inventory
# path 경로에서 텍스트를 읽어 입력으로 사용한다.
def tokens(path: Path) -> list[list[str]]:
    return [shlex.split(line, posix=True) for line in path.read_text(encoding='utf-8-sig').splitlines() if line.strip()]


# 대표 호출 위치 · build_bern_model_lowpoly.py의 main
# 입력 검사에서 len(shard) != 5 조건이 성립하면 ValueError 예외를 발생시킨다.
def inventory(mapset: Path, resources: Path) -> dict:
    lines = tokens(mapset)
    if lines[0][:3] != ['LOSTARK_MAP_SHARD_SET', '1', 'LV_BER_BERNCASTLE'] or int(lines[0][3]) != len(lines) - 1:
        raise ValueError('Unexpected Bern mapset header/count')
    inputs = [{'path': str(mapset), 'sha256': digest(mapset)}]
    models: dict[str, dict] = {}
    identities: dict[str, str] = {}
    placements = 0
    for shard in lines[1:]:
        if len(shard) != 5:
            raise ValueError('Malformed shard row')
        catalog = inside(mapset.parent, shard[1])
        rows = tokens(catalog)
        header = rows[0]
        if header[:3] != ['LOSTARK_MAP_ASSET_CATALOG', '5', 'LV_BER_BERNCASTLE'] or int(header[3]) != len(rows) - 1:
            raise ValueError(f'Unexpected catalog header/count: {catalog}')
        if len(rows) - 1 != int(shard[3]):
            raise ValueError(f'Shard catalog count mismatch: {catalog}')
        inputs.append({'path': str(catalog), 'sha256': digest(catalog)})
        placements += int(shard[4])
        for row in rows[1:]:
            if len(row) != 26:
                raise ValueError(f'Unexpected catalog v5 column count: {catalog}: {len(row)}')
            asset_id, model_relative = row[0], row[2]
            path = inside(resources, model_relative)
            if path.suffix.lower() != '.wmodel' or not path.is_file():
                raise ValueError(f'Missing installed WModel: {path}')
            identity = str(path).casefold()
            if asset_id in identities and identities[asset_id] != identity:
                raise ValueError(f'Conflicting asset ID: {asset_id}')
            identities[asset_id] = identity
            model = models.setdefault(identity, {'path': str(path), 'resourcePath': path.relative_to(resources).as_posix(), 'preScale': 0.01, 'assets': []})
            model['assets'].append({'assetId': asset_id, 'shard': shard[0], 'group': row[8]})
    ordered = sorted(models.values(), key=lambda value: value['resourcePath'])
    for row in ordered:
        path = Path(row['path'])
        row['bytes'] = path.stat().st_size
        row['sha256'] = digest(path)
    return {'schema': 'lostark.bern-static-lod-inventory', 'version': 1, 'resources': str(resources),
            'mapset': str(mapset), 'catalogInputs': inputs, 'shards': len(lines) - 1,
            'assetIds': len(identities), 'placementRowsInMapset': placements,
            'uniqueModels': len(ordered), 'modelBytes': sum(row['bytes'] for row in ordered),
            'scope': 'All models referenced by all Bern mapset catalogs, including hidden/unloaded placements and aliases. Runtime material/deformation admission still applies.',
            'models': ordered}


# 호출 위치 · run_native
# 본문의 실패 경로는 OSError 예외로 호출자에게 전달된다.
def free_commit_gib() -> float:
    if os.name != 'nt':
        return float('inf')
    class PerformanceInformation(ctypes.Structure):
        _fields_ = [('cb', ctypes.c_ulong)] + [(name, ctypes.c_size_t) for name in
            ('CommitTotal', 'CommitLimit', 'CommitPeak', 'PhysicalTotal', 'PhysicalAvailable',
             'SystemCache', 'KernelTotal', 'KernelPaged', 'KernelNonpaged', 'PageSize')] + [
            ('HandleCount', ctypes.c_ulong), ('ProcessCount', ctypes.c_ulong), ('ThreadCount', ctypes.c_ulong)]
    info = PerformanceInformation()
    info.cb = ctypes.sizeof(info)
    if not ctypes.windll.psapi.GetPerformanceInfo(ctypes.byref(info), info.cb):
        raise OSError('GetPerformanceInfo failed')
    return (info.CommitLimit - info.CommitTotal) * info.PageSize / (1024 ** 3)


# 호출 위치 · execute (timeout에 args.timeout_seconds 전달)
# 입력 검사에서 free_commit_gib() < 2.0 조건이 성립하면 NativeBoundError 예외를 발생시킨다.
def run_native(command: list[str], log: Path, timeout: float) -> None:
    if free_commit_gib() < 2.0:
        raise NativeBoundError('Native baker not started: free commit is below 2 GiB')
    with log.open('wb') as output:
        process = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT,
            creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        start = time.monotonic()
        try:
            while process.poll() is None:
                if time.monotonic() - start > timeout or free_commit_gib() < 1.5:
                    raise NativeBoundError('Own native baker exceeded its time/memory bound')
                time.sleep(0.25)
            if process.returncode:
                raise RuntimeError(f'Native baker failed ({process.returncode}); see {log}')
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=10)


# 대표 호출 위치 · analyze_bern_lod_variants.py의 analyze
# 전달받은 value 값을 math.isfinite 호출에 넘겨 하위 처리를 수행한다.
def number(value, name: str, *, integer=False, maximum=None):
    if (isinstance(value, bool) or not isinstance(value, int if integer else (int, float)) or
            not math.isfinite(value) or value < 0 or (maximum is not None and value > maximum)):
        raise ValueError(f'Invalid numerical field: {name}')
    return value


# 호출 위치 · validate_report
# 입력 검사에서 metrics[key] > metrics['triangleCount'] 조건이 성립하면 ValueError 예외를 발생시킨다.
def validate_metrics(metrics: dict, vertex_count: int) -> None:
    for key in ('targetIndexCount', 'actualIndexCount', 'referencedVertexCount', 'triangleCount',
                'geometricDegenerateTriangles', 'normalFlipTriangles', 'flags', 'activeUvMask'):
        number(metrics[key], key, integer=True, maximum=0xffffffff)
    if (metrics['flags'] & ~0x7707 or metrics['activeUvMask'] & ~7 or
            metrics['actualIndexCount'] % 3 or
            metrics['triangleCount'] * 3 != metrics['actualIndexCount'] or
            metrics['referencedVertexCount'] > min(vertex_count, metrics['actualIndexCount'])):
        raise ValueError('Inconsistent metric counts/flags')
    for key in ('geometricDegenerateTriangles', 'normalFlipTriangles'):
        if metrics[key] > metrics['triangleCount']:
            raise ValueError('Metric triangle count exceeds source')
    for key in ('localError', 'totalSurfaceArea'):
        number(metrics[key], key)
    number(metrics['normalFlippedAreaFraction'], 'normalFlippedAreaFraction', maximum=1.000001)
    for key in ('uvDegenerateTriangles', 'maximumUvDensityRatio', 'uvDegenerateAreaFractions'):
        if not isinstance(metrics[key], list) or len(metrics[key]) != 3:
            raise ValueError('Expected three UV channels')
        for value in metrics[key]:
            number(value, key, integer=key == 'uvDegenerateTriangles',
                   maximum=metrics['triangleCount'] if key == 'uvDegenerateTriangles' else
                   1.000001 if key == 'uvDegenerateAreaFractions' else None)


# 호출 위치 · 이 파일의 execute에서 호출한다.
def protected_variants(row: dict) -> list[dict]:
    """원본과 후보 지표를 함께 남겨 실패 원인과 추천의 범위를 다시 검토할 수 있다."""
    source = row['sourceMetrics']
    variants = []
    for offset, denominator in enumerate(PROTECTED_DENOMINATORS):
        metric = row['previewMetrics'][offset]
        generated = bool(metric['flags'] & 1)
        reached = bool(metric['flags'] & 2)
        accepted = bool(metric['flags'] & 4)
        actual = metric['actualIndexCount']
        reasons = []
        for channel in range(3):
            if metric['flags'] & (1 << (8 + channel)):
                reasons.append(f'uv{channel}-orientation-inverted-from-source')
            if metric['flags'] & (1 << (12 + channel)):
                reasons.append(f'uv{channel}-orientation-unknown-from-source')
        if not generated:
            reasons.append('no-index-reduction-under-protection' if actual and actual >= row['sourceIndices']
                else 'not-generated:' + row['reason'])
        else:
            if not reached:
                reasons.append('target-missed-under-attribute-border-error-protection')
            if actual >= row['sourceIndices']:
                reasons.append('no-index-reduction')
            count = max(1, metric['triangleCount'])
            original_count = max(1, source['triangleCount'])
            for key in ('geometricDegenerateTriangles', 'normalFlipTriangles'):
                if metric[key] * original_count > source[key] * count:
                    reasons.append(key + '-fraction-increased')
            if metric['normalFlippedAreaFraction'] > source['normalFlippedAreaFraction'] + 1e-6:
                reasons.append('normal-flipped-area-fraction-increased')
            for channel in range(3):
                if not (source['activeUvMask'] & (1 << channel)):
                    continue
                if metric['maximumUvDensityRatio'][channel] > 2.0:
                    reasons.append(f'uv{channel}-density-ratio-exceeds-2')
                if metric['uvDegenerateTriangles'][channel] * original_count > source['uvDegenerateTriangles'][channel] * count:
                    reasons.append(f'uv{channel}-degenerate-triangle-fraction-increased')
                if metric['uvDegenerateAreaFractions'][channel] > source['uvDegenerateAreaFractions'][channel] + 1e-6:
                    reasons.append(f'uv{channel}-degenerate-area-fraction-increased')
            if not accepted and not any(reason != 'target-missed-under-attribute-border-error-protection' for reason in reasons):
                reasons.append('native-quantitative-quality-gate-rejected')
        variants.append({'slot': PROTECTED_FIRST + offset, 'requestedRatio': f'1/{denominator}',
            'targetRatio': 1.0 / denominator, 'actualIndexRatio': actual / row['sourceIndices'] if actual and row['sourceIndices'] else None,
            'referencedVertexRatio': metric['referencedVertexCount'] / source['referencedVertexCount']
                if generated and source['referencedVertexCount'] else None,
            'generated': generated, 'targetReached': reached, 'quantitativeAccepted': accepted,
            'recommended': row['recommendedLevel'] == PROTECTED_FIRST + offset,
            'reasons': reasons, 'metrics': metric})
    return variants


# 호출 위치 · execute
# 입력 검사에서 identity in identities 조건이 성립하면 ValueError 예외를 발생시킨다.
def validate_report(report: dict, model: dict, package: Path) -> list[dict]:
    if (report['schema'] != 'lostark.static-lod-model-bake' or report['version'] != REPORT_VERSION or
            report['codecVersion'] != CODEC_VERSION or report['rangeCount'] != RANGE_COUNT):
        raise ValueError('Unknown native report schema')
    scale = report['preScale']
    if (isinstance(scale, bool) or not isinstance(scale, (int, float)) or not math.isfinite(scale) or
            Path(report['modelPath']).resolve() != Path(model['path']).resolve() or abs(scale - 0.01) > 1e-8):
        raise ValueError('Native report model/transform mismatch')
    if report['status'] != 'PASS' or report['sourceUnchanged'] is not True:
        raise ValueError(f'Baker did not validate source: {model["resourcePath"]}')
    if report['sourceSha256Before'].lower() != model['sha256'] or report['sourceSha256After'].lower() != model['sha256']:
        raise ValueError('Model changed after inventory')
    files = []
    identities = set()
    if not isinstance(report['rows'], list) or not report['rows']:
        raise ValueError('Empty native mesh report')
    for row in report['rows']:
        for key in ('meshIndex', 'vertexCount', 'sourceIndices', 'ordinaryRanges', 'recommendedLevel'):
            number(row[key], key, integer=True, maximum=0xffffffff)
        if type(row['attributeSensitive']) is not bool or not isinstance(row['reason'], str):
            raise ValueError('Invalid material policy/reason')
        identity = (row['meshIndex'], row['attributeSensitive'])
        if identity in identities:
            raise ValueError('Duplicate mesh/policy row')
        identities.add(identity)
        if row['status'] < 0 or row['ordinaryRanges'] > 5 or row['sourceIndices'] % 3:
            raise ValueError('Failed/invalid mesh row')
        for key in ('indexCounts', 'localErrors'):
            if not isinstance(row[key], list) or len(row[key]) != RANGE_COUNT:
                raise ValueError('Expected eleven LOD ranges')
            for value in row[key]:
                number(value, key, integer=key == 'indexCounts')
                if key == 'indexCounts' and (value % 3 or value > row['sourceIndices']):
                    raise ValueError('Invalid LOD index count')
        if len(row['previewMetrics']) != len(PROTECTED_DENOMINATORS):
            raise ValueError('Expected five protected variants')
        validate_metrics(row['sourceMetrics'], row['vertexCount'])
        candidates = []
        for offset, metric in enumerate(row['previewMetrics']):
            validate_metrics(metric, row['vertexCount'])
            slot = PROTECTED_FIRST + offset
            generated = bool(metric['flags'] & 1)
            # 보호 조건으로 축약되지 않은 결과도 측정 수치는 보존한다. 이때 실제 제출
            # range는 비어 있고 GENERATED가 없으므로 원본 fallback과 혼동하지 않는다.
            if ((generated and (metric['actualIndexCount'] != row['indexCounts'][slot] or
                    abs(metric['localError'] - row['localErrors'][slot]) > 1e-6)) or
                    (not generated and (row['indexCounts'][slot] or row['localErrors'][slot]))):
                raise ValueError('Protected metrics/range mismatch')
            if (metric['actualIndexCount'] > row['sourceIndices'] or
                    (generated and not metric['actualIndexCount']) or
                    (metric['flags'] & 2 and (not generated or metric['actualIndexCount'] > metric['targetIndexCount'])) or
                    (metric['flags'] & 4 and (not generated or metric['flags'] & 0x7700))):
                raise ValueError('Invalid protected variant flags')
            if metric['actualIndexCount'] and (row['sourceMetrics']['actualIndexCount'] != row['sourceIndices'] or
                              metric['activeUvMask'] != row['sourceMetrics']['activeUvMask']):
                raise ValueError('Protected metric baseline mismatch')
            if metric['flags'] & 4 and 0 < metric['actualIndexCount'] < row['sourceIndices']:
                candidates.append((metric['actualIndexCount'], metric['localError'], slot))
        expected_recommendation = min(candidates)[2] if candidates else 0
        if row['recommendedLevel'] != expected_recommendation:
            raise ValueError('Recommendation does not match native accepted candidates')
        relative = row['relativeFile']
        if not relative:
            if row['reason'] == 'bake-or-validation-failed':
                raise ValueError('Baker reported a failed mesh')
            continue
        if Path(relative).parts[0] != ('v6-attribute' if row['attributeSensitive'] else 'v6-opaque'):
            raise ValueError('Unexpected LOD policy directory')
        path = inside(package, relative)
        actual = digest(path)
        if actual != row['sha256'].lower():
            raise ValueError(f'Payload hash mismatch: {path}')
        files.append({'path': relative, 'sha256': actual, 'bytes': path.stat().st_size})
    meshes = {mesh for mesh, _ in identities}
    if meshes != set(range(len(meshes))) or any((mesh, policy) not in identities for mesh in meshes for policy in (False, True)):
        raise ValueError('Both policies are required for every contiguous mesh')
    return files


# 호출 위치 · 직접 실행 진입부
# 명령줄 인자 파서를 구성한다. --repository, --resources, --output 옵션을 등록한다.
def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repository', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--resources', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--baker', type=Path)
    parser.add_argument('--inventory-only', action='store_true')
    parser.add_argument('--install', action='store_true')
    parser.add_argument('--timeout-seconds', type=float, default=180.0)
    args = parser.parse_args()
    if not math.isfinite(args.timeout_seconds) or args.timeout_seconds <= 0:
        parser.error('--timeout-seconds must be finite and positive')
    with exclusive_lock(args.output.resolve(), '.bake.lock'):
        execute(args)


# 호출 위치 · execute
# 반환 사전에는 models, packages, packageBytes 항목이 들어간다.
def package_summary(models: list[dict], files: list[dict]) -> dict:
    rows = [row for model in models for row in model['rows']]
    variants = []
    for offset, denominator in enumerate(PROTECTED_DENOMINATORS):
        # 두 정책의 원본 수를 합산해 프레임 절감량처럼 쓰지 않도록 정책별로 분리한다.
        policies = {}
        for attribute in (False, True):
            selected = [row for row in rows if row['attributeSensitive'] == attribute]
            available = [row for row in selected if row['previewMetrics'][offset]['flags'] & 1]
            policies['attribute' if attribute else 'opaque'] = {
                'meshRows': len(selected), 'generatedRows': len(available),
                'targetReachedRows': sum(bool(row['previewMetrics'][offset]['flags'] & 2) for row in selected),
                'quantitativeAcceptedRows': sum(bool(row['previewMetrics'][offset]['flags'] & 4) for row in selected),
                'sourceIndicesForGeneratedRows': sum(row['sourceIndices'] for row in available),
                'actualIndicesForGeneratedRows': sum(row['previewMetrics'][offset]['actualIndexCount'] for row in available),
                'fallbackOriginalRows': len(selected) - len(available)}
        variants.append({'slot': PROTECTED_FIRST + offset, 'requestedRatio': f'1/{denominator}', 'policies': policies})
    return {'models': len(models), 'packages': len(files), 'packageBytes': sum(item['bytes'] for item in files),
        'policyRows': len(rows), 'legacyCoarsePolicyRows': sum(bool(row['indexCounts'][5]) for row in rows),
        'noFilePolicyRows': sum(not row['relativeFile'] for row in rows),
        'modelsWithProtectedVariants': sum(any(any(metric['flags'] & 1 for metric in row['previewMetrics'])
            for row in model['rows']) for model in models),
        'modelsWithQuantitativeRecommendation': sum(any(row['recommendedLevel'] for row in model['rows']) for model in models),
        'recommendedPolicyRows': sum(bool(row['recommendedLevel']) for row in rows), 'variants': variants}


# 호출 위치 · execute
def immutable_copy(source: Path, target: Path, expected: str) -> None:
    """각 payload는 검증한 임시 파일을 원자 교체한다. 설치 전체의 commit은 manifest다."""
    if target.is_file():
        if digest(target) != expected:
            raise RuntimeError(f'Existing immutable package differs: {target}')
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    temporary = target.with_name(target.name + f'.{os.getpid()}.tmp')
    try:
        shutil.copyfile(source, temporary)
        if digest(temporary) != expected:
            raise RuntimeError('Staged install hash mismatch')
        os.replace(temporary, target)
    finally:
        temporary.unlink(missing_ok=True)


# 호출 위치 · main
# receipt_path 경로에서 텍스트를 읽어 입력으로 사용한다.
def execute(args) -> None:
    root = args.repository.resolve()
    resources = (args.resources or root / 'Client/Bin/Resources').resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    data = inventory(root / 'Client/Bin/DataFiles/Map/LV_BER_BERNCASTLE.mapset', resources)
    atomic_json(output / 'inventory.json', data)
    print(json.dumps({key: data[key] for key in ('shards','assetIds','placementRowsInMapset','uniqueModels','modelBytes')}), flush=True)
    if args.inventory_only:
        return
    if not args.baker or not args.baker.is_file():
        raise ValueError('--baker must point to the current native baker executable')
    baker = args.baker.resolve()
    engine = baker.parent / 'Engine.dll'
    if not engine.is_file():
        raise ValueError('The matching Engine.dll must be beside the native baker')
    binary_hashes = {str(p): digest(p) for p in [baker, *sorted(baker.parent.glob('*.dll'))]}
    package = output / 'package'
    reports = output / 'models'
    package.mkdir(exist_ok=True)
    reports.mkdir(exist_ok=True)
    destination = inside(resources, 'Map/Derived/Bern/StaticLod')
    manifest_path = destination / 'manifest.json'
    previous_manifest = digest(manifest_path) if manifest_path.is_file() else None
    all_files: dict[str, dict] = {}
    models = []
    failures = []
    for index, model in enumerate(data['models']):
        key = hashlib.sha256(model['resourcePath'].encode('utf-8')).hexdigest()
        report_path = reports / (key + '.json')
        receipt_path = reports / (key + '.receipt.json')
        reuse = False
        try:
            if report_path.is_file() and receipt_path.is_file():
                try:
                    receipt = json.loads(receipt_path.read_text(encoding='utf-8'))
                    if (receipt.get('source') != model['sha256'] or receipt.get('binaries') != binary_hashes or
                            receipt.get('reportVersion') != REPORT_VERSION):
                        raise ValueError('Stale receipt')
                    report = json.loads(report_path.read_text(encoding='utf-8-sig'))
                    validate_report(report, model, package)
                    reuse = True
                except (OSError, ValueError, KeyError, TypeError):
                    pass
            if not reuse:
                run_native([str(baker), str(resources), model['path'], '0.01', str(package), str(report_path)], reports / (key + '.log'), args.timeout_seconds)
                report = json.loads(report_path.read_text(encoding='utf-8-sig'))
            files = validate_report(report, model, package)
        except (OSError, ValueError, RuntimeError, KeyError, TypeError) as error:
            failures.append({'resourcePath': model['resourcePath'], 'sourceSha256': model['sha256'],
                'report': str(report_path), 'error': str(error)})
            atomic_json(output / 'failures.json', {'status': 'FAIL', 'installed': False, 'failures': failures})
            if isinstance(error, NativeBoundError):
                raise
            continue
        atomic_json(receipt_path, {'source': model['sha256'], 'binaries': binary_hashes, 'reportVersion': REPORT_VERSION})
        for item in files:
            if item['path'] in all_files and all_files[item['path']] != item:
                raise ValueError('Content-addressed LOD collision')
            all_files[item['path']] = item
        rows = [{**row, 'variants': protected_variants(row),
                 'recommendationReason': 'fewest-indices-among-native-quantitative-accepted-variants; tie: local-error-then-less-aggressive-target'
                    if row['recommendedLevel'] else 'no-generated-reduced-candidate-passed-native-quantitative-gates',
                 'visualReviewStatus': 'NOT_REVIEWED'} for row in report['rows']]
        models.append({**model, 'rows': rows})
        if index % 20 == 0 or index + 1 == len(data['models']):
            print(json.dumps({'bakedModels': index + 1, 'totalModels': len(data['models']), 'packages': len(all_files)}), flush=True)
    if failures:
        raise RuntimeError(f'{len(failures)} model bake(s) failed; complete package not installed; see {output / "failures.json"}')
    atomic_json(output / 'failures.json', {'status': 'PASS', 'failures': []})
    for source in data['catalogInputs']:
        if digest(Path(source['path'])) != source['sha256']:
            raise RuntimeError('Catalog changed during bake; no install')
    for model in models:
        if digest(Path(model['path'])) != model['sha256']:
            raise RuntimeError('Source model changed during bake; no install')
    for path, expected in binary_hashes.items():
        if digest(Path(path)) != expected:
            raise RuntimeError('Baker binary changed during bake; no install')
    files = sorted(all_files.values(), key=lambda value: value['path'])
    manifest = {'schema':'lostark.bern-static-lod-package','version':2,'codecVersion':CODEC_VERSION,'algorithm':ALGORITHM,
        'format':'CStaticMeshLod v6, original vertex buffer shared, ordinary 0..4, legacy coarse 5, protected 1/2 1/3 1/4 1/6 1/8 at 6..10',
        'quality': {'visualReviewStatus':'NOT_REVIEWED', 'limitations':QUALITY_NOTE,
            'generation': {'method':'meshopt_simplifyWithAttributes', 'lockBorder':True, 'permissive':False, 'sloppy':False,
                'targetError':0.004, 'uvWeight':100.0, 'normalWeight':1.0, 'tangentBinormalWeight':0.5, 'colorWeight':16.0},
            'acceptance': 'Native baseline-relative geometric/UV degeneration and normal inversion triangle/area fractions must not worsen; active UV density ratio <= 2.0; source-relative UV orientation inversion or unknown orientation rejects recommendation. Target miss is recorded and may still be recommended.',
            'metricFlagBits': {'generated':1,'targetReached':2,'quantitativeAccepted':4,
                'uvOrientationInverted':[256,512,1024],'uvOrientationUnknown':[4096,8192,16384]}},
        'input':{key:value for key,value in data.items() if key != 'models'}, 'bakerBinaries':binary_hashes,
        'models':models,'files':files, 'summary':package_summary(models, files)}
    atomic_json(package / 'manifest.json', manifest)
    if args.install:
        with exclusive_lock(destination, '.install.lock'):
            current = digest(manifest_path) if manifest_path.is_file() else None
            if current != previous_manifest:
                raise RuntimeError('Installed manifest changed concurrently; no overwrite')
            if manifest_path.exists():
                immutable_copy(manifest_path, destination / 'manifests' / (previous_manifest + '.json'), previous_manifest)
                shutil.copyfile(manifest_path, output / 'manifest-before.json')
            for item in manifest['files']:
                target = inside(destination,item['path'])
                immutable_copy(inside(package,item['path']), target, item['sha256'])
            current = digest(manifest_path) if manifest_path.is_file() else None
            if current != previous_manifest:
                raise RuntimeError('Manifest changed during package copy; previous manifest preserved')
            atomic_json(manifest_path,manifest)
            atomic_json(output/'installation.json',{'status':'APPLIED_VERIFIED','destination':str(destination),
                'manifestSha256':digest(manifest_path),'previousManifestSha256':previous_manifest,'summary':manifest['summary'],
                'scope':'Additive v6 immutable payloads; old v5 payloads retained and previous manifest archived by SHA256. Manifest replaced last under exclusive install lock. Individual file install is atomic; already copied valid payloads can remain after a later failure. No source models, material or placement edits.'})
    print(json.dumps({'status':'PASS','installed':args.install,'summary':manifest['summary']}),flush=True)


if __name__ == '__main__':
    main()
