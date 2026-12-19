"""경로는 첫 분할 때만 정한다. 번역, 입력 키, 목록 순서가 바뀌어도 저장된 경로를 유지한다."""
from __future__ import annotations

import re
from pathlib import Path


def label(value):
    name = re.sub(r'[^\w.-]+', '_', str(value), flags=re.UNICODE).strip('_.')
    if not name or name.upper() in {'CON', 'PRN', 'AUX', 'NUL'}:
        raise ValueError(f'파일 이름을 만들 수 없음 {value!r}')
    return name


def title(value):
    return ''.join(part.title() for part in label(value).split('_'))


def actor_folder(row):
    key = row['archetypeId']
    if key.startswith('BOSS_KOUKUSAYDON_'):
        return 'Actors/Bosses/KoukuSaydon/' + title(key.removeprefix('BOSS_KOUKUSAYDON_'))
    if key.startswith('BOSS_'):
        return 'Actors/Bosses/Valtan/' + title(key[5:])
    if key.startswith('NPC_'):
        return 'Residents/' + title(key[4:])
    return 'Monsters/' + title(key.removeprefix('MONSTER_'))


def sections(data: Path, read):
    """목록마다 원래 문서, 키, 고정 ID, 편집 파일의 상대 경로를 지정한다."""
    characters = read('Actors/CharacterCatalog.json')['characters']
    assets = {row['networkClassId']: row['assetId'] for row in characters}
    skills = {row['skillId']: row for row in read('Balance/PlayerSkills.json')['skills']}
    vehicles = {row['vehicleId']: title(row['archetypeId'].removeprefix('VEHICLE_'))
                for row in read('Actors/VehicleCatalog.json')['vehicles']}

    def character(row):
        return 'Characters/' + assets[row['characterClass']]

    def skill(row):
        source = skills.get(row['skillId'], row)
        folder = character(source) if 'characterClass' in source else 'Characters/Common'
        return f"{folder}/Skills/{row['skillId']}_{label(source.get('displayName') or source.get('actionId') or 'Skill')}"

    def vehicle(row):
        return 'Vehicles/' + vehicles[row['vehicleId']]

    def damage(row):
        key = row['damageProfileId']
        number = key.split('.')[-1]
        if number.isdecimal() and int(number) in skills:
            return skill(skills[int(number)]) + '/Damage'
        return 'Combat/Damage/' + label(key.removeprefix('damage.'))

    yield 'Characters', 'Actors/CharacterCatalog', 'characters', 'archetypeId', lambda r: f"Characters/{r['assetId']}/Character"
    yield 'Characters', 'Balance/PlayerProfiles', 'players', 'characterClass', lambda r: character(r) + '/Stats'
    yield 'Characters', 'Balance/PlayerSkills', 'skills', 'skillId', lambda r: skill(r) + '/Skill'
    yield 'Characters', 'Balance/PlayerSkillTargeting', 'skills', 'skillId', lambda r: skill(r) + '/Targeting'
    yield 'Combat', 'Balance/DamageProfiles', 'profiles', 'damageProfileId', damage
    yield 'Monsters', 'Actors/MonsterCatalog', 'monsters', 'archetypeId', lambda r: actor_folder(r) + '/Monster'
    yield 'Monsters', 'Balance/MonsterProfiles', 'profiles', 'archetypeId', lambda r: actor_folder(r) + '/Stats'
    yield 'Residents', 'Actors/NpcCatalog', 'npcs', 'archetypeId', lambda r: actor_folder(r) + '/Resident'
    yield 'Bosses', 'Actors/BossCatalog', 'bosses', 'archetypeId', lambda r: actor_folder(r) + '/Actor'
    yield 'Bosses', 'Balance/BossProfiles', 'bosses', 'archetypeId', lambda r: actor_folder(r) + '/Stats'
    yield 'Vehicles', 'Actors/VehicleCatalog', 'vehicles', 'vehicleId', lambda r: vehicle(r) + '/Vehicle'
    yield 'Vehicles', 'Vehicles/VehicleProfiles', 'vehicles', 'vehicleId', lambda r: vehicle(r) + '/Stats'
    yield 'Items', 'Items/ItemCatalog', 'items', 'itemId', lambda r: 'Items/' + title(r.get('category') or 'Other') + '/' + label(r['itemId'])
    yield 'Items', 'Items/ItemCatalog', 'currencies', 'currencyId', lambda r: 'Items/Currencies/' + title(r['currencyId'])
    yield 'Items', 'Items/ItemCatalog', 'shops', 'shopId', lambda r: 'Shops/' + title(r['shopId'].replace('.', '_'))
    yield 'Equipment', 'Actors/EquipmentLoadoutPresets', 'classPresets', 'classId', lambda r: 'Characters/' + assets[r['classId']] + '/Equipment/Loadout'
    yield 'Equipment', 'Actors/EquipmentPresentationCatalog', 'visualSets', 'visualSetId', lambda r: (
        'Characters/' + assets.get(r['classId'], title(r['classId'])) + '/Equipment/' +
        label(r['visualSetId'].removeprefix('character.' + r['classId'].lower() + '.')))
    yield 'Titles', 'Titles/HonorTitles', 'titles', 'titleId', lambda r: f"Titles/Entries/{r['titleId']}_{label(r['name'])}"
    yield 'Sound', 'Sound/EstherActionSoundCues', 'cues', 'cueId', lambda r: 'Sound/Esther/' + label(r['cueId'].removeprefix('sound.esther.'))
    yield 'Rendering', 'Rendering/Authored/LightResources', 'lights', 'lightResourceId', lambda r: (
        'Rendering/Lights/' + label(r.get('displayName') or r['kind']) + '_' + label(r['lightResourceId']))
    yield 'Rendering', 'Rendering/Authored/RenderingProfiles', 'profiles', 'profileId', lambda r: 'Rendering/Profiles/' + label(r['profileId'])

    # 공식 참고 프로필과 실제 기본 수치의 소유권을 섞으면 도구에서 저장한 수치가 가려진다.
    retail = 'Balance/Profiles/Retail.balanceprofile'
    yield 'Retail', retail, 'players', 'characterClass', lambda r: character(r) + '/RetailStats'
    yield 'Retail', retail, 'skills', 'skillId', lambda r: skill(r) + '/RetailSkill'
    yield 'Retail', retail, 'skillBuffs', 'buffId', lambda r: skill(r) + '/Buff_' + label(r['buffId'])
    yield 'Retail', retail, 'damageProfiles', 'damageProfileId', lambda r: damage(r) + '.Retail'
    for key in ('bosses', 'monsters'):
        yield 'Retail', retail, key, 'archetypeId', lambda r: actor_folder(r) + '/RetailStats'

    for asset in assets.values():
        for file, key, part in (
            (f'Authored/{asset}/{asset}.skillbindings', 'bindings', 'ActionMotions'),
            (f'RootMotion/{asset}.rootmotion', 'skills', 'RootMotion'),
            (f'CancelWindows/{asset}.cancelwindows', 'skills', 'CancelWindows'),
        ):
            source = 'Animation/' + file
            if (data / (source + '.json')).is_file():
                yield 'Animation', source, key, 'skillId', lambda r, name=part: skill(r) + '/' + name

    # 컷신 전용 조합과 보스 전투 패턴은 이름이 같아도 저작 문서와 게시 대상이 다르다.
    sequence = 'Compositions/Sequences/KoukuSaydonSequenceComposition'
    for field, key, folder in (
        ('patterns', 'patternId', 'Scenes'), ('logics', 'logicId', 'Logic'),
        ('worlds', 'worldId', 'World'), ('sceneProfiles', 'sceneProfileId', 'Profiles'),
        ('presentationResources', 'resourceId', 'Resources')
    ):
        yield 'Cinematics', sequence, field, key, lambda r, name=folder, id_key=key: (
            'Cinematics/KoukuSaydon/' + name + '/' + label(r.get('displayName') or name)[:48] +
            '_' + label(r[id_key].removeprefix('presentation.kouku.').replace('lv_lut_midnightc_ed', 'KoukuSaydon').replace('lv_lut_heartrb_ed', 'Valtan'))[:88])
