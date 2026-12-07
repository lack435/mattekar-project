"""The review page for a prop batch: each prop's retail model and current placed prop in 3D (drag to turn, wheel
to zoom, the two turn together) beside its concept and earlier versions, with an OK / Needs change / note per prop.
Submit appends a round to out/props/review/<batch>-feedback.json.

    py -m tools.props.pipeline review <manifest.json>      # then open the printed http://127.0.0.1:<port>/
    py -m tools.props.pipeline feedback <manifest.json> --after N --wait

The page re-reads the manifest every few seconds, so a refine shows up as a new revision without a reload. It
serves retail models from out/props/, so it listens on 127.0.0.1 only and answers only requests addressed to it
there (retail data never leaves the machine). The 3D view loads three.js from a CDN; the retail model it draws is
served by this server only. The feedback file is the hand-off to the agent, kept as rounds
({"rounds": [{"round", "submitted", "props"}]}); each entry is the verdict ('ok' or 'change'), the note, an
earlier version picked (a concepts/ path) and the revision seen.
"""
import io
import json
import re
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler
from pathlib import Path

from PIL import Image

from tools.exclusive_http import ExclusiveHTTPServer
from tools.props import pipeline

PAGE = Path(__file__).with_name('review.html')
VERDICTS = ('ok', 'change')
TILE_EDGE = 640
THUMB_EDGE = 72
FULL_EDGE = 1536
_LIMIT = 256 * 1024
_FEEDBACK_LOCK = threading.Lock()
_NAME = re.compile(r'[A-Za-z0-9][\w-]*')
_KEY = r'([a-z0-9][a-z0-9-]*)'
_RETAIL_PATH = re.compile(rf'/retail/{_KEY}/((?:textures/)?[\w.-]+\.(?:gltf|bin|png))')
_PLACED_PATH = re.compile(rf'/placed/{_KEY}\.json')
_RENDER_PATH = re.compile(rf'/render/{_KEY}/((?:retail|placed)_(?:front|left|threequarter|top))\.png')
_CONCEPT_PATH = re.compile(rf'/concept/{_KEY}(/full)?')
_VERSION_PATH = re.compile(rf'/version/{_KEY}/(concepts/[\w.-]+\.png)(/full)?')
_TYPES = {'.gltf': 'model/gltf+json', '.bin': 'application/octet-stream', '.png': 'image/png',
          '.json': 'application/json'}


class StaleRevision(Exception):
    """A concept was asked for at a revision the prop has since moved past."""


def feedback_path(manifest):
    if not _NAME.fullmatch(manifest['name']):
        raise ValueError(f"batch name {manifest['name']!r} cannot name a feedback file")
    return pipeline.REVIEW / f"{manifest['name']}-feedback.json"


def stamp(path):
    status = path.stat()
    return f'{status.st_mtime_ns:x}-{status.st_size:x}'


def versions(folder, key, current=''):
    """The prop's concept files, oldest first."""
    found = set((folder / 'concepts').glob(f'{key}-v*.png'))
    if current and (folder / current).is_file():
        found.add(folder / current)
    return [path.relative_to(folder).as_posix() for path in sorted(found, key=lambda path: path.stat().st_mtime_ns)]


def state(manifest_path):
    manifest = pipeline.load(manifest_path)
    folder = pipeline.folder(manifest_path)
    props = []
    for prop in manifest['props']:
        concept = folder / prop['concept'] if prop.get('concept') else None
        props.append({'key': prop['key'], 'name': prop['name'], 'setup': prop['setup'],
                      'placed': bool(prop.get('placed')), 'description': prop.get('description', ''),
                      'notes': prop.get('notes', ''), 'accepted': bool(prop.get('accepted')),
                      'concept': prop.get('concept', ''), 'review': prop.get('review', ''),
                      'gold': bool(manifest.get('gold')) and manifest.get('gold') == prop.get('concept'),
                      'retail': (pipeline.retail_dir(prop) / f"setup_{prop['setup']}.gltf").is_file(),
                      'stamp': stamp(concept) if concept and concept.is_file() else '',
                      'versions': versions(folder, prop['key'], prop.get('concept', ''))})
    return {'batch': manifest['name'], 'style': manifest.get('style', ''), 'props': props,
            'feedback': latest_feedback(feedback_path(manifest))}


def _read_feedback(path):
    return json.loads(path.read_text(encoding='utf-8')) if path.is_file() else None


def latest_feedback(path):
    """Each prop's most recent submitted entry, with the round it came in."""
    latest = {}
    for submitted in (_read_feedback(path) or {}).get('rounds', []):
        for entry in submitted['props']:
            latest[entry['key']] = dict(entry, round=submitted['round'])
    return list(latest.values())


def save_feedback(manifest_path, body):
    """Validate a submission and append it as the next round; returns the round."""
    with _FEEDBACK_LOCK:
        manifest = pipeline.load(manifest_path)
        folder = pipeline.folder(manifest_path)
        entries = []
        for entry in body.get('props', []):
            key = str(entry.get('key', ''))
            prop = next((row for row in manifest['props'] if row['key'] == key), None)
            if prop is None:
                raise ValueError(f'{key} is not in the batch')
            verdict, note = entry.get('verdict'), str(entry.get('note', '')).strip()
            version = entry.get('version') or ''
            if verdict not in VERDICTS:
                raise ValueError(f"{key}: verdict must be one of {', '.join(VERDICTS)}")
            if verdict == 'change' and not (note or version):
                raise ValueError(f'{key}: a change needs a note or an earlier version')
            if verdict == 'ok' and not prop.get('concept'):
                raise ValueError(f'{key}: has no concept yet')
            if version and version not in versions(folder, key, prop.get('concept', '')):
                raise ValueError(f'{key}: {version} is not one of its versions')
            entries.append({'key': key, 'name': prop['name'], 'verdict': verdict, 'note': note,
                            'version': version, 'seen': str(entry.get('seen', ''))})
        if not entries:
            raise ValueError('nothing to submit: mark a prop ok or describe a change')
        path = feedback_path(manifest)
        record = _read_feedback(path) or {'batch': manifest['name'], 'rounds': []}
        submitted = {'round': len(record['rounds']) + 1, 'submitted': time.strftime('%Y-%m-%dT%H:%M:%S%z'),
                     'props': entries}
        record['rounds'].append(submitted)
        path.parent.mkdir(parents=True, exist_ok=True)
        pipeline.write_json_atomic(path, record, indent=1, encoding='utf-8', newline='\n', trailing_newline=True)
        return submitted


def _png(path, edge):
    image = Image.open(path).convert('RGBA')
    image.thumbnail((edge, edge), Image.LANCZOS)
    out = io.BytesIO()
    image.save(out, format='PNG')
    return out.getvalue()


def _inside(base, relative):
    """base/relative when it stays inside base, else FileNotFoundError."""
    path = (base / relative).resolve()
    if base.resolve() not in path.parents or not path.is_file():
        raise FileNotFoundError(relative)
    return path


class _Files:
    """The page's files, made on demand and kept per revision."""

    def __init__(self, manifest_path):
        self.manifest_path = manifest_path
        self.cache = {}
        self.lock = threading.Lock()

    def _remember(self, key, make):
        with self.lock:
            if key in self.cache:
                return self.cache[key]
        made = make()
        with self.lock:
            if len(self.cache) > 512:
                self.cache.clear()
            self.cache[key] = made
        return made

    def prop(self, key):
        return pipeline.find(pipeline.load(self.manifest_path), key)

    def retail(self, key, relative):
        return _inside(pipeline.retail_dir(self.prop(key)), relative)

    def placed(self, key):
        path = pipeline.placed_path(self.prop(key))
        if not path or not path.is_file():
            raise FileNotFoundError(f'{key} has no placed prop')
        return path

    def render(self, key, name):
        return _inside(pipeline.refs_dir(self.prop(key)), f'{name}.png')

    def concept(self, key, full, requested=''):
        prop = self.prop(key)
        if not prop.get('concept'):
            raise FileNotFoundError(f'{key} has no concept yet')
        path = pipeline.folder(self.manifest_path) / prop['concept']
        current = stamp(path)
        if requested and requested != current:
            raise StaleRevision(key)
        edge = FULL_EDGE if full else TILE_EDGE
        return self._remember((key, edge, current), lambda: _png(path, edge))

    def version(self, key, name, full):
        folder = pipeline.folder(self.manifest_path)
        if name not in versions(folder, key, self.prop(key).get('concept', '')):
            raise FileNotFoundError(name)
        path = folder / name
        edge = FULL_EDGE if full else THUMB_EDGE
        return self._remember((name, edge, stamp(path)), lambda: _png(path, edge))


class _Handler(BaseHTTPRequestHandler):
    server_version = 'PropReview'
    timeout = 30

    def log_message(self, format, *args):  # noqa: A002 -- the base class's signature
        pass

    def _addressed_to_us(self):
        """Only requests for this server by its loopback name: a page elsewhere (or a rebound DNS name) cannot
        read retail data or write feedback through the reviewer's browser."""
        port = self.server.server_address[1]
        if self.headers.get('Host', '') not in (f'127.0.0.1:{port}', f'localhost:{port}'):
            return False
        if self.headers.get('Sec-Fetch-Site', 'none') not in ('none', 'same-origin'):
            return False
        origin = self.headers.get('Origin')
        return origin is None or origin in (f'http://127.0.0.1:{port}', f'http://localhost:{port}')

    def _send(self, status, body, content_type, cache='no-store'):
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', cache)
        self.send_header('Cross-Origin-Resource-Policy', 'same-origin')
        self.send_header('X-Frame-Options', 'DENY')
        self.send_header('Content-Security-Policy', "frame-ancestors 'none'")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, status, value):
        self._send(status, json.dumps(value).encode('utf-8'), 'application/json')

    def _file(self, path):
        return self._send(200, path.read_bytes(), _TYPES.get(path.suffix.lower(), 'application/octet-stream'),
                          'max-age=300')

    def do_GET(self):  # noqa: N802 -- the base class's name
        if not self._addressed_to_us():
            return self._json(403, {'error': 'not addressed to this server'})
        url = urllib.parse.urlsplit(self.path)
        requested = urllib.parse.parse_qs(url.query).get('v', [''])[0]
        files = self.server.files
        try:
            if url.path == '/':
                return self._send(200, PAGE.read_bytes(), 'text/html; charset=utf-8')
            if url.path == '/state':
                return self._json(200, state(self.server.manifest_path))
            if match := _RETAIL_PATH.fullmatch(url.path):
                return self._file(files.retail(*match.groups()))
            if match := _PLACED_PATH.fullmatch(url.path):
                return self._file(files.placed(match.group(1)))
            if match := _RENDER_PATH.fullmatch(url.path):
                return self._file(files.render(*match.groups()))
            if match := _CONCEPT_PATH.fullmatch(url.path):
                return self._send(200, files.concept(match.group(1), bool(match.group(2)), requested), 'image/png',
                                  'max-age=86400' if requested else 'no-store')
            if match := _VERSION_PATH.fullmatch(url.path):
                return self._send(200, files.version(match.group(1), match.group(2), bool(match.group(3))),
                                  'image/png', 'max-age=86400')
        except StaleRevision as stale:
            return self._json(409, {'error': f'{stale} has a newer revision; refresh the state'})
        except (FileNotFoundError, ValueError, SystemExit) as error:
            return self._json(404, {'error': str(error)})
        return self._json(404, {'error': 'no such page'})

    def do_POST(self):  # noqa: N802
        declared = self.headers.get('Content-Length', '0')
        if not (declared.isascii() and declared.isdigit()) or int(declared) > _LIMIT:
            return self._json(413, {'error': 'bad or too large Content-Length'})
        # Read the body before any answer: closing a socket with bytes unread aborts it on Windows.
        body = self.rfile.read(int(declared))
        if not self._addressed_to_us() or self.path != '/feedback':
            return self._json(403, {'error': 'not addressed to this server'})
        if self.headers.get('Content-Type', '').split(';')[0].strip() != 'application/json':
            return self._json(415, {'error': 'send application/json'})
        try:
            record = save_feedback(self.server.manifest_path, json.loads(body or b'{}'))
        except (ValueError, json.JSONDecodeError, AttributeError, SystemExit) as error:
            return self._json(400, {'error': str(error)})
        print(f"feedback round {record['round']}: {len(record['props'])} props", flush=True)
        return self._json(200, record)


def make_server(manifest_path, port=0):
    """The review server on 127.0.0.1 (port 0 picks a free one); call serve_forever() on it."""
    feedback_path(pipeline.load(manifest_path))  # fail now on a bad manifest or batch name
    server = ExclusiveHTTPServer(('127.0.0.1', port), _Handler)
    server.daemon_threads = True
    server.manifest_path = manifest_path
    server.files = _Files(manifest_path)
    return server


def serve(manifest_path, port):
    try:
        server = make_server(manifest_path, port)
    except OSError as error:
        raise SystemExit(f'cannot listen on 127.0.0.1:{port} ({error}); pass --port 0 for a free port') from None
    manifest = pipeline.load(manifest_path)
    print(f"review page for {manifest['name']}: http://127.0.0.1:{server.server_address[1]}/", flush=True)
    print(f'feedback goes to {feedback_path(manifest)}', flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


def show_feedback(manifest_path, after, wait, interval=2.0):
    """Print the rounds submitted after round `after`, one line per prop; with wait, block until there is one.
    Run in the background, it is the agent's notification that the reviewer pressed Submit."""
    path = feedback_path(pipeline.load(manifest_path))
    while True:
        rounds = [submitted for submitted in (_read_feedback(path) or {}).get('rounds', [])
                  if submitted['round'] > after]
        if rounds or not wait:
            break
        time.sleep(interval)
    for submitted in rounds:
        print(f"round {submitted['round']} ({submitted['submitted']}):")
        for entry in submitted['props']:
            said = entry['note'] + (f" [use {entry['version']}]" if entry['version'] else '')
            print(f"  {entry['key']:<20} {entry['verdict']:<6}  {said}".rstrip())
    if not rounds:
        print(f'no round after {after} in {path}')
