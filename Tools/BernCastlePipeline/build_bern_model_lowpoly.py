"""베른 전체 모델을 제품 생성기로 축약하고 모델별 정책으로 설치한다.

이 스크립트는 목록·해시·결과 집계만 담당한다. 형상 축약, 바이너리 저장과
정책 CAS는 BernModelLowPolyBake가 실제 Engine/Client 구현을 호출한다.
"""
from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path
import subprocess
import time

from build_bern_static_lod import atomic_json, digest, exclusive_lock, inventory


# 호출 위치 · main
def check_producer(tool: Path) -> dict:
    """다른 소스/DLL을 섞은 실행을 막고 재현 가능한 producer를 기록한다."""
    receipt_path = tool.with_name('tool-build.json')
    receipt = json.loads(receipt_path.read_text(encoding='utf-8-sig'))
    if receipt['schema'] != 'lostark.bern-model-lowpoly-tool-build.v1':
        raise ValueError('Unexpected native tool receipt')
    if digest(tool).lower() != receipt['executableSha256'].lower():
        raise ValueError('Native executable changed since compilation')
    for name, expected in receipt['inputs'].items():
        if digest(Path(name)).lower() != expected.lower():
            raise ValueError(f'Producer input changed; rebuild the helper: {name}')
    for dependency in receipt['dependencies']:
        if digest(tool.parent / dependency['file']).lower() != dependency['sha256'].lower():
            raise ValueError(f'Native dependency changed: {dependency["file"]}')
    return {'path': str(tool), 'receipt': str(receipt_path),
            'receiptSha256': digest(receipt_path), 'executableSha256': digest(tool)}


# 호출 위치 · main
# snapshot['catalogInputs'] + snapshot['models']에서 row를 순서대로 읽어 failures.append 호출로 결과를 누적한다.
def verify_inputs(snapshot: dict) -> list[str]:
    failures = []
    for row in snapshot['catalogInputs'] + snapshot['models']:
        path = Path(row['path'])
        if not path.is_file() or digest(path) != row['sha256']:
            failures.append(str(path))
    return failures


# 호출 위치 · 직접 실행 진입부
# line에 들어 있는 JSON 텍스트나 바이트를 해석한다.
def main() -> int:
    root = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--resources', type=Path, default=root / 'Client/Bin/Resources')
    parser.add_argument('--mapset', type=Path, default=root / 'Client/Bin/DataFiles/Map/LV_BER_BERNCASTLE.mapset')
    parser.add_argument('--tool', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--install', action='store_true')
    parser.add_argument('--ratio', type=float, default=0.125)
    parser.add_argument('--error', type=float, default=0.02)
    parser.add_argument('--distance', type=float, default=50.0)
    args = parser.parse_args()
    resources, mapset, tool, output = (value.resolve() for value in
                                     (args.resources, args.mapset, args.tool, args.output))
    if output == resources or output.is_relative_to(resources):
        raise ValueError('Reports must be outside Resources')
    if not 0 < args.ratio < 1 or not 0 <= args.error <= 1 or not 1 <= args.distance <= 1000:
        raise ValueError('Invalid ratio, error or distance')
    # 이전 결과를 덮어쓰지 않아 실패/중단 시에도 설치 내역을 조사할 수 있다.
    if output.exists() and any(output.iterdir()):
        raise ValueError('Use a new, empty output directory')
    output.mkdir(parents=True, exist_ok=True)
    with exclusive_lock(output, 'run.lock'):
        producer = check_producer(tool)
        snapshot = inventory(mapset, resources)
        snapshot['existingPolicies'] = []
        for model in snapshot['models']:
            policy = Path(model['path'] + '.lowpoly.json')
            if policy.exists():
                snapshot['existingPolicies'].append({'path': str(policy), 'sha256': digest(policy)})
        atomic_json(output / 'inventory.json', snapshot)
        input_path, rows_path = output / 'input.jsonl', output / 'models.jsonl'
        with input_path.open('w', encoding='utf-8', newline='\n') as stream:
            for model in snapshot['models']:
                stream.write(json.dumps({'source': model['resourcePath'],
                    'expectedSourceSha256': model['sha256']}, ensure_ascii=False) + '\n')
        command = [str(tool), '--resources', str(resources), '--input', str(input_path),
                   '--report', str(rows_path), '--ratio', str(args.ratio),
                   '--error', str(args.error), '--distance', str(args.distance)]
        if args.install:
            command.append('--install')
        started = time.monotonic()
        print(f'{snapshot["uniqueModels"]} models; install={args.install}; {rows_path}', flush=True)
        # 자식은 모델마다 결과를 flush한다. 실패 행이 있어도 나머지 모델을 끝까지 처리한다.
        with (output / 'native.log').open('wb') as log:
            result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT,
                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0), check=False)
        rows = [json.loads(line) for line in rows_path.read_text(encoding='utf-8').splitlines()]
        counts = Counter(row['status'] for row in rows)
        measured = [row for row in rows if row['success'] and not row['existingPolicyPreserved']]
        mesh_rows = [mesh for row in measured for mesh in row['meshes']]
        quality_counts = Counter(mesh['status'].split(':')[1]
            if mesh['status'].startswith('quality-v1:') else 'unverified' for mesh in mesh_rows)
        fallback_reasons = Counter(mesh['status'].split(':', 2)[2] for mesh in mesh_rows
            if mesh['status'].startswith('quality-v1:source-fallback:'))
        # 미참조 VB만 compact한 fallback을 triangle 감축으로 집계하지 않는다.
        quality_failures = [row['source'] for row in measured
            if not row.get('qualityGuardRechecked', False) or any(
                not mesh['status'].startswith('quality-v1:') or
                (mesh['status'].startswith('quality-v1:source-fallback:') and
                 mesh['sourceIndexCount'] != mesh['indexCount']) for mesh in row['meshes'])]
        totals = {key: sum(row[key] for row in measured) for key in
                  ('sourceVertexCount', 'vertexCount', 'sourceIndexCount', 'indexCount')}
        for kind in ('Vertex', 'Index'):
            original = totals[f'source{kind}Count']
            totals[f'{kind.lower()}ReductionPercent'] = (
                100 * (1 - totals[f'{kind.lower()}Count'] / original) if original else 0)
        unchanged_failures = verify_inputs(snapshot)
        preserved_failures = [row['path'] for row in snapshot['existingPolicies']
            if not Path(row['path']).is_file() or digest(Path(row['path'])) != row['sha256']]
        installed_failures = []
        candidate_bytes = 0
        # Store의 Read 검증 뒤 실제 디스크에 남은 동일 immutable 파일과 JSON을 다시 확인한다.
        for row in rows:
            if not row['installed']:
                continue
            candidate, source = Path(row['candidate']), Path(row['source'])
            try:
                policy = json.loads(Path(str(source) + '.lowpoly.json').read_text(encoding='utf-8-sig'))
                if (candidate.suffix.lower() != '.lowpolybin' or
                    digest(candidate) != row['outputSha256'] or
                    policy['lowPolySha256'] != row['outputSha256'] or
                    policy['sourceSha256'] != row['sourceSha256'] or
                    not row['policyReadVerified']):
                    raise ValueError('Installed file/policy hash mismatch')
                candidate_bytes += candidate.stat().st_size
            except (OSError, ValueError, KeyError) as error:
                installed_failures.append({'source': str(source), 'error': str(error)})
        success = (result.returncode == 0 and len(rows) == snapshot['uniqueModels'] and
                   not unchanged_failures and not preserved_failures and not installed_failures and
                   not quality_failures and
                   all(row['success'] for row in rows))
        summary = {
            'schema': 'lostark.bern-model-lowpoly-batch.v1', 'success': success,
            'installRequested': args.install, 'nativeExitCode': result.returncode,
            'elapsedSeconds': time.monotonic() - started, 'producer': producer,
            'scope': 'All unique source models referenced by the installed Bern mapset catalogs.',
            'uniqueModels': snapshot['uniqueModels'], 'reportedModels': len(rows),
            'assetIds': snapshot['assetIds'], 'placementRowsInMapset': snapshot['placementRowsInMapset'],
            'statusCounts': dict(counts), 'measuredModelCount': len(measured), 'totals': totals,
            'qualityGuardRecheckedModelCount': sum(row.get('qualityGuardRechecked', False) for row in measured),
            'meshQualityStatusCounts': dict(quality_counts), 'meshFallbackReasons': dict(fallback_reasons),
            'triangleReducedMeshCount': sum(mesh['indexCount'] < mesh['sourceIndexCount'] for mesh in mesh_rows),
            'qualityReportFailures': quality_failures,
            'targetRatio': args.ratio, 'maxRelativeError': args.error, 'distanceMeters': args.distance,
            'targetReachedModels': sum(row['targetReached'] for row in measured),
            'candidateBytes': candidate_bytes, 'originalsAndCatalogsUnchanged': not unchanged_failures,
            'changedInputFiles': unchanged_failures, 'changedExistingPolicies': preserved_failures,
            'installedVerificationFailures': installed_failures,
            'gpuDeviceCreated': False, 'runtimeFrameMeasured': False,
            'note': 'Geometry totals count each source model once, not per-frame visible draw work. '
                    'Distance selection retains original geometry nearby. No FPS/16ms guarantee or visual approval.'}
        atomic_json(output / 'summary.json', summary)
        print(json.dumps(summary, ensure_ascii=False, indent=2, allow_nan=False), flush=True)
        return 0 if success else 1


if __name__ == '__main__':
    raise SystemExit(main())
