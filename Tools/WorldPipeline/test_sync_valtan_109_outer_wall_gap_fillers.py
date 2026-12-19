from __future__ import annotations

import json
import math
import tempfile
import unittest
from pathlib import Path

from sync_valtan_109_outer_wall_gap_fillers import (
    ANGLE_STEP_DEGREES,
    ARENA_CENTER_X,
    ARENA_CENTER_Z,
    ARENA_RADIUS,
    ARENA_Y,
    AREA_ID,
    FILLER_ANGLE_OFFSET_DEGREES,
    FILLER_ASSET_ID,
    FILLER_ID_BASE,
    FILLER_PREFIX,
    FILLER_SCALE,
    GROUP_PREFIX,
    ACTIVE_SUFFIXES,
    APPROVED_REMOVED_SLOT_ANGLES,
    OutOfSyncError,
    SOURCE_ASSET_ID,
    SOURCE_ID_BASE,
    SOURCE_SLOT_COUNT,
    SOURCE_PREFIX,
    SyncError,
    SyncPaths,
    parse_deploy_document,
    synchronize,
)


SOURCE_ANGLE_BY_SUFFIX = {
    **{suffix: float((suffix - 1) * 12) for suffix in range(1, 12)},
    **{suffix: float(180 + (suffix - 12) * 12) for suffix in range(12, 21)},
    **{suffix: float(312 + (suffix - 21) * 12) for suffix in range(21, 25)},
    **{suffix: float(132 + (suffix - 25) * 12) for suffix in range(25, 29)},
    29: 288.0,
    30: 300.0,
}


# 호출 위치 · GapFillerFixture.source_row
# 0.0, math.sin(yaw * 0.5), 0.0, math.cos(yaw * 0.5) 값을 이 순서의 튜플로 돌려준다.
def quaternion(angle_degrees: float) -> tuple[float, float, float, float]:
    yaw = math.radians(90.0 - angle_degrees)
    return (0.0, math.sin(yaw * 0.5), 0.0, math.cos(yaw * 0.5))


# 호출 위치 · GapFillerSyncTests.test_sync_is_complete_suffix_paired_idempotent_and_checkable
# 중간값을 math.degrees(math.atan2(z - ARENA_CENTER_Z, x - ARENA_CENTER_X)) % 360.0 식으로 결합해 호출자에게 돌려준다.
def polar_angle(x: float, z: float) -> float:
    return math.degrees(math.atan2(z - ARENA_CENTER_Z, x - ARENA_CENTER_X)) % 360.0


# 호출 위치 · GapFillerSyncTests.test_sync_is_complete_suffix_paired_idempotent_and_checkable
# 중간값을 (left - right) % 360.0 식으로 결합해 호출자에게 돌려준다.
def angular_delta(left: float, right: float) -> float:
    return (left - right) % 360.0


class GapFillerFixture:
    newline = "\r\n"

    # GapFillerFixture 인스턴스 생성 시 Python이 호출한다. 전달받은 root, suffixes 값을 이후 메서드에서 사용할 인스턴스에 보관한다.
    def __init__(self, root: Path, suffixes: tuple[int, ...] = ACTIVE_SUFFIXES):
        self.root = root
        self.suffixes = suffixes
        self.paths = SyncPaths(
            deploy_placements=root / "arena.deployplacements",
            world_events=root / "ValtanWorldEvents.json",
            destruction_simulation=root / "arena.destructionsimulation.json",
        )
        self.write_all()

    # 원본 행의 순번과 ID 기준으로 결과에 쓸 배치 행을 만든다.
    # 호출 위치 · 이 파일의 GapFillerFixture.write_all에서 호출한다.
    @staticmethod
    def source_row(suffix: int) -> str:
        runtime_id = SOURCE_ID_BASE + suffix
        angle = SOURCE_ANGLE_BY_SUFFIX[suffix]
        radians = math.radians(angle)
        x = ARENA_CENTER_X + ARENA_RADIUS * math.cos(radians)
        z = ARENA_CENTER_Z + ARENA_RADIUS * math.sin(radians)
        q = quaternion(angle)
        return (
            f'{runtime_id} 109000001 109000002 "{SOURCE_PREFIX}{runtime_id}" '
            f'"{SOURCE_ASSET_ID}" {x:.6f} {ARENA_Y:.6f} {z:.6f} '
            f"{q[0]:.9f} {q[1]:.9f} {q[2]:.9f} {q[3]:.9f} 1 1 0 0"
        )

    # 호출 위치 · GapFillerFixture.write_all
    # 편집 대상과 다른 배치 ID·자산·변환을 담은 행을 만들어 무관한 행 보존을 검사한다.
    @staticmethod
    def unrelated_row() -> str:
        return (
            '42 7 8 "fixture:unrelated" "UNRELATED_ASSET" '
            "1 2 3 0 0 0 1 1 0 0 0"
        )

    # 호출 위치 · GapFillerFixture.write_all
    # 전달받은 value 값을 json.dumps 호출에 넘겨 하위 처리를 수행한다.
    @staticmethod
    def json_text(value: dict) -> str:
        return (json.dumps(value, ensure_ascii=False, indent=2) + "\n").replace(
            "\n", GapFillerFixture.newline
        )

    # 호출 위치 · GapFillerFixture.write_all
    # 반환 사전에는 schema, formatVersion, areaId 항목이 들어간다.
    def events(self) -> dict:
        return {
            "schema": "lostark.world-destruction-events",
            "formatVersion": 1,
            "areaId": AREA_ID,
            "encounterId": "ENCOUNTER_VALTAN",
            "provenance": "fixture",
            "groups": [
                {
                    "groupId": "destroyable.group.fixture.unrelated",
                    "memberPlacementIds": ["42"],
                    "navigationRegionIds": [],
                    "navPolarity": "BLOCK_WHILE_INTACT",
                    "initialState": "INTACT",
                },
                *[
                    {
                        "groupId": GROUP_PREFIX + str(SOURCE_ID_BASE + suffix),
                        "memberPlacementIds": [str(SOURCE_ID_BASE + suffix)],
                        "navigationRegionIds": [
                            "navregion.valtan.outerwall109."
                            + str(SOURCE_ID_BASE + suffix)
                        ],
                        "navPolarity": "BLOCK_WHILE_INTACT",
                        "initialState": "INTACT",
                    }
                    for suffix in self.suffixes
                ],
            ],
            "mutations": [],
            "bindings": [],
        }

    # 호출 위치 · GapFillerFixture.write_all
    # 반환 사전에는 schema, formatVersion, areaId 항목이 들어간다.
    def simulation(self) -> dict:
        # 호출 위치 · GapFillerFixture.simulation
        # 반환 사전에는 elementId, sourceRuntimePlacementId, suppressionAliasPlacementIds 항목이 들어간다.
        def element(source_id: str) -> dict:
            return {
                "elementId": "debris." + source_id,
                "sourceRuntimePlacementId": source_id,
                "suppressionAliasPlacementIds": [],
                "spawnOffset": [0, 0, 0],
                "direction": [1, 0.3, 0],
                "speedMetersPerSecond": 6,
                "gravityScale": 2,
                "lifetimeSeconds": 4,
                "trigger": {
                    "kind": "TIMELINE_TIME",
                    "timeSeconds": 0,
                    "receiverCollisionId": "",
                },
            }

        return {
            "schema": "lostark.destruction-simulation",
            "formatVersion": 2,
            "areaId": AREA_ID,
            "profiles": [
                {
                    "profileId": "destroyable.group.fixture.unrelated.preview",
                    "groupId": "destroyable.group.fixture.unrelated",
                    "durationSeconds": 5,
                    "previewGroundEnabled": True,
                    "previewGroundHeight": 20,
                    "previewGroundHalfExtents": [30, 30],
                    "elements": [element("42")],
                },
                *[
                    {
                        "profileId": GROUP_PREFIX
                        + str(SOURCE_ID_BASE + suffix)
                        + ".preview",
                        "groupId": GROUP_PREFIX + str(SOURCE_ID_BASE + suffix),
                        "durationSeconds": 5,
                        "previewGroundEnabled": True,
                        "previewGroundHeight": 20,
                        "previewGroundHalfExtents": [30, 30],
                        "elements": [element(str(SOURCE_ID_BASE + suffix))],
                    }
                    for suffix in self.suffixes
                ],
            ],
        }

    # 호출 위치 · GapFillerFixture.__init__
    # self.paths.deploy_placements 경로에 바이트를 기록한다.
    def write_all(self) -> None:
        self.root.mkdir(parents=True, exist_ok=True)
        rows = [self.unrelated_row()] + [
            self.source_row(suffix) for suffix in self.suffixes
        ]
        self.paths.deploy_placements.write_bytes(
            (
                f'LOSTARK_DEPLOY_PROP_PLACEMENTS 1 "{AREA_ID}" {len(rows)}'
                + self.newline
                + self.newline.join(rows)
                + self.newline
            ).encode("utf-8")
        )
        self.paths.world_events.write_bytes(self.json_text(self.events()).encode("utf-8"))
        self.paths.destruction_simulation.write_bytes(
            self.json_text(self.simulation()).encode("utf-8")
        )

    # path 경로에서 바이트를 읽어 입력으로 사용한다.
    # 정적 호출 미확정 · 조사한 Python 본문에서 이 정의로 해소되는 호출 식이나 함수 참조를 확인하지 못했다.
    def output_bytes(self) -> dict[Path, bytes]:
        return {
            path: path.read_bytes()
            for path in (
                self.paths.deploy_placements,
                self.paths.world_events,
                self.paths.destruction_simulation,
            )
        }


class GapFillerSyncTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. filler.destructible의 기댓값은 1이다.
    def test_sync_is_complete_suffix_paired_idempotent_and_checkable(self):
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary))
            before = fixture.output_bytes()
            changed = synchronize(fixture.paths)
            self.assertEqual(set(changed), set(before))

            deploy = parse_deploy_document(fixture.paths.deploy_placements)
            self.assertEqual(deploy.newline, "\r\n")
            self.assertEqual(len(deploy.rows), 1 + len(ACTIVE_SUFFIXES) * 2)
            self.assertEqual(deploy.rows[0].original_line, fixture.unrelated_row())
            by_id = {row.runtime_id: row for row in deploy.rows}
            filler_angles = []
            for suffix in ACTIVE_SUFFIXES:
                source = by_id[SOURCE_ID_BASE + suffix]
                filler_id = FILLER_ID_BASE + suffix
                filler = by_id[filler_id]
                source_angle = polar_angle(source.position[0], source.position[2])
                filler_angle = polar_angle(filler.position[0], filler.position[2])
                filler_angles.append(round(filler_angle))
                self.assertAlmostEqual(
                    angular_delta(filler_angle, source_angle),
                    FILLER_ANGLE_OFFSET_DEGREES,
                    places=4,
                )
                self.assertEqual(filler.source_id, FILLER_PREFIX + str(filler_id))
                self.assertEqual(filler.asset_id, FILLER_ASSET_ID)
                self.assertAlmostEqual(filler.uniform_scale, FILLER_SCALE)
                self.assertEqual(filler.destructible, 1)
            removed_filler_angles = {
                int(angle + FILLER_ANGLE_OFFSET_DEGREES)
                for angle in APPROVED_REMOVED_SLOT_ANGLES.values()
            }
            self.assertEqual(
                sorted(filler_angles),
                [
                    int(FILLER_ANGLE_OFFSET_DEGREES + ANGLE_STEP_DEGREES * index)
                    for index in range(SOURCE_SLOT_COUNT)
                    if int(FILLER_ANGLE_OFFSET_DEGREES + ANGLE_STEP_DEGREES * index)
                    not in removed_filler_angles
                ],
            )

            events = json.loads(fixture.paths.world_events.read_text(encoding="utf-8"))
            event_groups = {group["groupId"]: group for group in events["groups"]}
            simulation = json.loads(
                fixture.paths.destruction_simulation.read_text(encoding="utf-8")
            )
            profiles = {profile["groupId"]: profile for profile in simulation["profiles"]}
            for suffix in ACTIVE_SUFFIXES:
                primary = str(SOURCE_ID_BASE + suffix)
                filler = str(FILLER_ID_BASE + suffix)
                group_id = GROUP_PREFIX + primary
                self.assertEqual(
                    event_groups[group_id]["memberPlacementIds"], [primary, filler]
                )
                self.assertEqual(
                    profiles[group_id]["elements"][0]["sourceRuntimePlacementId"],
                    primary,
                )
                self.assertEqual(
                    profiles[group_id]["elements"][0]["suppressionAliasPlacementIds"],
                    [filler],
                )

            synchronized = fixture.output_bytes()
            self.assertEqual(synchronize(fixture.paths, check_only=True), ())
            self.assertEqual(synchronize(fixture.paths), ())
            self.assertEqual(fixture.output_bytes(), synchronized)

    # unittest가 이 테스트 메서드를 실행한다. OutOfSyncError 예외를 기대하는 경로를 확인한다.
    def test_check_only_reports_all_stale_files_without_writing(self):
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary))
            before = fixture.output_bytes()
            with self.assertRaises(OutOfSyncError) as raised:
                synchronize(fixture.paths, check_only=True)
            self.assertEqual(set(raised.exception.paths), set(before))
            self.assertEqual(fixture.output_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. SyncError 예외를 기대하는 경로를 확인한다.
    def test_malformed_json_fails_before_any_write(self):
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary))
            fixture.paths.destruction_simulation.write_bytes(b"{\r\n")
            before = fixture.output_bytes()
            with self.assertRaisesRegex(SyncError, "JSON is malformed"):
                synchronize(fixture.paths)
            self.assertEqual(fixture.output_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. SyncError 예외를 기대하는 경로를 확인한다.
    def test_filler_runtime_id_collision_fails_before_any_write(self):
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary))
            text = fixture.paths.deploy_placements.read_text(encoding="utf-8")
            lines = text.splitlines()
            lines[0] = f'LOSTARK_DEPLOY_PROP_PLACEMENTS 1 "{AREA_ID}" {len(lines)}'
            lines.append(
                f'{FILLER_ID_BASE + 1} 91 92 "fixture:foreign" "FOREIGN" '
                "1 2 3 0 0 0 1 1 1 0 0"
            )
            fixture.paths.deploy_placements.write_bytes(
                (fixture.newline.join(lines) + fixture.newline).encode("utf-8")
            )
            before = fixture.output_bytes()
            with self.assertRaisesRegex(SyncError, "occupied by an unrelated"):
                synchronize(fixture.paths)
            self.assertEqual(fixture.output_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. SyncError 예외를 기대하는 경로를 확인한다.
    def test_source_angle_grid_drift_fails_before_any_write(self):
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary))
            text = fixture.paths.deploy_placements.read_text(encoding="utf-8")
            source_id = SOURCE_ID_BASE + 2
            canonical = fixture.source_row(2)
            fields = canonical.split(" ")
            fields[5] = f"{ARENA_CENTER_X + ARENA_RADIUS:.6f}"
            fields[7] = f"{ARENA_CENTER_Z:.6f}"
            drifted = " ".join(fields)
            fixture.paths.deploy_placements.write_text(
                text.replace(canonical, drifted), encoding="utf-8", newline=""
            )
            before = fixture.output_bytes()
            with self.assertRaisesRegex(SyncError, "source .* drifted|angles do not cover"):
                synchronize(fixture.paths)
            self.assertEqual(fixture.output_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. SyncError 예외를 기대하는 경로를 확인한다.
    def test_injected_mid_commit_failure_restores_all_three_files(self):
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary))
            before = fixture.output_bytes()
            with self.assertRaisesRegex(SyncError, "rolled back"):
                synchronize(fixture.paths, failure_after_promote=2)
            self.assertEqual(fixture.output_bytes(), before)
            leftovers = [
                path
                for path in fixture.root.iterdir()
                if path.suffix in (".stage", ".backup")
            ]
            self.assertEqual(leftovers, [])


    # unittest가 이 테스트 메서드를 실행한다. 본문에서 APPROVED_REMOVED_SLOT_ANGLES.items 호출 경로를 검사한다.
    def test_approved_removed_slots_stay_absent_and_sync_is_idempotent(self):
        self.assertEqual(sorted(APPROVED_REMOVED_SLOT_ANGLES), [11, 25, 26])
        self.assertEqual(len(ACTIVE_SUFFIXES), SOURCE_SLOT_COUNT - 3)
        for suffix, angle in APPROVED_REMOVED_SLOT_ANGLES.items():
            self.assertEqual(SOURCE_ANGLE_BY_SUFFIX[suffix], angle)
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary))
            synchronize(fixture.paths)
            deploy = parse_deploy_document(fixture.paths.deploy_placements)
            runtime_ids = {row.runtime_id for row in deploy.rows}
            events = json.loads(fixture.paths.world_events.read_text(encoding="utf-8"))
            simulation = json.loads(
                fixture.paths.destruction_simulation.read_text(encoding="utf-8")
            )
            group_ids = {group["groupId"] for group in events["groups"]}
            profile_groups = {profile["groupId"] for profile in simulation["profiles"]}
            for suffix in APPROVED_REMOVED_SLOT_ANGLES:
                self.assertNotIn(SOURCE_ID_BASE + suffix, runtime_ids)
                self.assertNotIn(FILLER_ID_BASE + suffix, runtime_ids)
                self.assertNotIn(GROUP_PREFIX + str(SOURCE_ID_BASE + suffix), group_ids)
                self.assertNotIn(GROUP_PREFIX + str(SOURCE_ID_BASE + suffix), profile_groups)
            synchronized = fixture.output_bytes()
            for _ in range(2):
                self.assertEqual(synchronize(fixture.paths), ())
                self.assertEqual(fixture.output_bytes(), synchronized)

    # unittest가 이 테스트 메서드를 실행한다. SyncError 예외를 기대하는 경로를 확인한다.
    def test_unapproved_missing_slot_fails_before_any_write(self):
        remaining = tuple(suffix for suffix in ACTIVE_SUFFIXES if suffix != 12)
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary), remaining)
            before = fixture.output_bytes()
            with self.assertRaisesRegex(SyncError, "source placement is missing"):
                synchronize(fixture.paths)
            self.assertEqual(fixture.output_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. SyncError 예외를 기대하는 경로를 확인한다.
    def test_approved_removed_slot_reappearing_fails_before_any_write(self):
        with_removed = tuple(sorted(ACTIVE_SUFFIXES + (25,)))
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary), with_removed)
            before = fixture.output_bytes()
            with self.assertRaisesRegex(SyncError, "approved-removed .* reappeared"):
                synchronize(fixture.paths)
            self.assertEqual(fixture.output_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. SyncError 예외를 기대하는 경로를 확인한다.
    def test_approved_removed_group_reappearing_in_events_fails(self):
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary))
            events = fixture.events()
            events["groups"].append(
                {
                    "groupId": GROUP_PREFIX + str(SOURCE_ID_BASE + 26),
                    "memberPlacementIds": [str(SOURCE_ID_BASE + 26)],
                    "navigationRegionIds": [],
                    "navPolarity": "BLOCK_WHILE_INTACT",
                    "initialState": "INTACT",
                }
            )
            fixture.paths.world_events.write_bytes(
                fixture.json_text(events).encode("utf-8")
            )
            before = fixture.output_bytes()
            with self.assertRaisesRegex(SyncError, "approved-removed .* reappeared"):
                synchronize(fixture.paths)
            self.assertEqual(fixture.output_bytes(), before)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 fixture.output_bytes 호출 경로를 검사한다.
    def test_row_order_change_keeps_the_same_rows_and_settles(self):
        with tempfile.TemporaryDirectory() as temporary:
            fixture = GapFillerFixture(Path(temporary))
            synchronize(fixture.paths)
            deploy = parse_deploy_document(fixture.paths.deploy_placements)
            expected_rows = sorted(row.original_line for row in deploy.rows)
            reordered = [row.original_line for row in reversed(deploy.rows)]
            fixture.paths.deploy_placements.write_bytes(
                (
                    f'LOSTARK_DEPLOY_PROP_PLACEMENTS 1 "{AREA_ID}" {len(reordered)}'
                    + fixture.newline
                    + fixture.newline.join(reordered)
                    + fixture.newline
                ).encode("utf-8")
            )
            synchronize(fixture.paths)
            settled = fixture.output_bytes()
            resynced = parse_deploy_document(fixture.paths.deploy_placements)
            self.assertEqual(
                sorted(row.original_line for row in resynced.rows), expected_rows
            )
            self.assertEqual(synchronize(fixture.paths), ())
            self.assertEqual(fixture.output_bytes(), settled)


if __name__ == "__main__":
    unittest.main()
