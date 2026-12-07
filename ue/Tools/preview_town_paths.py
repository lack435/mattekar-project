"""Show the generated town footpath network in PIE as collisionless ribbons (issue #1325).

Run `py -m tools.biome.town_paths holtburg` first; this reads its network.json and draws
approach routes (orange), shortcuts (yellow), door thresholds (white) and landmark
destinations (magenta) a few centimetres above the source terrain. Transient and
unsaved; run again to refresh, `clear` to remove.
"""
import json
import math
import sys
from pathlib import Path
import unreal

ROOT = Path(__file__).resolve().parents[2]
TAG = 'MattekarTownPathsPreview'
LIFT_CM = 40
CURTAIN_CM = 60
WIDTHS = {'approach': 70, 'shortcut': 45}
COLORS = {'approach': (1.0, .42, .08), 'shortcut': (1.0, .85, .15),
          'door': (1.0, 1.0, 1.0), 'landmark': (.9, .15, .8)}


# The engine's unlit vertex-colour debug material: nothing to generate or compile, and a
# freshly authored material was verified to render black inside PIE until its shaders land.
OVERLAY_MATERIAL = '/Engine/EngineDebugMaterials/VertexColorMaterial'


def quad(corners, color, vertices, triangles, colors, uvs):
    base = len(vertices)
    for x, y, z in corners:
        vertices.append(unreal.Vector(x, y, z))
        colors.append(unreal.LinearColor(*color, 1.0))
        uvs.append(unreal.Vector2D(0, 0))
    triangles += [base, base + 2, base + 1, base + 1, base + 2, base + 3]


def ribbon(points, width, color, vertices, triangles, colors, uvs, on_road=None):
    """A flat strip along a polyline plus a standing curtain on its off-road part, so the
    wear-relevant ground reads from the grazing canonical camera angles through knee-high
    grass while the stretches that merely follow a road stay quiet."""
    for index in range(len(points) - 1):
        (ax, ay, az), (bx, by, bz) = points[index], points[index + 1]
        dx, dy = bx - ax, by - ay
        length = math.hypot(dx, dy)
        if length < 1e-3:
            continue
        nx, ny = -dy / length * width * .5, dx / length * width * .5
        quad(((ax + nx, ay + ny, az), (ax - nx, ay - ny, az), (bx + nx, by + ny, bz),
              (bx - nx, by - ny, bz)), color, vertices, triangles, colors, uvs)
        if on_road is None or not (on_road[index] and on_road[index + 1]):
            quad(((ax, ay, az), (ax, ay, az + CURTAIN_CM), (bx, by, bz), (bx, by, bz + CURTAIN_CM)),
                 color, vertices, triangles, colors, uvs)


def marker(x, y, z, size, color, vertices, triangles, colors, uvs):
    ribbon([(x - size, y, z), (x + size, y, z)], size * 2, color, vertices, triangles, colors, uvs)
    ribbon([(x, y - size, z), (x, y + size, z)], size * 2, color, vertices, triangles, colors, uvs)


def to_ue(word, x, y, z, origin):
    return (((word >> 8) * 19200 + x) - origin.x, -((word & 0xFF) * 19200 + y) - origin.y,
            z + LIFT_CM - origin.z)


def clear(world):
    for actor in unreal.GameplayStatics.get_all_actors_with_tag(world, TAG):
        actor.destroy_actor()


def show(world, town='holtburg'):
    clear(world)
    network = json.loads((ROOT / 'ue/Saved/TownPaths' / town / 'network.json').read_text('ascii'))
    word = int(network['word'], 16)
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    vertices, triangles, colors, uvs = [], [], [], []
    for route in network['routes']:
        points = [to_ue(word, x, y, z, origin) for x, y, z, _road in route['points']]
        ribbon(points, WIDTHS[route['kind']], COLORS[route['kind']], vertices, triangles, colors, uvs,
               on_road=[road for _x, _y, _z, road in route['points']])
    for destination in network['destinations']:
        x, y, z = to_ue(word, destination['x'], destination['y'], destination['z'], origin)
        kind = 'door' if destination['kind'] in ('door', 'attended_door') else 'landmark'
        marker(x, y, z, 45, COLORS[kind], vertices, triangles, colors, uvs)
    material = unreal.load_asset(OVERLAY_MATERIAL)
    if not material:
        raise RuntimeError('Engine vertex colour debug material is unavailable')
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(vertices, triangles, colors, uvs, material, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Could not build the town paths overlay mesh')
    component = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, [unreal.Transform()])
    component.get_owner().tags = [TAG]
    component.set_material(0, material)
    component.set_editor_property('cast_shadow', False)
    assert component.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
    unreal.log('TOWN_PATHS_VISIBLE routes=%d destinations=%d vertices=%d collisionless=1'
               % (len(network['routes']), len(network['destinations']), len(vertices)))


if __name__ == '__main__':
    game_world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not game_world:
        raise RuntimeError('Start PIE before showing the town paths overlay')
    if 'clear' in sys.argv[1:]:
        clear(game_world)
    else:
        show(game_world, sys.argv[1] if len(sys.argv) > 1 else 'holtburg')
