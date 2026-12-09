"""Isolation forest, implemented from scratch in numpy rather than taken from
scikit-learn.

Why from scratch: this repository's recurring choice is to implement an
algorithm itself and show the result, not to call a library and relabel the
result as the work -- the same reasoning behind FabTwin's from-scratch
physics, FabControl's from-scratch state machine (with Rust as an
independent *oracle*, never a dependency), and WaferVision's from-scratch
CPU pipeline (CUDA kernels compared against it rather than calling a vision
library). `scikit-learn` is also not installed in the reference environment
and this project's dependency policy is to add one only when the code
actually needs it (ADR 0002's C++ rule, extended in spirit to Python). The
algorithm itself (Liu, Ting & Zhou, 2008) is short enough that implementing
it is the more honest choice than a thin wrapper would be. See
ADR 0005 for the full reasoning and what was rejected.

The algorithm: build many random binary trees over random feature/split-value
choices. A point that isolates quickly (shallow leaf) in most trees is an
outlier; a point indistinguishable from the bulk of the data takes many
splits to isolate. The anomaly score is derived from the average path length
across all trees, normalized against the expected path length of a uniformly
random point in a binary search tree of the same size.
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field

import numpy as np


def _average_path_length(n: int) -> float:
    """c(n): expected path length to isolate a point in a BST built over n
    uniformly random points. The standard closed form (Liu et al. 2008),
    using the harmonic-number approximation H(i) ~= ln(i) + gamma."""
    if n <= 1:
        return 0.0
    euler_gamma = 0.5772156649015329
    harmonic = math.log(n - 1) + euler_gamma
    return 2.0 * harmonic - 2.0 * (n - 1) / n


@dataclass
class _Node:
    is_leaf: bool
    size: int  # points that reached this node
    depth: int
    feature: int = -1
    split: float = 0.0
    left: _Node | None = None
    right: _Node | None = None


def _build_tree(x: np.ndarray, depth: int, max_depth: int, rng: np.random.Generator) -> _Node:
    n_samples, n_features = x.shape
    if n_samples <= 1 or depth >= max_depth:
        return _Node(is_leaf=True, size=n_samples, depth=depth)

    # A feature with zero spread in this subsample cannot split anything;
    # retry a few times before giving up and terminating as a leaf (which
    # happens legitimately when every surviving point is identical).
    for _ in range(n_features):
        feature = int(rng.integers(0, n_features))
        col = x[:, feature]
        lo, hi = float(col.min()), float(col.max())
        if hi > lo:
            split = float(rng.uniform(lo, hi))
            left_mask = col < split
            if 0 < int(left_mask.sum()) < n_samples:
                return _Node(
                    is_leaf=False,
                    size=n_samples,
                    depth=depth,
                    feature=feature,
                    split=split,
                    left=_build_tree(x[left_mask], depth + 1, max_depth, rng),
                    right=_build_tree(x[~left_mask], depth + 1, max_depth, rng),
                )
    return _Node(is_leaf=True, size=n_samples, depth=depth)


def _path_length(node: _Node, point: np.ndarray) -> float:
    while not node.is_leaf:
        node = node.left if point[node.feature] < node.split else node.right  # type: ignore[assignment]
    return float(node.depth) + _average_path_length(node.size)


@dataclass
class IsolationForest:
    """A fitted forest: `fit(X)` on a baseline (assumed-healthy) sample,
    `score(X)` anomaly scores for any later data, 2 (close to 1) meaning a
    clear outlier and well below 0.5 meaning solidly normal -- the same
    scale the original paper defines."""

    n_trees: int = 100
    subsample_size: int = 256
    seed: int = 20261208

    trees_: list[_Node] = field(default_factory=list, init=False, repr=False)
    normalization_: float = field(default=1.0, init=False, repr=False)
    mean_: np.ndarray | None = field(default=None, init=False, repr=False)
    std_: np.ndarray | None = field(default=None, init=False, repr=False)

    def fit(self, x: np.ndarray) -> IsolationForest:
        if x.ndim != 2 or x.shape[0] < 2:
            raise ValueError("IsolationForest.fit needs at least 2 samples with >=1 feature")
        rng = np.random.default_rng(self.seed)

        # Normalize per feature so no one sensor's raw unit (Pa vs K vs rpm)
        # dominates the random split selection purely by having a larger
        # numeric range. A zero-variance feature (std 0) is left unscaled
        # (divided by 1) rather than producing a division-by-zero NaN.
        self.mean_ = x.mean(axis=0)
        std = x.std(axis=0)
        self.std_ = np.where(std > 1e-12, std, 1.0)
        xn = (x - self.mean_) / self.std_

        psi = min(self.subsample_size, xn.shape[0])
        max_depth = max(1, math.ceil(math.log2(max(psi, 2))))
        self.trees_ = []
        for _ in range(self.n_trees):
            idx = rng.choice(xn.shape[0], size=psi, replace=False)
            self.trees_.append(_build_tree(xn[idx], depth=0, max_depth=max_depth, rng=rng))
        self.normalization_ = _average_path_length(psi)
        return self

    def score(self, x: np.ndarray) -> np.ndarray:
        if not self.trees_ or self.mean_ is None or self.std_ is None:
            raise RuntimeError("IsolationForest.score called before fit")
        xn = (x - self.mean_) / self.std_
        out = np.empty(xn.shape[0])
        for i in range(xn.shape[0]):
            avg_path = sum(_path_length(tree, xn[i]) for tree in self.trees_) / len(self.trees_)
            out[i] = 2.0 ** (-avg_path / self.normalization_) if self.normalization_ > 0 else 0.0
        return out
