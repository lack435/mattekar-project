import json
import math
from pathlib import Path
import tempfile
import unittest

from tools.biome import desert_corner_v1 as d
from tools.biome import production_v1 as p
from tools.biome import p2_catalog


class DesertKitAssetTests(unittest.TestCase):
    """The desert kits' rules and promoted assets (the world kits kit/desert-*; the basin's
    curated rows retired in ADR 0049 P4)."""

    def test_near_scenery_matches_the_disc_scan(self):
        # The per-mask dilation must answer exactly what the 17x17 disc scan answers,
        # including cells at the mask's edges and positions off the 128x128 grid.
        def scan(mask, x, y):
            mx, my, reach = x//150, y//150, d.NEAR_SCENERY_CELLS
            return any(mask & (1 << (sy*128+sx))
                       for sy in range(max(0,my-reach), min(128,my+reach+1))
                       for sx in range(max(0,mx-reach), min(128,mx+reach+1))
                       if (sx-mx)**2+(sy-my)**2 <= reach*reach)
        import random
        rng = random.Random(7)
        edge = (1 << 0) | (1 << 127) | (1 << (127*128)) | (1 << (127*128+127))
        sparse = sum(1 << rng.randrange(16384) for _ in range(12))
        positions = [(x*150+rng.randrange(150), y*150+rng.randrange(150))
                     for y in range(0, 128, 5) for x in range(0, 128, 3)]
        positions += [(0, 0), (19199, 19199), (-1, 5000), (19200, 300), (5000, 19350)]
        for mask in (edge, sparse, edge | sparse, 1 << (64*128+64)):
            for x, y in positions:
                self.assertEqual(d._near_scenery(mask, x, y), scan(mask, x, y), (hex(mask)[:12], x, y))
        self.assertFalse(d._near_scenery(0, 100, 100))

    def test_promoted_geometry_fits_its_clearance_and_is_in_the_catalog(self):
        root=Path(__file__).resolve().parents[2]/"ue/SourceArt/Mattekar/Rendition/Biome/R3/DesertCorner"
        records,_=p2_catalog.build_specs()
        for i,key in enumerate(d.SPECIES[:4]):
            asset=key.split("/")[1]
            path=root/f"{asset}.mesh.json"
            mesh=json.loads(path.read_text())
            provenance=json.loads((root/f"{asset}.provenance.json").read_text())
            radius=max((math.hypot(x,y) if i<2 else math.sqrt(x*x+y*y+z*z))*100
                       for x,y,z in mesh["vertices"])
            motion=5 if i<2 else 6 if i==2 else 0
            self.assertLessEqual(radius*.90+motion,d.RADII_CM[i]*.90)
            expected=p2_catalog._record("biome-dressing-remastered-"+asset,
                p2_catalog._key("biome-remastered-"+asset),p2_catalog.catalog.Rendition.REMASTERED,
                p2_catalog.REMASTERED_BUNDLE_KEY,
                ("BiomeHerb"+asset[5:].title()+"MeshV1") if i<2 else
                ("BiomeDesertWindGrassMeshV1" if i==2 else "BiomeDesertMineralFragmentsMeshV1"),
                "/Script/Engine.StaticMesh",
                "/Game/Mattekar/Rendition/Biome/P2/"+provenance["blender"]["object"]+"."+provenance["blender"]["object"],
                p2_catalog.REMASTERED_RECIPE_ID,1)
            self.assertIn(expected.core_id(),{record.core_id() for record in records})

    def test_provider_output_publishes_bindings(self):
        # Test write_output's provider branch without enabling every art study.
        from tools.harness.test_biome_production_v1 import BiomeProductionV1Tests
        fixture = BiomeProductionV1Tests()
        with tempfile.TemporaryDirectory() as tmp:
            source = fixture.write_source(tmp)
            water = fixture.write_water(tmp)
            output = Path(tmp) / "output"
            with fixture.source_patch(source):
                report = p.write_output(source, water, output, provider_inputs=True)
            bindings = json.loads((output / report["species_bindings"]["path"]).read_text())
            self.assertEqual(report["species_bindings"]["count"], len(bindings["records"]))
            self.assertTrue(bindings["records"])
            self.assertTrue(all((output / row["path"]).is_file()
                                for row in report["artifacts"].values()))

    def test_broad_strokes_fit_their_clearance_and_are_in_the_catalog(self):
        root=Path(__file__).resolve().parents[2]/"ue/SourceArt/Mattekar/Rendition/Biome/R3/DesertBroadStrokes"
        records,_=p2_catalog.build_specs()
        for i,key in enumerate(d.SPECIES[4:11],4):
            asset=key.split("/")[1]
            payload=root/f"{asset}.mesh.json"
            mesh=json.loads(payload.read_text())
            provenance=json.loads((root/f"{asset}.provenance.json").read_text())
            radius=max((math.hypot(x,y) if i in d.UPRIGHT_INDICES else math.sqrt(x*x+y*y+z*z))*100
                       for x,y,z in mesh["vertices"])
            motion=6 if i in (4,5,6) else 0
            self.assertLessEqual(radius*.90+motion,d.RADII_CM[i]*.90)
            name=provenance["blender"]["object"]
            expected=p2_catalog._record("biome-dressing-remastered-"+asset,
                p2_catalog._key("biome-remastered-"+asset),p2_catalog.catalog.Rendition.REMASTERED,
                p2_catalog.REMASTERED_BUNDLE_KEY,"Biome"+name[3:]+"MeshV1","/Script/Engine.StaticMesh",
                f"/Game/Mattekar/Rendition/Biome/P2/{name}.{name}",p2_catalog.REMASTERED_RECIPE_ID,1)
            self.assertIn(expected.core_id(),{record.core_id() for record in records})


    def test_understory_fits_its_clearance_and_is_in_the_catalog(self):
        root=Path(__file__).resolve().parents[2]/"ue/SourceArt/Mattekar/Rendition/Biome/R3/DesertUnderstory"
        records,_=p2_catalog.build_specs()
        for i,key in enumerate(d.SPECIES[11:],11):
            asset=key.split("/")[1]
            payload=root/f"{asset}.mesh.json"
            mesh=json.loads(payload.read_text())
            provenance=json.loads((root/f"{asset}.provenance.json").read_text())
            radius=max((math.hypot(x,y) if i in d.UPRIGHT_INDICES else math.sqrt(x*x+y*y+z*z))*100
                       for x,y,z in mesh["vertices"])
            motion=4 if i in (11,13) else 2 if i==12 else 0
            self.assertLessEqual(radius*.90+motion,d.RADII_CM[i]*.90)
            name=provenance["blender"]["object"]
            expected=p2_catalog._record("biome-dressing-remastered-"+asset,
                p2_catalog._key("biome-remastered-"+asset),p2_catalog.catalog.Rendition.REMASTERED,
                p2_catalog.REMASTERED_BUNDLE_KEY,"Biome"+name[3:]+"MeshV1","/Script/Engine.StaticMesh",
                f"/Game/Mattekar/Rendition/Biome/P2/{name}.{name}",p2_catalog.REMASTERED_RECIPE_ID,1)
            self.assertIn(expected.core_id(),{record.core_id() for record in records})




if __name__ == "__main__":
    unittest.main()
