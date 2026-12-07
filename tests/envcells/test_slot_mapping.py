"""Envcell material-slot mapping conformance (portable; stdlib unittest, no DATs/engine).

Guards the dungeon-tileset regression fixed in the name-keyed retexture change: datpipe bakes one
material slot per surface class into each shape mesh, named "surface_0x{repId:X8}", and records
envcell_shapes.json as { shape: { slot-name -> surface index } }. At spawn the UE runtime
(AcWorldStreamer::ApplyEnvCellSurfaces) finds each mesh slot BY NAME and retextures it to the shared
MIC for cell.Surfaces[index].

The bug this replaces: the runtime keyed slots by POSITION (slot j == glTF primitive j). UE Interchange
does NOT preserve glTF primitive order -- it sorts the imported StaticMaterials array alphabetically by
material name -- so a positional map mistextured every shape whose representative ids were not already
ascending (2,455 of 3,144 world shapes, measured). "Random textures instead of authored ones."

These tests model BOTH mapping algorithms in Python and prove:
  * the name-keyed mapping is INVARIANT under any slot ordering the importer might pick (primitive,
    alphabetical, reversed, rotated) -- i.e. it is correct no matter what Interchange does; and
  * the old positional mapping DIVERGES under alphabetical ordering for the reorder shapes -- i.e. this
    test actually has teeth and would have caught the regression.

The mapping logic mirrors AcWorldStreamerEnvCells.cpp; keep them in lockstep.
"""

import json
import os
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(_HERE, "slot_fixture.json")

# A synthetic per-cell Surfaces list: distinct sentinel ids so any mis-mapping is visible. Index i
# resolves to a unique value; the runtime would resolve each to /Game/.../surface_0x{id}.
def cell_surfaces(n):
    return [0x0DA70000 | i for i in range(n)]


def apply_by_name(name_to_index, ue_slot_names, surfaces):
    """NEW runtime (order-independent): for each (slot-name -> surface index), find the mesh slot by
    name and assign it surfaces[index]. Returns {ue_slot_index -> assigned surface id}. Mirrors
    ApplyEnvCellSurfaces' GetMaterialIndex(name) loop."""
    pos = {name: j for j, name in enumerate(ue_slot_names)}
    out = {}
    for name, idx in name_to_index.items():
        j = pos.get(name)
        if j is None:
            continue  # mesh has no such slot -> baked material kept
        if 0 <= idx < len(surfaces):
            out[j] = surfaces[idx]
    return out


def apply_by_index(primitive_index_array, ue_slot_names, surfaces):
    """OLD runtime (buggy): trust that UE slot j == glTF primitive j, so slot j gets
    surfaces[primitive_index_array[j]]. primitive_index_array is envcell_shapes.json's former
    primitive-order index list. Returns {ue_slot_index -> assigned surface id}."""
    out = {}
    n = min(len(primitive_index_array), len(ue_slot_names))
    for j in range(n):
        idx = primitive_index_array[j]
        if 0 <= idx < len(surfaces):
            out[j] = surfaces[idx]
    return out


def orderings(primitive_names):
    """Slot orders an importer might produce. 'alphabetical' is what UE Interchange actually does."""
    return {
        "primitive": list(primitive_names),
        "alphabetical": sorted(primitive_names),
        "reversed": list(reversed(primitive_names)),
        "rotated": primitive_names[1:] + primitive_names[:1] if primitive_names else [],
    }


class SlotMappingFixtureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(FIXTURE) as f:
            cls.shapes = json.load(f)["shapes"]
        assert cls.shapes, "empty fixture"

    def _expected_by_name(self, name_to_index, surfaces):
        # Ground truth: the mesh slot carrying material `name` must show surfaces[name_to_index[name]].
        return {name: surfaces[idx] for name, idx in name_to_index.items()}

    def test_fixture_wellformed(self):
        reorder = 0
        for shape, rec in self.shapes.items():
            names = rec["primitive_order"]
            nmap = rec["name_to_index"]
            self.assertEqual(len(names), len(set(names)),
                             f"{shape}: material names must be unique (name-keying requires it)")
            self.assertEqual(set(names), set(nmap.keys()),
                             f"{shape}: name_to_index keys must equal the glTF material set")
            for name, idx in nmap.items():
                self.assertIsInstance(idx, int)
                self.assertGreaterEqual(idx, 0, f"{shape}/{name}: negative surface index")
            if sorted(names) != names:
                reorder += 1
        # The fixture must actually exercise the hazard, else the invariance test is vacuous.
        self.assertGreaterEqual(reorder, 5,
                                "fixture must contain shapes whose primitive order != alphabetical")

    def test_name_keyed_mapping_is_order_invariant(self):
        """The name-keyed runtime yields the AUTHORED surface per slot under every importer ordering."""
        for shape, rec in self.shapes.items():
            names = rec["primitive_order"]
            nmap = rec["name_to_index"]
            surfaces = cell_surfaces(max(nmap.values()) + 1)
            expected = self._expected_by_name(nmap, surfaces)
            for label, ue_slots in orderings(names).items():
                assigned = apply_by_name(nmap, ue_slots, surfaces)
                # Re-key the {slot-index -> surface} result back to {material-name -> surface}.
                by_name = {ue_slots[j]: s for j, s in assigned.items()}
                self.assertEqual(by_name, expected,
                                 f"{shape} [{label}]: name-keyed mapping mistextured a slot")

    def test_positional_mapping_regresses_under_alphabetical(self):
        """The OLD positional map must diverge from the authored result under alphabetical ordering for
        every reorder shape -- proving this suite catches the regression (and that under primitive
        order the old map happened to be correct, which is why the bug hid)."""
        checked = 0
        for shape, rec in self.shapes.items():
            names = rec["primitive_order"]
            nmap = rec["name_to_index"]
            if sorted(names) == names:
                continue  # ascending shapes were never affected
            checked += 1
            surfaces = cell_surfaces(max(nmap.values()) + 1)
            expected = self._expected_by_name(nmap, surfaces)
            prim_index_array = [nmap[n] for n in names]  # former envcell_shapes.json format

            # Under primitive order the old map is correct (bug latent)...
            ok = apply_by_index(prim_index_array, names, surfaces)
            self.assertEqual({names[j]: s for j, s in ok.items()}, expected,
                             f"{shape}: sanity -- old map should match under primitive order")

            # ...but under the importer's real alphabetical order it mistextures.
            alpha = sorted(names)
            bad = apply_by_index(prim_index_array, alpha, surfaces)
            self.assertNotEqual({alpha[j]: s for j, s in bad.items()}, expected,
                                f"{shape}: old positional map should regress under alphabetical order")
        self.assertGreater(checked, 0, "no reorder shapes exercised")


if __name__ == "__main__":
    unittest.main()
