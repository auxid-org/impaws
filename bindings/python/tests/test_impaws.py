# Impaws: Modern Asset Importer Library
#
# Copyright (C) 2026 I-A-S (ias@iasoft.dev)
# Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
#
# This source code is licensed under the Apache License, Version 2.0.
# A copy of this license is included in the LICENSE file at the root of this project,
# and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
import gc
import unittest
from pathlib import Path

import impaws

ROOT = Path(__file__).resolve().parents[3]
TRIANGLE = b"mtllib a.mtl\no first\nusemtl red\nv 0 0 0\nv 2 0 0\nv 0 3 0\nf 1 2 3\n"
RED = b"newmtl red\nKd 1 0 0\n"


class Tests(unittest.TestCase):
    def test_load(self):
        scene = impaws.load(ROOT / "examples/models/character.glb")
        self.assertEqual(scene.info.source_format, impaws.Format.GLB)
        self.assertGreater(len(scene.clips), 0)
        self.assertGreater(len(scene.skeletons), 0)
        mesh = scene.meshes[0]
        self.assertEqual(mesh.positions.shape, (mesh.vertex_count, 3))
        self.assertLess(max(mesh.indices), mesh.vertex_count)
        self.assertIsNone(scene.nodes[scene.info.root_nodes[0]].parent)

    def test_arrays_keep_the_scene(self):
        positions = impaws.parse(TRIANGLE, "obj").meshes[0].positions
        gc.collect()
        self.assertEqual(sorted(positions.tolist()), [[0, 0, 0], [0, 3, 0], [2, 0, 0]])
        with self.assertRaises(TypeError):
            positions[0, 0] = 1.0

    def test_files(self):
        asked = []

        def find(path):
            asked.append(path)
            return RED

        for files in ({"a.mtl": RED}, find):
            scene = impaws.parse(TRIANGLE, "obj", files=files)
            self.assertEqual(scene.materials[scene.meshes[0].material].base_color_factor[:3], (1.0, 0.0, 0.0))
        self.assertEqual(asked, ["a.mtl"])
        self.assertTrue(impaws.parse(TRIANGLE, "obj", files={}).report)
        impaws.parse(TRIANGLE, "obj", files=find, external_files=False)
        self.assertEqual(asked, ["a.mtl"])

    def test_errors_of_files(self):
        def fail(path):
            raise KeyError(path)

        with self.assertRaises(KeyError):
            impaws.parse(TRIANGLE, "obj", files=fail)

    def test_errors(self):
        with self.assertRaises(impaws.ImpawsError) as caught:
            impaws.parse(b"v 0 0 zero\n", "obj")
        self.assertEqual(caught.exception.status, impaws.Status.PARSE_ERROR)
        self.assertEqual(caught.exception.report[0].severity, impaws.Severity.ERROR)
        with self.assertRaises(impaws.ImpawsError) as caught:
            impaws.load("not-there.glb")
        self.assertEqual(caught.exception.status, impaws.Status.IO_ERROR)

    def test_texts(self):
        scene = impaws.parse(b"o a\0b\xe9\nusemtl m\xe9\nv 0 0 0\nv 2 0 0\nv 0 3 0\nf 1 2 3\n", "obj")
        self.assertIn("a\0b\ufffd", [node.name for node in scene.nodes])
        self.assertTrue(any("'m\ufffd'" in entry.message for entry in scene.report))

    def test_limits(self):
        with self.assertRaises(impaws.ImpawsError) as caught:
            impaws.parse(TRIANGLE, "obj", limits=impaws.Limits(max_vertices=2))
        self.assertEqual(caught.exception.status, impaws.Status.LIMIT_EXCEEDED)


if __name__ == "__main__":
    unittest.main()
