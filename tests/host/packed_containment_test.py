import unittest

from csos_host.packed_image import plan_packed
from packed_batch_test import source


class PackedContainmentTests(unittest.TestCase):
    def test_contained_content_does_not_consume_a_third_slot(self):
        image = source(91)
        outer = (0, 64, 320, 160)
        inner = (64, 80, 96, 112)
        expected = plan_packed(image, [outer])
        self.assertEqual(len(expected), 2)
        for boxes in ([outer, inner], [inner, outer], [outer, outer]):
            with self.subTest(boxes=boxes):
                self.assertEqual(plan_packed(image, boxes), expected)

    def test_disjoint_content_still_requires_real_slot_credit(self):
        self.assertIsNone(plan_packed(source(91), [(0, 64, 320, 160), (0, 176, 32, 192)]))
