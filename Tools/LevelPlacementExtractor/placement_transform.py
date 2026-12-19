"""Pure placement-to-world transform helpers shared by map authoring tools."""

from __future__ import annotations

import math
from collections.abc import Mapping, Sequence
from typing import Any

import numpy as np


# 호출 위치 · placement_matrix
# 이 단계에서 np.array에 전달하고 그 결과를 반환한다.
def quaternion_matrix(quaternion: Sequence[float]) -> np.ndarray:
    x, y, z, w = (float(value) for value in quaternion)
    length = math.sqrt(x * x + y * y + z * z + w * w)
    if not math.isfinite(length) or length <= 1e-12:
        raise ValueError("invalid quaternion")

    x /= length
    y /= length
    z /= length
    w /= length

    return np.array(
        [
            [
                1 - 2 * (y * y + z * z),
                2 * (x * y - z * w),
                2 * (x * z + y * w),
                0,
            ],
            [
                2 * (x * y + z * w),
                1 - 2 * (x * x + z * z),
                2 * (y * z - x * w),
                0,
            ],
            [
                2 * (x * z - y * w),
                2 * (y * z + x * w),
                1 - 2 * (x * x + y * y),
                0,
            ],
            [0, 0, 0, 1],
        ],
        dtype=np.float64,
    )


# position.shape != (3,) 조건에서 ValueError 예외로 처리한다.
# 정적 호출 미확정 · 조사한 Python 본문에서 이 정의로 해소되는 호출 식이나 함수 참조를 확인하지 못했다.
def placement_matrix(placement: Mapping[str, Any]) -> np.ndarray:
    position = np.asarray(placement["position"], dtype=np.float64)
    scale_values = np.asarray(placement["scale"], dtype=np.float64)
    if position.shape != (3,):
        raise ValueError("placement position must have 3 values")
    if scale_values.shape != (3,):
        raise ValueError("placement scale must have 3 values")

    translation = np.eye(4, dtype=np.float64)
    translation[:3, 3] = position

    scale = np.eye(4, dtype=np.float64)
    scale[0, 0] = scale_values[0]
    scale[1, 1] = scale_values[1]
    scale[2, 2] = scale_values[2]

    rotation = quaternion_matrix(placement["quaternion"])
    return translation @ rotation @ scale


# transformed.reshape에 넘긴 결과를 호출자에게 반환한다.
# 정적 호출 미확정 · 조사한 Python 본문에서 이 정의로 해소되는 호출 식이나 함수 참조를 확인하지 못했다.
def apply_placement(triangles: np.ndarray, transform: np.ndarray) -> np.ndarray:
    vertices = triangles.reshape((-1, 3))
    homogeneous = np.concatenate(
        [vertices, np.ones((len(vertices), 1), dtype=np.float64)],
        axis=1,
    )
    transformed = (transform @ homogeneous.T).T[:, :3]
    return transformed.reshape((-1, 3, 3))
