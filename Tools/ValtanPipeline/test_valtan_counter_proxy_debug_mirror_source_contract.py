from __future__ import annotations

import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
VALTAN_H = ROOT / "Client" / "Public" / "Valtan.h"
VALTAN_CPP = ROOT / "Client" / "Private" / "Valtan.cpp"


class ValtanCounterProxyDebugMirrorSourceContractTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 VALTAN_H.read_text도 호출한다.
    # VALTAN_H 경로에서 텍스트를 읽어 입력으로 사용한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.header = VALTAN_H.read_text(encoding="utf-8")
        cls.source = VALTAN_CPP.read_text(encoding="utf-8")

    # unittest가 이 테스트 메서드를 실행한다. self.header 안에 token가 있는지 확인한다.
    def test_counter_proxy_has_separate_debug_identity_and_pose(self) -> None:
        for token in (
            "bHasCounterProxy",
            "fCounterProxyForwardOffsetM",
            "fCounterProxyRightOffsetM",
            "fCounterProxyRadiusM",
        ):
            self.assertIn(token, self.header)
            self.assertIn(token, self.source)

    # unittest가 발견해 실행하는 계약 검사다. self.source에서 'COUNTER_PROXY_COLOR_RGBA'의 존재를 확인한다.
    def test_counter_proxy_is_not_gated_by_damage_pulse_clock(self) -> None:
        self.assertIn(
            "const bool_t bDrawCounterProxy = area.bHasCounterProxy &&",
            self.source,
        )
        self.assertIn(
            "if (!bDrawHitPulse && !bDrawStageGeometry && !bDrawCounterProxy)",
            self.source,
        )
        self.assertIn("COUNTER_PROXY_COLOR_RGBA", self.source)
        self.assertIn("CounterShape.iAreaType = 1", self.source)
        self.assertIn("area.fCounterProxyForwardOffsetM", self.source)
        self.assertIn("area.fCounterProxyRightOffsetM", self.source)

    # unittest가 발견해 실행하는 계약 검사다. self.source에서 'stage.bHasCounterProxy'의 존재를 확인한다.
    def test_server_and_local_preview_load_the_same_proxy_fields(self) -> None:
        self.assertIn("stage.bHasCounterProxy", self.source)
        self.assertIn("Stage.CounterProxy.has_value()", self.source)
        self.assertIn("Stage.CounterProxy->fForwardOffsetM", self.source)
        self.assertIn("Stage.CounterProxy->fRightOffsetM", self.source)
        self.assertIn("Stage.CounterProxy->fRadiusM", self.source)


if __name__ == "__main__":
    unittest.main()
