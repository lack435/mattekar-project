"""Restore the saved comparison camera after returning the player to the tavern.

Console: py <repo>/ue/Tools/restore_holtburg_tavern_view.py
Release: py <repo>/ue/Tools/restore_holtburg_tavern_view.py release
Player teleport command is in docs/art-bookmarks/holtburg-tavern.json.
"""
import json
from pathlib import Path
import sys
import unreal

w = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
if not w:
    raise RuntimeError('Start PIE and return the player to the tavern first')
pc = unreal.GameplayStatics.get_player_controller(w, 0)
old = getattr(unreal, '_tavern_bookmark_camera', None)
if old:
    if unreal.SystemLibrary.is_valid(old['previous']):
        pc.set_view_target_with_blend(old['previous'], 0)
    if unreal.SystemLibrary.is_valid(old['camera']):
        old['camera'].destroy_actor()
    unreal._tavern_bookmark_camera = None
if len(sys.argv) < 2 or sys.argv[1] != 'release':
    data = json.loads((Path(__file__).resolve().parents[2] / 'docs/art-bookmarks/holtburg-tavern.json').read_text())
    origin = unreal.GameplayStatics.get_world_origin_location(w)
    x, y, z = data['camera_absolute_cm']
    pitch, yaw, roll = data['rotation_pitch_yaw_roll']
    transform = unreal.Transform(location=unreal.Vector(x-origin.x, y-origin.y, z-origin.z),
                                 rotation=unreal.Rotator(pitch=pitch, yaw=yaw, roll=roll))
    camera = unreal.AcHoltburgPreviewLibrary.create_closeup_camera(w, transform)
    component = camera.get_component_by_class(unreal.CameraComponent)
    component.set_field_of_view(data['fov_degrees'])
    unreal._tavern_bookmark_camera = dict(camera=camera, previous=pc.get_view_target())
    pc.set_view_target_with_blend(camera, 0)
    print('TAVERN_BOOKMARK_CAMERA_RESTORED')
