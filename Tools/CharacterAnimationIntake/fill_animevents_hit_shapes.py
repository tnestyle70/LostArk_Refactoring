# -*- coding: utf-8 -*-
"""usage:
  <blender-python> fill_animevents_hit_shapes.py <Asset> [<Asset> ...] [--check]
"""
import io, json, os, re, struct, sys

from build_hitshapes import read_clip_ticks, TICK_RATE

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
REF = os.path.join(REPO, 'Data', 'Animation', 'Reference')
AUTH = os.path.join(REPO, 'Data', 'Animation', 'Authored')


# 호출 위치 · to_ms
# 이진 형식 'f'에 맞춰 바이트에서 필드를 읽는다.
def f32(x):
    return struct.unpack('f', struct.pack('f', x))[0]


# 대표 호출 위치 · build_rows
# 전달받은 seconds 값을 f32 호출에 넘겨 하위 처리를 수행한다.
def to_ms(seconds):
    return int(f32(f32(f32(seconds) * f32(1000.0)) + f32(0.5)))


# 대표 호출 위치 · rewrite
# 전달받은 path 값을 io.open 호출에 넘겨 하위 처리를 수행한다.
def read_lines(path):
    with io.open(path, 'rb') as f:
        data = f.read()
    return data.decode('latin-1').split('\n')


# 대표 호출 위치 · load_notify
# 전달받은 text 값을 re.finditer 호출에 넘겨 하위 처리를 수행한다.
def parse_pairs(text):
    out = {}
    for m in re.finditer(r'(\w+)=("([^"]*)"|\S+)', text):
        out[m.group(1)] = m.group(3) if m.group(3) is not None else m.group(2)
    return out


# 호출 위치 · load_notify
# not os.path.exists(path) 조건에 해당하면 out를 즉시 반환한다.
def load_base_hits(asset):
    """Out-of-decade SkillEffect rows build_base_hit_rows.py proved are the skill's own."""
    out = {}
    path = os.path.join(REF, asset, asset + '.basehits')
    if not os.path.exists(path):
        return out
    for line in read_lines(path)[1:]:
        m = re.match(r'^(\d+) pk=(\d+)', line)
        if m:
            out.setdefault(int(m.group(1)), set()).add(int(m.group(2)))
    return out


# 호출 위치 · load_notify
# out[m.group(2), int(m.group(3))]에 shape 값을 기록한다.
def load_particle_hits(asset):
    """Trailing ParticleHit notifies build_base_hit_rows.py aligned with the tooltip's
    unjudged SkillEffect rows: (clip, start ms) -> that row's shape."""
    out = {}
    path = os.path.join(REF, asset, asset + '.basehits')
    if not os.path.exists(path):
        return out
    for line in read_lines(path)[1:]:
        m = re.match(r'^(\d+) particle="([^"]+)" t=(\d+) pk=\d+ (.*)$', line.rstrip('\r'))
        if m:
            shape = {k: int(v) for k, v in parse_pairs(m.group(4)).items()}
            shape.update(rep=1, repms=0)
            out[(m.group(2), int(m.group(3)))] = shape
    return out


# 호출 위치 · load_notify
# read_lines(path)[1:]에서 line를 순서대로 읽어 out.add 호출로 결과를 누적한다.
def load_pull_effects(asset):
    """SkillEffect PKs build_base_hit_rows.py marked PushType 1: the range pulls."""
    out = set()
    path = os.path.join(REF, asset, asset + '.basehits')
    if not os.path.exists(path):
        return out
    for line in read_lines(path)[1:]:
        m = re.match(r'^\d+ pull=(\d+)', line)
        if m:
            out.add(int(m.group(1)))
    return out


# 호출 위치 · load_notify
# out[int(p['pk']), int(p['t'])]에 (int(p['rep']), int(p['repms'])) 값을 기록한다.
def load_hit_repeats(asset):
    """Repeat count and interval of each source Effect notify, from build_hit_repeats.py."""
    out = {}
    path = os.path.join(REF, asset, asset + '.hitrepeats')
    if not os.path.exists(path):
        return out
    for line in read_lines(path)[1:]:
        p = parse_pairs(line)
        if 'pk' in p:
            out[(int(p['pk']), int(p['t']))] = (int(p['rep']), int(p['repms']))
    return out


# 호출 위치 · build_rows
# clips, order 값을 이 순서의 튜플로 돌려준다.
def load_notify(asset, clipmap):
    base_hits = load_base_hits(asset)
    particle_hits = load_particle_hits(asset)
    pull_effects = load_pull_effects(asset)
    repeats = load_hit_repeats(asset)
    clips = {}
    order = []
    cur = None
    for line in read_lines(os.path.join(REF, asset, asset + '.animnotify'))[1:]:
        m = re.match(r'^"([^"]+)"', line)
        if m:
            cur = m.group(1)
            clips.setdefault(cur, [])
            order.append(cur)
            continue
        if cur is None or not line.startswith('  n '):
            continue
        p = parse_pairs(line[4:])
        if p.get('kind') != 'HIT':
            continue
        own = {k: int(p[k]) for k in SHAPE_KEYS if k in p}
        if p.get('src') == 'ParticleHit' and (cur, to_ms(float(p['t']))) in particle_hits:
            own = dict(particle_hits[(cur, to_ms(float(p['t'])))])
        if p.get('asset', '').isdigit() and int(p['asset']) in pull_effects and own.get('pushr', 0) > 0:
            own['pushr'] = -own['pushr']
        if p.get('asset', '').isdigit() and own.get('area', 0) > 0:
            start = to_ms(float(p['t']))
            repeat = next((repeats[(int(p['asset']), start + d)] for d in (0, -1, 1)
                           if (int(p['asset']), start + d) in repeats), None)
            if repeat:
                own['rep'], own['repms'] = repeat
        clips[cur].append((float(p['t']), float(p['d']), p.get('label', ''),
                           p.get('src', ''), p.get('asset', ''), own))
    # A CEFActionNotify_Effect row carries the SkillEffect PK the clip applies:
    # that is the judgement. ParticleHit marks the visual impact and runs a few
    # tens of ms earlier, so keeping both would stamp every hit twice and split
    # the skill's damage rate across the doubled sub-hits.
    for clip, rows in clips.items():
        effect = [r for r in rows if r[3] == 'Effect']
        if not effect:
            continue
        # A clip carries a judgement for the base skill and one for every
        # tripod that reuses it; only the base variant is the product hit.
        owner = clipmap.get(clip, 0)
        owned = base_hits.get(owner, set())
        base = [r for r in effect
                if r[4].isdigit() and int(r[4]) // 10 == owner]
        # A skill with more than ten effect rows spills into the next PK decade
        # (34610 -> 346110..346112). Such a row is the skill's own hit when
        # build_base_hit_rows.py matched it to the tooltip and no decade row
        # already judges that moment (a tripod replaces a hit, it does not stack).
        if base:
            base += [r for r in effect
                     if r[4].isdigit() and int(r[4]) in owned and
                     all(abs(r[0] - b[0]) >= SAME_MOMENT_SECONDS for b in base)]
        # A trailing ParticleHit the tooltip alignment shaped is a judgement of
        # its own, not the visual echo of one of these Effect rows.
        clips[clip] = sorted((base or effect) + [r for r in rows if r[3] == 'ParticleHit' and
                                                 (clip, to_ms(r[0])) in particle_hits],
                             key=lambda r: r[0])
    clips = {k: [r[:3] + (r[5],) for r in v] for k, v in clips.items()}
    return clips, order


# 호출 위치 · build_rows
# 에셋의 clipmap에서 따옴표로 감싼 클립 이름과 대응 스킬 번호를 읽어 사전을 만든다. skill 항목이 없으면 0을 기록한다.
def load_clipmap(asset):
    out = {}
    for line in read_lines(os.path.join(REF, asset, asset + '.clipmap'))[1:]:
        m = re.match(r'^"([^"]+)"(.*)$', line)
        if m:
            out[m.group(1)] = int(parse_pairs(m.group(2)).get('skill', '0'))
    return out


# 호출 위치 · build_rows
# 입력 순회 중 not m 조건의 항목은 건너뛴다.
def load_clipseq(asset):
    chains = []
    for line in read_lines(os.path.join(REF, asset, asset + '.clipseq'))[1:]:
        m = re.match(r'^(\d+) "[^"]*"(.*)$', line)
        if not m:
            continue
        clips = [c for c in parse_pairs(m.group(2)).get('clips', '').split(',') if c]
        if clips:
            chains.append(clips)
    return chains


SAME_MOMENT_SECONDS = 0.034

SHAPE_KEYS = ('rep', 'repms', 'fz', 'fzin', 'fzout', 'push', 'pushr',
              'area', 'ar', 'aa', 'ah', 'ax', 'arem', 'maxt')


# 대표 호출 위치 · build_rows
# s['rep']에 1 값을 기록한다.
def zero_shape():
    s = {k: 0 for k in SHAPE_KEYS}
    s['rep'] = 1
    return s


# 호출 위치 · build_rows
# row['detail']에 True 값을 기록한다.
def load_skilltiming(asset):
    rows = []
    for line in read_lines(os.path.join(REF, asset, asset + '.skilltiming'))[1:]:
        m = re.match(r'^(\d+) "[^"]*"(.*)$', line)
        if m:
            p = parse_pairs(m.group(2))
            hits = []
            for span in p.get('hits', '').split(','):
                if '-' in span:
                    hits.append(zero_shape())
            rows.append({'id': int(m.group(1)), 'base': int(p.get('base', '0')),
                         'hits': hits, 'detail': False})
            continue
        m = re.match(r'^  (hit|shape) (.*)$', line)
        if m and rows:
            row = rows[-1]
            if not row['detail']:
                row['detail'] = True
                row['hits'] = []
            p = parse_pairs(m.group(2))
            s = zero_shape()
            for k in SHAPE_KEYS:
                if k in p:
                    s[k] = int(p[k])
            if s['rep'] < 1:
                s['rep'] = 1
            s['timed'] = int(p.get('timed', '0'))
            s['t'] = int(p.get('t', '0'))
            s['g'] = int(p.get('g', '0'))
            s['w'] = int(p.get('w', '0'))
            s['key'] = int(p.get('key', '0'))
            row['hits'].append(s)
    return rows


# 대표 호출 위치 · build_rows
# 입력 순회 중 not row['hits'] 조건의 항목은 건너뛴다.
def find_reference_row(rows, skill_id):
    variant = None
    for row in rows:
        if not row['hits']:
            continue
        if row['id'] == skill_id:
            return row
        if variant is None and row['base'] == skill_id:
            variant = row
    return variant


# 호출 위치 · preceding_chain_hits
# hits에서 h를 순서대로 읽어 seen.append 호출로 결과를 누적한다.
def distinct_hits(hits):
    seen = []
    n = 0
    for h in hits:
        if h in seen:
            continue
        seen.append(h)
        n += 1
    return n


# 호출 위치 · build_rows
# c == clip 조건에 해당하면 count를 즉시 반환한다.
def preceding_chain_hits(chains, notify, clip):
    for chain in chains:
        count = 0
        for c in chain:
            if c == clip:
                return count
            count += distinct_hits(notify.get(c, []))
    return 0


# 대표 호출 위치 · build_rows
# s 입력에서 rep, repms, fz 필드를 읽어 처리한다.
def hit_row(clip, start, end, s):
    return ('"%s" HIT startms=%d endms=%d rep=%d repms=%d fz=%d fzin=%d fzout=%d '
            'push=%d pushr=%d area=%d ar=%d aa=%d ah=%d ax=%d arem=%d maxt=%d src=orig'
            % (clip, start, end, s['rep'], s['repms'], s['fz'], s['fzin'], s['fzout'],
               s['push'], s['pushr'], s['area'], s['ar'], s['aa'], s['ah'], s['ax'],
               s['arem'], s['maxt']))


# 호출 위치 · synthesize_timed_rows
# 이 단계에서 json.load에 전달하고 그 결과를 반환한다.
def load_json(*parts):
    return json.load(io.open(os.path.join(REPO, *parts), encoding='utf-8'))


CASTER_HIT_KEYS = (1, 2)
SHAPE_IDENTITY = ('area', 'ar', 'aa', 'ah', 'ax', 'arem', 'rep', 'repms', 'push', 'pushr')


# 호출 위치 · load_projectile_shapes
# 타격 모양의 식별 필드를 정해진 순서의 정수 튜플로 만든다. 누락 필드는 0, 반복 횟수는 최소 1로 맞춘다.
def shape_identity(h):
    return tuple(max(1, int(h.get(k, 0))) if k == 'rep' else int(h.get(k, 0)) for k in SHAPE_IDENTITY)


# 호출 위치 · synthesize_timed_rows
# base_seq[skill]에 min(base_seq.get(skill, seq), seq) 값을 기록한다.
def load_projectile_shapes(asset):
    """Shapes a spawned object (missile, fixed area...) applies itself, per skill,
    from the reference .projectiles; the caster must not stamp those again."""
    out = {}
    path = os.path.join(REF, asset, asset + '.projectiles')
    if not os.path.exists(path):
        return out
    # only the tripod-free chain (lowest clipseq group) spawns for the product
    base_seq = {}
    for line in read_lines(os.path.join(REF, asset, asset + '.clipseq'))[1:]:
        m = re.match(r'^(\d+) "[^"]*" seq=(\d+)', line)
        if m:
            skill, seq = int(m.group(1)), int(m.group(2))
            base_seq[skill] = min(base_seq.get(skill, seq), seq)
    skill = None
    for line in read_lines(path)[1:]:
        m = re.match(r'^(\d+) "[^"]*" pk=\d+ kind=\w+ seq=(-?\d+)', line)
        if m:
            skill = int(m.group(1))
            if int(m.group(2)) != base_seq.get(skill, int(m.group(2))):
                skill = None
            continue
        m = re.match(r'^  e (.*)$', line.rstrip('\r'))
        if m and skill is not None:
            p = parse_pairs(m.group(1))
            if int(p.get('area', '0')) > 0 and int(p.get('dmg', '0')) > 0:
                out.setdefault(skill, set()).add(shape_identity(p))
    return out


# 호출 위치 · synthesize_timed_rows
# row 입력에서 hits 필드를 읽어 처리한다.
def reference_shapes(row, projectile_shapes):
    """Every caster-keyed shape the skill applies at that one moment. The source
    stacks boxes of different reach on a single hit time - a lunge carries both a
    short box around the caster and a long one along the travel - so returning
    only the first shape drops the reach that covers the movement."""
    hits = [h for h in row['hits'] if h['area'] > 0 and h['key'] in CASTER_HIT_KEYS and
            shape_identity(h) not in projectile_shapes]
    if not hits:
        return [], 'no caster-keyed shaped skilltiming row' + (
            ' (projectile applies the shape)' if projectile_shapes else '')
    timed = [h for h in hits if h['timed']]
    if len(set(h['t'] for h in timed)) > 1:
        return [], 'timed rows form a %d-step timeline' % len(set(h['t'] for h in timed))
    pool = timed or hits
    base = [h for h in pool if h['g'] == 0]
    return list(base or pool), None


# 호출 위치 · synthesize_timed_rows
# 입력 검사에서 name not in clip_ticks 조건이 성립하면 SystemExit 예외를 발생시킨다.
def locate_clip(entries, clip_ticks, time_ms, label):
    elapsed = 0.0
    last = None
    for entry in entries:
        name = entry if isinstance(entry, str) else entry['clip']
        play_ms = 0 if isinstance(entry, str) else int(entry.get('playMs', 0))
        rate = 1.0 if isinstance(entry, str) else float(entry.get('playRate', 1.0))
        if name not in clip_ticks:
            raise SystemExit('%s: clip %s is not in the body model' % (label, name))
        source_ms = clip_ticks[name] / TICK_RATE * 1000.0
        if play_ms:
            source_ms = min(source_ms, float(play_ms))
        duration = source_ms / rate
        if elapsed <= time_ms < elapsed + duration:
            return name, int(round((time_ms - elapsed) * rate))
        last = (name, int(round(source_ms)))
        elapsed += duration
    print('%s: hitTimeMs %d is past the %d ms chain, clamped to the end of %s' % (
        label, time_ms, int(round(elapsed)), last[0]))
    return last


# 호출 위치 · build_rows
# generated, stamped 값을 이 순서의 튜플로 돌려준다.
def synthesize_timed_rows(asset, notify, timing):
    catalog = load_json('Data', 'Actors', 'CharacterCatalog.json')
    entry = next(c for c in catalog['characters'] if c['assetId'] == asset)
    clip_ticks = read_clip_ticks(os.path.join(REPO, 'Client', 'Bin', 'Resources', *entry['bodyModel'].split('/')))
    bindings = load_json('Data', 'Animation', 'Authored', asset, asset + '.skillbindings.json')
    balance = load_json('Data', 'Balance', 'PlayerSkills.json')
    skills = {int(s['skillId']): s for s in balance['skills'] if s['characterClass'] == bindings['characterClass']}
    projectile_shapes = load_projectile_shapes(asset)
    generated = {}
    stamped = 0
    for binding in sorted(bindings['bindings'], key=lambda b: int(b['skillId'])):
        skill_id = int(binding['skillId'])
        skill = skills.get(skill_id)
        if skill is None or not skill.get('serverDamageProfileId'):
            continue
        entries = binding['clips']
        stages = [list(e) for e in entries] if entries and isinstance(entries[0], list) else [list(entries)]
        names = [e if isinstance(e, str) else e['clip'] for stage in stages for e in stage]
        if any(notify.get(n) for n in names):
            continue
        ref = find_reference_row(timing, skill_id)
        shapes, reason = (reference_shapes(ref, projectile_shapes.get(skill_id, set()))
                          if ref else ([], 'no skilltiming row'))
        if not shapes:
            print('%s %d: no HIT notify, left as range circle: %s' % (asset, skill_id, reason))
            continue
        if skill['skillKind'] in ('COMBO', 'HOLD', 'COUNTER'):
            targets = [(stages[i], int(st['hitTimeMs']), '%s %d stage %d' % (asset, skill_id, i))
                       for i, st in enumerate(skill.get('comboStages') or []) if i < len(stages) and int(st['hitTimeMs']) > 0]
        else:
            targets = [(stages[0], int(skill['hitTimeMs']), '%s %d' % (asset, skill_id))]
        for group, hit_ms, label in targets:
            clip, start = locate_clip(group, clip_ticks, hit_ms, label)
            rows = generated.setdefault(clip, [])
            for shape in shapes:
                row = hit_row(clip, start, start + shape['w'], shape)
                if row not in rows:
                    rows.append(row)
                    stamped += 1
    return generated, stamped


# 호출 위치 · main
# generated, shaped, stamped 값을 이 순서의 튜플로 돌려준다.
def build_rows(asset):
    clipmap = load_clipmap(asset)
    notify, order = load_notify(asset, clipmap)
    chains = load_clipseq(asset)
    timing = load_skilltiming(asset)
    generated = {}
    shaped = 0
    for clip in order:
        rows = notify.get(clip, [])
        if not rows:
            continue
        ref = find_reference_row(timing, clipmap.get(clip, 0)) if clip in clipmap else None
        ordinal = preceding_chain_hits(chains, notify, clip) if ref else 0
        added = []
        out = []
        for t, d, label, own in rows:
            start = to_ms(t)
            end = start + to_ms(d)
            key = (start, end, label)
            if key in added:
                continue
            added.append(key)
            s = zero_shape()
            if own.get('area', 0) > 0:
                # The notify names its own effect row, so no positional guess.
                s = zero_shape()
                s.update({k: v for k, v in own.items() if k in s})
                # MultiHitCount 0 means the hit fires once, not never; the
                # Client wire and the Server schedule both count ticks.
                s['rep'] = max(1, s['rep'])
                shaped += 1
            elif ref:
                src = ref['hits'][min(ordinal, len(ref['hits']) - 1)]
                ordinal += 1
                if src['area'] > 0:
                    s = dict(src)
                    shaped += 1
            out.append(hit_row(clip, start, end, s))
        generated[clip] = out
    synthesized, stamped = synthesize_timed_rows(asset, notify, timing)
    for clip, rows in synthesized.items():
        generated.setdefault(clip, []).extend(rows)
    return generated, shaped, stamped


# 호출 위치 · main
# 입력 검사에서 not m 조건이 성립하면 SystemExit 예외를 발생시킨다.
def rewrite(asset, generated, check):
    path = os.path.join(AUTH, asset, asset + '.animevents')
    lines = read_lines(path)
    eol = '\r\n' if lines[0].endswith('\r') else '\n'
    lines = [l.rstrip('\r') for l in lines]
    if lines and lines[-1] == '':
        lines.pop()
    header = lines[0]
    m = re.match(r'^(LOSTARK_ANIM_EVENTS \d+ "[^"]+" )(\d+)$', header)
    if not m:
        raise SystemExit('%s: unexpected header %r' % (asset, header))
    body = lines[1:]
    orig_pat = re.compile(r'^"([^"]+)" HIT .* src=orig$')
    first_index = {}
    kept = []
    for i, line in enumerate(body):
        mm = orig_pat.match(line)
        if mm and mm.group(1) in generated:
            first_index.setdefault(mm.group(1), len(kept))
            kept.append(None)
        elif mm:
            # every src=orig HIT row comes from this script or the tool's import
            # of the same notifies; a clip that no longer generates any is stale
            continue
        else:
            kept.append(line)
    out = []
    emitted = set()
    for i, line in enumerate(kept):
        if line is None:
            for clip, idx in first_index.items():
                if idx == i and clip not in emitted:
                    out.extend(generated[clip])
                    emitted.add(clip)
            continue
        out.append(line)
    for clip in generated:
        if clip not in emitted:
            out.extend(generated[clip])
            emitted.add(clip)
    new_header = '%s%d' % (m.group(1), len(out))
    text = eol.join([new_header] + out) + eol
    old_text = eol.join([header] + body) + eol
    changed = text != old_text
    print('%s: rows %s -> %d, HIT rows %d, %s' % (
        asset, m.group(2), len(out), sum(len(v) for v in generated.values()),
        'changed' if changed else 'unchanged'))
    if changed and not check:
        with io.open(path, 'wb') as f:
            f.write(text.encode('latin-1'))
    return changed


# 호출 위치 · 직접 실행 진입부
# 입력 검사에서 not assets 조건이 성립하면 SystemExit 예외를 발생시킨다.
def main(argv):
    check = '--check' in argv
    assets = [a for a in argv if not a.startswith('--')]
    if not assets:
        raise SystemExit(__doc__)
    for asset in assets:
        generated, shaped, stamped = build_rows(asset)
        print('%s: %d clips with HIT rows, %d notify rows shaped from skilltiming, %d rows stamped at hitTimeMs' % (
            asset, len(generated), shaped, stamped))
        rewrite(asset, generated, check)


if __name__ == '__main__':
    main(sys.argv[1:])
