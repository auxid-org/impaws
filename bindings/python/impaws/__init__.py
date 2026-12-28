# Impaws: Modern Asset Importer Library
#
# Copyright (C) 2026 I-A-S (ias@iasoft.dev)
# Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
#
# This source code is licensed under the Apache License, Version 2.0.
# A copy of this license is included in the LICENSE file at the root of this project,
# and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
"""Imports 3D models: glTF, FBX, OBJ, PLY and STL.

    import impaws

    scene = impaws.load("model.glb")
    for mesh in scene.meshes:
        print(mesh.name, mesh.vertex_count, len(mesh.indices))

Arrays are read-only memoryviews of the memory of the library, without a copy. `numpy.asarray(mesh.positions)` makes an
array of numpy of one, also without a copy. The scene stays in memory as long as anything of it is used.
"""

from ._records import *  # noqa: F403
from ._scene import DecodedImage, ImpawsError, Limits, ReportEntry, Scene, load, parse, version

__version__ = version()
