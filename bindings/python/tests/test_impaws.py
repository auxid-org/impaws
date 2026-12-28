# Impaws: Modern Asset Importer Library
#
# Copyright (C) 2026 I-A-S (ias@iasoft.dev)
# Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
#
# This source code is licensed under the Apache License, Version 2.0.
# A copy of this license is included in the LICENSE file at the root of this project,
# and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
import base64
import gc
import tempfile
import unittest
import warnings
from pathlib import Path

import impaws

ROOT = Path(__file__).resolve().parents[3]
TRIANGLE = b"mtllib a.mtl\no first\nusemtl red\nv 0 0 0\nv 2 0 0\nv 0 3 0\nf 1 2 3\n"
RED = b"newmtl red\nKd 1 0 0\n"
# One image of 2 x 1 pixels in it, and one next to it.
PICTURE = (
    b'{"asset": {"version": "2.0"}, "images": [{"uri": "data:image/vnd-ms.dds;base64,RERTIHwAAAAAAAAAAQAAAAIAA'
    b'AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAABBAAAAAAAAACAAAAD/AAAAA'
    b'P8AAAAA/wAAAAD/AAAAAAAAAAAAAAAAAAAAAAAAAAAKFB4oMjxGUA=="}, {"uri": "there.dds"}]}'
)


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


    def test_images(self):
        scene = impaws.parse(PICTURE, "gltf")
        image = scene.decode_image(0)
        self.assertEqual((image.width, image.height, image.format), (2, 1, impaws.PixelFormat.RGBA8))
        self.assertEqual(image.pixels.tolist(), [[[10, 20, 30, 40], [50, 60, 70, 80]]])
        large = scene.decode_image(0, format=impaws.PixelFormat.RGBA32F, width=4, height=3)
        self.assertEqual((large.pixels.shape, large.pixels.format), ((3, 4, 4), "f"))
        self.assertAlmostEqual(large.pixels[0, 0, 0], 10 / 255, delta=0.04)

        file = base64.b64decode(PICTURE.split(b"base64,")[1].split(b'"')[0])
        self.assertEqual(scene.decode_image(1, files={"there.dds": file}).pixels, image.pixels)
        for index, options, status in ((1, {"files": {}}, impaws.Status.IO_ERROR), (2, {}, impaws.Status.INVALID_ARGUMENT),
                                       (0, {"limits": impaws.Limits(max_texture_dimension=1)}, impaws.Status.LIMIT_EXCEEDED)):
            with self.assertRaises(impaws.ImpawsError) as caught:
                scene.decode_image(index, **options)
            self.assertEqual(caught.exception.status, status)

    def test_processing(self):
        scene = impaws.parse(TRIANGLE, "obj")
        steps = impaws.ProcessSteps.GENERATE_NORMALS | impaws.ProcessSteps.CONVERT_TO_LEFT_HANDED
        done = scene.process(steps)
        self.assertEqual([len(mesh.normals or ()) for mesh in scene.meshes], [0])
        self.assertEqual(done.meshes[0].normals.tolist(), [[0, 0, -1]] * 3)
        del scene
        self.assertEqual(done.meshes[0].positions.tolist(), [[0, 0, 0], [2, 0, 0], [0, 3, 0]])
        self.assertEqual(done.baked_clips, [])
        for options, status in (({"max_weights": 1, "weld_epsilon": -1}, impaws.Status.INVALID_ARGUMENT),
                                ({"limits": impaws.Limits(max_arena_bytes=1)}, impaws.Status.LIMIT_EXCEEDED)):
            with self.assertRaises(impaws.ImpawsError) as caught:
                done.process(impaws.ProcessSteps.FLIP_WINDING_ORDER, **options)
            self.assertEqual(caught.exception.status, status)

    def test_exporting(self):
        scene = impaws.parse(TRIANGLE, "obj", files={"a.mtl": RED})
        for format, names in ((impaws.Format.GLB, ["scene.glb"]), (impaws.Format.GLTF, ["scene.gltf", "scene.bin"]),
                              (impaws.Format.OBJ, ["scene.obj", "scene.mtl"]), (impaws.Format.STL, ["scene.stl"]),
                              (impaws.Format.PLY, ["scene.ply"])):
            files = scene.export(format)
            self.assertEqual(list(files), names)
            again = impaws.parse(files[names[0]], format.name.lower(), files=files)
            self.assertEqual(again.meshes[0].positions.tolist(), [[0, 0, 0], [2, 0, 0], [0, 3, 0]])
        self.assertTrue(scene.export(impaws.Format.STL, ascii=True)["scene.stl"].startswith(b"solid"))
        with self.assertRaises(impaws.ImpawsError) as caught:
            scene.export(impaws.Format.FBX)
        self.assertEqual(caught.exception.status, impaws.Status.UNSUPPORTED)

        model = impaws.load(ROOT / "examples/models/character.glb")
        with self.assertWarns(UserWarning):
            model.export(impaws.Format.STL)
        with tempfile.TemporaryDirectory() as folder, warnings.catch_warnings():
            warnings.simplefilter("error")
            path = Path(folder, "\u00e9.glb")
            model.save(path)
            self.assertEqual(len(impaws.load(path).clips), len(model.clips))
            with self.assertRaises(impaws.ImpawsError) as caught:
                model.save(Path(folder, "none", "a.glb"))
            self.assertEqual(caught.exception.status, impaws.Status.IO_ERROR)


if __name__ == "__main__":
    unittest.main()
