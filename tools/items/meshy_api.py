"""Minimal Meshy REST client for the item pilot (multi-image to 3D).

The API key is read from the Windows Credential Manager generic entry
``mattekar-meshy-api`` (add it from a terminal with
``cmdkey /generic:mattekar-meshy-api /user:meshy /pass``, which prompts for the key).
It is never printed, logged or passed on a command line.
"""
import base64
import ctypes
import ctypes.wintypes as wt
import json
import os
import sys
import time
import urllib.request

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'ue', 'Tools'))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'stack'))
from credential_store import vault_lock  # noqa: E402
from manifest_io import write_json_atomic  # noqa: E402

API = 'https://api.meshy.ai/openapi/v1'
TARGET = 'mattekar-meshy-api'


class _Credential(ctypes.Structure):
    _fields_ = [('Flags', wt.DWORD), ('Type', wt.DWORD), ('TargetName', wt.LPWSTR), ('Comment', wt.LPWSTR),
                ('LastWritten', wt.FILETIME), ('CredentialBlobSize', wt.DWORD),
                ('CredentialBlob', ctypes.POINTER(ctypes.c_char)), ('Persist', wt.DWORD),
                ('AttributeCount', wt.DWORD), ('Attributes', ctypes.c_void_p), ('TargetAlias', wt.LPWSTR),
                ('UserName', wt.LPWSTR)]


def _key():
    advapi = ctypes.WinDLL('advapi32', use_last_error=True)
    pointer = ctypes.POINTER(_Credential)()
    with vault_lock():
        found = advapi.CredReadW(TARGET, 1, 0, ctypes.byref(pointer))
    if not found:
        raise SystemExit(f'No Meshy API key: add one from a terminal with '
                         f'"cmdkey /generic:{TARGET} /user:meshy /pass"')
    try:
        blob = ctypes.string_at(pointer.contents.CredentialBlob, pointer.contents.CredentialBlobSize)
        # cmdkey stores UTF-16LE; tolerate a UTF-8 blob written by other tools.
        text = blob.decode('utf-16-le') if len(blob) % 2 == 0 and b'\x00' in blob else blob.decode('utf-8')
        return text.strip()
    finally:
        advapi.CredFree(pointer)


def _request(method, path, body=None):
    request = urllib.request.Request(API + path, method=method,
                                     data=json.dumps(body).encode() if body is not None else None,
                                     headers={'Authorization': 'Bearer ' + _key(), 'Content-Type': 'application/json'})
    with urllib.request.urlopen(request, timeout=120) as response:
        return json.loads(response.read())


def _data_uri(path):
    path = str(path)
    suffix = os.path.splitext(path)[1].lower()
    mime = {'.png': 'image/png', '.jpg': 'image/jpeg', '.jpeg': 'image/jpeg', '.webp': 'image/webp',
            '.glb': 'model/gltf-binary'}.get(suffix, 'application/octet-stream')
    with open(path, 'rb') as handle:
        return f'data:{mime};base64,' + base64.b64encode(handle.read()).decode()


def create(images, texture_prompt=None, model='latest'):
    # The first image is Meshy's main view. No remesh: the fit decimates and bakes from the full mesh, so
    # Meshy's own remesh only throws detail away first (Meshy recommends it off for its top model too).
    # 4k textures cost the same credits as 2k.
    body = {'image_urls': [_data_uri(p) for p in images], 'ai_model': model, 'should_remesh': False,
            'should_texture': True, 'enable_pbr': True, 'texture_resolution': '4k', 'image_enhancement': True,
            'remove_lighting': True, 'target_formats': ['glb'], 'multi_view_thumbnails': True}
    if texture_prompt:
        body['texture_prompt'] = texture_prompt[:800]
    return _request('POST', '/multi-image-to-3d', body)['result']


def create_mesh(images, model='latest'):
    """An untextured mesh (20 credits): the first step of mesh, remesh, then texture (#4194)."""
    body = {'image_urls': [_data_uri(p) for p in images], 'ai_model': model, 'should_remesh': False,
            'should_texture': False, 'image_enhancement': True, 'target_formats': ['glb']}
    return _request('POST', '/multi-image-to-3d', body)['result']


def remesh(task_id, target_polycount):
    """Meshy's remesh of a finished task to target_polycount triangles (5 credits)."""
    body = {'input_task_id': task_id, 'target_polycount': target_polycount, 'topology': 'triangle',
            'target_formats': ['glb']}
    return _request('POST', '/remesh', body)['result']


def retexture(task_id, style_image):
    """Meshy textures a finished task's mesh from style_image with a fresh UV layout of its own (10 credits): on a
    remeshed mesh that layout is a few hundred large islands, where the fit's own unwrap of a decimated Meshy
    surface breaks into thousands of slivers."""
    body = {'input_task_id': task_id, 'image_style_url': _data_uri(style_image), 'ai_model': 'latest',
            'enable_original_uv': False, 'enable_pbr': True, 'texture_resolution': '4k', 'target_formats': ['glb']}
    return _request('POST', '/retexture', body)['result']


def retexture_model(model_path, style_image):
    """Meshy textures an uploaded model from style_image, keeping the model's own UV layout (10 credits): the new
    maps line up with everything already built on that model, so a creature variant is a new finish on the same
    mesh, rig and fit."""
    body = {'model_url': _data_uri(model_path), 'image_style_url': _data_uri(style_image), 'ai_model': 'latest',
            'enable_original_uv': True, 'enable_pbr': True, 'texture_resolution': '4k', 'target_formats': ['glb']}
    return _request('POST', '/retexture', body)['result']


def get(task_id, kind='multi-image-to-3d'):
    """A task: the API's own runs are multi-image-to-3d; the workspace's generations read as image-to-3d."""
    return _request('GET', f'/{kind}/{task_id}')


def wait(task_id, poll=15, timeout=1800, kind='multi-image-to-3d'):
    start = time.time()
    while True:
        task = get(task_id, kind)
        if task['status'] in ('SUCCEEDED', 'FAILED', 'CANCELED') or time.time() - start > timeout:
            return task
        time.sleep(poll)


def textured_low(images, target_polycount):
    """The reviewer's Meshy order: an untextured mesh, Meshy's remesh of it to the fit's detail budget, then Meshy
    textures the remeshed mesh (35 credits). Returns the finished retexture task and the three task ids; raises on
    a failed step."""
    steps = {}
    for kind, start in (('multi-image-to-3d', lambda: create_mesh(images)),
                        ('remesh', lambda: remesh(steps['multi-image-to-3d'], target_polycount)),
                        ('retexture', lambda: retexture(steps['remesh'], images[0]))):
        steps[kind] = start()
        task = wait(steps[kind], kind=kind)
        if task['status'] != 'SUCCEEDED':
            raise RuntimeError(f"Meshy {kind} {task['status']}: {task.get('task_error')}")
    return task, {'mesh': steps['multi-image-to-3d'], 'remesh': steps['remesh'], 'retexture': steps['retexture']}


def download(task, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    # thumbnail_url is always there; the four views in thumbnail_urls depend on multi_view_thumbnails.
    files = {'model.glb': task['model_urls'].get('glb'), 'thumb.png': task.get('thumbnail_url')}
    for entry in task.get('texture_urls') or []:
        for name, url in entry.items():
            files[f'{name}.png'] = url
    for name, url in (task.get('thumbnail_urls') or {}).items():
        files[f'thumb_{name}.png'] = url
    for name, url in files.items():
        if url and url.startswith('https://'):
            urllib.request.urlretrieve(url, os.path.join(out_dir, name))
    meta = {k: task.get(k) for k in ('id', 'status', 'consumed_credits', 'created_at', 'finished_at', 'task_error')}
    write_json_atomic(os.path.join(out_dir, 'task.json'), meta, indent=1, encoding='utf-8')
    return meta


if __name__ == '__main__':
    command = sys.argv[1]
    if command == 'check':
        _key()
        print('Meshy key present')
    elif command == 'run':
        out, images = sys.argv[2], sys.argv[3:]
        task_id = create(images)
        print('task', task_id, flush=True)
        print(json.dumps(download(wait(task_id), out)))
