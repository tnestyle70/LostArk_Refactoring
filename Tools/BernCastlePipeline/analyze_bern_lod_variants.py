"""검증된 Bern LOD v6 manifest에서 정량 위험/대표 모델의 실제 재질 이미지 검수 목록을 만든다.

manifest는 원본 정점에 대한 CPU 측정 결과다. 이 도구는 이미지를 만들거나 품질 합격,
전체 화면 FPS 개선을 추정하지 않는다. 목록은 실제 renderer 비교 촬영의 입력 후보다.
"""
from __future__ import annotations

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path

from build_bern_static_lod import CODEC_VERSION, QUALITY_NOTE, atomic_json, number


# 호출 위치 · main (limit에 args.risk_samples 전달)
# 반환 사전에는 schema, version, qualityNote 항목이 들어간다.
def analyze(manifest: dict, limit: int) -> dict:
    if (manifest.get('schema') != 'lostark.bern-static-lod-package' or manifest.get('version') != 2 or
            manifest.get('codecVersion') != CODEC_VERSION):
        raise ValueError('Expected a complete v6 Bern package manifest')
    models = []
    for model in manifest['models']:
        rejected = missed = generated = 0
        density = error = uv_area_increase = normal_area_increase = 0.0
        recommendations = Counter()
        for row in model['rows']:
            recommendations[str(row['recommendedLevel'])] += 1
            source = row['sourceMetrics']
            for variant in row['variants']:
                if not variant['generated']:
                    continue
                generated += 1
                rejected += not variant['quantitativeAccepted']
                missed += not variant['targetReached']
                metric = variant['metrics']
                error = max(error, number(metric['localError'], 'localError'))
                normal_area_increase = max(normal_area_increase,
                    metric['normalFlippedAreaFraction'] - source['normalFlippedAreaFraction'])
                for channel in range(3):
                    if source['activeUvMask'] & (1 << channel):
                        density = max(density, number(metric['maximumUvDensityRatio'][channel], 'density'))
                        uv_area_increase = max(uv_area_increase,
                            metric['uvDegenerateAreaFractions'][channel] - source['uvDegenerateAreaFractions'][channel])
        models.append({'resourcePath':model['resourcePath'], 'sourceSha256':model['sha256'],
            'assetIds':[asset['assetId'] for asset in model['assets']],
            'generatedPolicyVariants':generated, 'rejectedPolicyVariants':rejected,
            'targetMissedPolicyVariants':missed, 'maximumUvDensityRatio':density,
            'maximumUvDegenerateAreaFractionIncrease':uv_area_increase,
            'maximumNormalFlippedAreaFractionIncrease':normal_area_increase,
            'maximumLocalError':error, 'recommendedPolicySlots':dict(recommendations),
            'visualReviewStatus':'NOT_REVIEWED'})
    ranked = sorted((model for model in models if model['generatedPolicyVariants']), key=lambda model:(
        -model['maximumUvDegenerateAreaFractionIncrease'], -model['maximumNormalFlippedAreaFractionIncrease'],
        -model['maximumUvDensityRatio'], -model['rejectedPolicyVariants'],
        -model['maximumLocalError'], model['resourcePath']))
    selected = {}
    for model in ranked[:limit]:
        selected[model['resourcePath']] = {**model, 'selectionReasons':['highest-quantitative-risk']}
    for family in ('House16', 'House07', 'CastlePillar06', 'CastlePillar07', 'CastleWall', 'CastleStructure'):
        matches = [model for model in models if family.casefold() in
            ''.join(character for character in model['resourcePath'].casefold() if character.isalnum())]
        if not matches:
            continue
        model = sorted(matches, key=lambda value:value['resourcePath'])[0]
        selected.setdefault(model['resourcePath'], {**model, 'selectionReasons':[]})['selectionReasons'].append('representative:' + family)
    return {'schema':'lostark.bern-lod-quantitative-review', 'version':1, 'qualityNote':QUALITY_NOTE,
        'rankingMethod':'Descending UV-degenerate area increase, normal-flipped area increase, active-UV density ratio, rejected count, local error; local error is not a screen-space bound.',
        'modelCount':len(models), 'generatedModelCount':len(ranked),
        'sampleCount':len(selected), 'samples':list(selected.values()),
        'captureContract':{'viewport':[1920,1080], 'slots':[0,6,7,8,9,10,5],
            'modes':['ORIGINAL','HALF','THIRD','QUARTER','SIXTH','EIGHTH','LEGACY_EIGHTH','RECOMMENDED'],
            'recommendedSlotIsPerMeshAndPolicy':True,
            'sameCameraAndProjectionPerModel':True, 'sameOriginalMaterialBindings':True,
            'sourceHashMustMatch':True, 'countUnavailableOrExcludedAsOriginalFallback':True,
            'requiredEvidence':['final renderer RGB PNG per slot','same camera/projection/world matrices',
                'actual selected per-mesh slot','original material/texture binding identity','numeric frame provenance'],
            'notProvidedByThisReport':['rendered images','visual acceptance','actual game FPS']},
        'models':models}


# 호출 위치 · 직접 실행 진입부
# args.manifest 경로에서 바이트를 읽어 입력으로 사용한다.
def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--manifest', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--risk-samples', type=int, default=12)
    args = parser.parse_args()
    if args.risk_samples < 1 or args.risk_samples > 64:
        parser.error('--risk-samples must be in 1..64')
    raw = args.manifest.read_bytes()
    report = analyze(json.loads(raw.decode('utf-8-sig')), args.risk_samples)
    report['manifestPath'] = str(args.manifest.resolve())
    report['manifestSha256'] = hashlib.sha256(raw).hexdigest()
    atomic_json(args.output, report)
    print(json.dumps({key:report[key] for key in ('modelCount','generatedModelCount','sampleCount','manifestSha256')}))


if __name__ == '__main__':
    main()
