"""The two equal-sized hall cells must use their owning module's room family."""
from pathlib import Path
import runpy
import sys
from types import ModuleType, SimpleNamespace
import unittest
from unittest.mock import patch


class RoomSelectionTests(unittest.TestCase):
    def test_equal_bounds_do_not_put_a_ceiling_across_the_open_hall(self):
        modules = {name: ModuleType(name) for name in (
            'unreal', 'art_preview_session', 'import_trader_shack', 'preview_sanctuary_watchtower')}
        modules['art_preview_session'].__dict__.update(Session=object, TAG='preview', world=None, xyz=lambda value: value)
        modules['import_trader_shack'].create_mesh = None
        modules['preview_sanctuary_watchtower'].batches = None
        path = Path(__file__).resolve().parents[2]/'ue/Tools/preview_sanctuary_stepped_fortress.py'
        previous_path = list(sys.path)
        try:
            with patch.dict(sys.modules, modules):
                preview = runpy.run_path(str(path))
        finally:
            sys.path[:] = previous_path
        bounds = [(-1200, -1200, 20), (1200, 1200, 1100)]
        slots = {'surface_0x080001F7': 0, 'surface_0x08000232': 1, 'surface_0x080006FB': 2}
        mesh = SimpleNamespace(get_editor_property=lambda name: [SimpleNamespace(material_slot_name=name) for name in slots])
        component = SimpleNamespace(static_mesh=mesh, get_local_bounds=lambda: bounds)
        shapes = {identity: {'bounds': bounds, 'slots': slots} for identity in ('05B70000', '05B50001')}
        select = preview['room_shape']
        self.assertEqual(select(component, shapes, '010034CA')[0], '05B50001')
        self.assertEqual(select(component, shapes, '010034D0')[0], '05B70000')


if __name__ == '__main__':
    unittest.main()
