#!/usr/bin/env python3
"""Focused tests for numeric comparison in the DXBC/HLSL WARP gate."""

from __future__ import annotations

import math
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from verify_ue3_dxbc_hlsl_translation import compare  # noqa: E402


# 대표 호출 위치 · NonFiniteComparisonTest.test_opposite_infinities_are_a_mismatch (value에 math.inf 전달)
# 테스트 값을 첫 채널에 넣고 나머지 세 채널은 0으로 둔 1픽셀 표본을 만들어 셰이더 결과를 비교한다.
def pixel(value: float) -> list[list[float]]:
    return [[value, 0.0, 0.0, 0.0]]


class NonFiniteComparisonTest(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. result['mismatches'][0]['reason']의 기댓값은 'NON_FINITE_MISMATCH'이다.
    def test_original_nan_and_translated_finite_is_a_mismatch(self) -> None:
        result = compare(pixel(math.nan), pixel(1.0))
        self.assertEqual(len(result["mismatches"]), 1)
        self.assertEqual(result["mismatches"][0]["reason"],
                         "NON_FINITE_MISMATCH")
        self.assertEqual(result["mismatches"][0]["original"], "NaN")

    # unittest가 이 테스트 메서드를 실행한다. result['mismatches'][0]['translated']의 기댓값은 'NaN'이다.
    def test_original_finite_and_translated_nan_is_a_mismatch(self) -> None:
        result = compare(pixel(1.0), pixel(math.nan))
        self.assertEqual(len(result["mismatches"]), 1)
        self.assertEqual(result["mismatches"][0]["translated"], "NaN")

    # unittest가 이 테스트 메서드를 실행한다. result['mismatches'][0]['translated']의 기댓값은 '-Infinity'이다.
    def test_opposite_infinities_are_a_mismatch(self) -> None:
        result = compare(pixel(math.inf), pixel(-math.inf))
        self.assertEqual(len(result["mismatches"]), 1)
        self.assertEqual(result["mismatches"][0]["original"], "+Infinity")
        self.assertEqual(result["mismatches"][0]["translated"], "-Infinity")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_matching_non_finite_values_are_accepted(self) -> None:
        self.assertEqual(compare(pixel(math.nan), pixel(math.nan))["mismatches"], [])
        self.assertEqual(compare(pixel(math.inf), pixel(math.inf))["mismatches"], [])
        self.assertEqual(compare(pixel(-math.inf), pixel(-math.inf))["mismatches"], [])


if __name__ == "__main__":
    unittest.main()
