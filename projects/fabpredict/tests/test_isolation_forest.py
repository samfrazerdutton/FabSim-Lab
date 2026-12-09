from __future__ import annotations

import unittest

import numpy as np

import _pathfix  # noqa: F401
from fabpredict.isolation_forest import IsolationForest, _average_path_length


class AveragePathLengthTest(unittest.TestCase):
    def test_zero_and_one_point_isolate_in_zero_steps(self) -> None:
        self.assertEqual(_average_path_length(0), 0.0)
        self.assertEqual(_average_path_length(1), 0.0)

    def test_grows_with_sample_size(self) -> None:
        self.assertLess(_average_path_length(10), _average_path_length(1000))


class IsolationForestTest(unittest.TestCase):
    def test_a_clear_outlier_scores_higher_than_the_cluster_it_is_outside(self) -> None:
        rng = np.random.default_rng(7)
        cluster = rng.normal(loc=0.0, scale=1.0, size=(300, 2))
        forest = IsolationForest(n_trees=100, subsample_size=128, seed=7).fit(cluster)

        inlier_scores = forest.score(np.array([[0.0, 0.0], [0.2, -0.1]]))
        outlier_scores = forest.score(np.array([[40.0, 40.0], [-35.0, 30.0]]))

        self.assertTrue(np.all(outlier_scores > inlier_scores.max()))
        # The paper's own scale: a clear outlier should sit comfortably above
        # 0.5, not just marginally higher than the inliers.
        self.assertTrue(np.all(outlier_scores > 0.6))

    def test_a_point_at_the_cluster_center_scores_as_normal(self) -> None:
        rng = np.random.default_rng(3)
        cluster = rng.normal(loc=5.0, scale=2.0, size=(300, 3))
        forest = IsolationForest(n_trees=80, subsample_size=128, seed=3).fit(cluster)
        score = forest.score(np.array([[5.0, 5.0, 5.0]]))[0]
        self.assertLess(score, 0.55)

    def test_fitting_with_fewer_than_two_samples_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            IsolationForest().fit(np.zeros((1, 2)))

    def test_a_zero_variance_feature_does_not_produce_nan_scores(self) -> None:
        # One feature is a constant -- the normalization step must not
        # divide by a zero stddev.
        rng = np.random.default_rng(1)
        x = np.column_stack([rng.normal(0.0, 1.0, 100), np.full(100, 7.0)])
        forest = IsolationForest(n_trees=20, subsample_size=64, seed=1).fit(x)
        scores = forest.score(x[:10])
        self.assertTrue(np.all(np.isfinite(scores)))


if __name__ == "__main__":
    unittest.main()
