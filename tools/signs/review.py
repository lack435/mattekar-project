"""The review page for a sign batch: each sign's retail art beside its remaster, its earlier versions, and an
OK / Needs change / note per sign. Submit appends a round to out/signs/review/<batch>-feedback.json.

    py -m tools.signs.pipeline review <manifest.json>      # then open the printed http://127.0.0.1:<port>/
    py -m tools.signs.pipeline feedback <manifest.json> --after N --wait

The page re-reads the manifest every few seconds, so a refine shows up as a new revision without a reload. It
serves retail art from out/signs/, so it listens on 127.0.0.1 only and answers only requests addressed to it
there (retail pixels never leave the machine). The feedback file is the hand-off to the agent, kept as rounds
({"rounds": [{"round", "submitted", "signs"}]}) so a second Submit loses nothing; each entry is the verdict
('ok' or 'change'), the note, an earlier version picked (a concepts/ path) and the revision seen.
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
from tools.signs import catalog, pipeline

PAGE = Path(__file__).with_name('review.html')
VERDICTS = ('ok', 'change')
TILE_EDGE = 420
THUMB_EDGE = 72
FULL_EDGE = 1024
_LIMIT = 256 * 1024
_FEEDBACK_LOCK = threading.Lock()
_NAME = re.compile(r'[A-Za-z0-9][\w-]*')
# A sign's key: a banner's Surface (0x08...) or a shop sign's face texture (0x05...).
_SURFACE = r'(0x0[58][0-9A-F]{6})'
_TILE_PATH = re.compile(rf'/tile/{_SURFACE}/(retail|remaster|retail-full|remaster-full)')
_VERSION_PATH = re.compile(rf'/version/{_SURFACE}/(concepts/[\w.-]+\.png)(/full)?')


class StaleRevision(Exception):
    """A tile was asked for at a revision the sign has since moved past."""


def feedback_path(manifest):
    if not _NAME.fullmatch(manifest['name']):
        raise ValueError(f"batch name {manifest['name']!r} cannot name a feedback file")
    return pipeline.REVIEW / f"{manifest['name']}-feedback.json"


def stamp(path):
    status = path.stat()
    return f'{status.st_mtime_ns:x}-{status.st_size:x}'


def versions(folder, surface, current=''):
    """The sign's concept files, oldest first (its own drafts plus the concept it currently uses)."""
    found = set((folder / 'concepts').glob(f'sign-{surface}*.png'))
    if current and (folder / current).is_file():
        found.add(folder / current)
    return [path.relative_to(folder).as_posix() for path in sorted(found, key=lambda path: path.stat().st_mtime_ns)]


def state(manifest_path):
    manifest = pipeline.load(manifest_path)
    folder = pipeline.folder(manifest_path)
    signs = []
    for sign in manifest['signs']:
        final = folder / sign['final'] if sign.get('final') else None
        signs.append({'surface': sign['surface'], 'town': sign['town'], 'culture': sign['culture'],
                      'subject': sign.get('subject', ''), 'lettering': sign.get('lettering', ''),
                      'accepted': bool(sign.get('accepted')), 'concept': sign.get('concept', ''),
                      'review': sign.get('review', ''),
                      'stamp': stamp(final) if final and final.is_file() else '',
                      'versions': versions(folder, sign['surface'], sign.get('concept', ''))})
    return {'batch': manifest['name'], 'signs': signs, 'feedback': latest_feedback(feedback_path(manifest))}


def _read_feedback(path):
    return json.loads(path.read_text(encoding='utf-8')) if path.is_file() else None


def latest_feedback(path):
    """Each sign's most recent submitted entry, with the round it came in."""
    latest = {}
    for submitted in (_read_feedback(path) or {}).get('rounds', []):
        for entry in submitted['signs']:
            latest[entry['surface']] = dict(entry, round=submitted['round'])
    return list(latest.values())


def save_feedback(manifest_path, body):
    """Validate a submission and append it as the next round; returns the round."""
    with _FEEDBACK_LOCK:
        manifest = pipeline.load(manifest_path)
        folder = pipeline.folder(manifest_path)
        entries = []
        for entry in body.get('signs', []):
            surface = catalog.hex_id(str(entry.get('surface', '0')))
            sign = next((row for row in manifest['signs'] if row['surface'] == surface), None)
            if sign is None:
                raise ValueError(f'{surface} is not in the batch')
            verdict, note = entry.get('verdict'), str(entry.get('note', '')).strip()
            version = entry.get('version') or ''
            if verdict not in VERDICTS:
                raise ValueError(f"{sign['town']}: verdict must be one of {', '.join(VERDICTS)}")
            if verdict == 'change' and not (note or version):
                raise ValueError(f"{sign['town']}: a change needs a note or an earlier version")
            if verdict == 'ok' and not sign.get('final'):
                raise ValueError(f"{sign['town']}: has no final yet")
            if version and version not in versions(folder, surface, sign.get('concept', '')):
                raise ValueError(f"{sign['town']}: {version} is not one of its versions")
            entries.append({'surface': surface, 'town': sign['town'], 'verdict': verdict, 'note': note,
                            'version': version, 'seen': str(entry.get('seen', ''))})
        if not entries:
            raise ValueError('nothing to submit: mark a sign ok or describe a change')
        path = feedback_path(manifest)
        record = _read_feedback(path) or {'batch': manifest['name'], 'rounds': []}
        submitted = {'round': len(record['rounds']) + 1, 'submitted': time.strftime('%Y-%m-%dT%H:%M:%S%z'),
                     'signs': entries}
        record['rounds'].append(submitted)
        path.parent.mkdir(parents=True, exist_ok=True)
        pipeline.write_json_atomic(path, record, indent=1, encoding='utf-8', newline='\n', trailing_newline=True)
        return submitted


def _png(image, edge):
    image = image.convert('RGB')
    image.thumbnail((edge, edge), Image.LANCZOS if max(image.size) > edge else Image.BICUBIC)
    if max(image.size) < edge:  # retail art is small: enlarge it smoothly to the same box as the remaster
        scale = edge / max(image.size)
        image = image.resize((round(image.width * scale), round(image.height * scale)), Image.BICUBIC)
    out = io.BytesIO()
    image.save(out, format='PNG')
    return out.getvalue()


class _Tiles:
    """The page's images, made on demand and kept per revision."""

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

    def tile(self, surface, kind, requested=''):
        edge = FULL_EDGE if kind.endswith('-full') else TILE_EDGE
        if kind.startswith('retail'):
            return self._remember((surface, kind), lambda: _png(pipeline.retail(surface), edge))
        sign = pipeline.find(pipeline.load(self.manifest_path), surface)
        if not sign.get('final'):
            raise FileNotFoundError(f'{surface} has no final yet')
        path = pipeline.folder(self.manifest_path) / sign['final']
        current = stamp(path)
        if requested and requested != current:
            raise StaleRevision(surface)
        return self._remember((surface, kind, current), lambda: _png(Image.open(path), edge))

    def version(self, surface, name, full):
        folder = pipeline.folder(self.manifest_path)
        sign = pipeline.find(pipeline.load(self.manifest_path), surface)
        if name not in versions(folder, surface, sign.get('concept', '')):
            raise FileNotFoundError(name)
        path = folder / name
        edge = FULL_EDGE if full else THUMB_EDGE
        return self._remember((name, edge, stamp(path)), lambda: _png(Image.open(path), edge))


class _Handler(BaseHTTPRequestHandler):
    server_version = 'SignReview'
    timeout = 30

    def log_message(self, format, *args):  # noqa: A002 -- the base class's signature
        pass

    def _addressed_to_us(self):
        """Only requests for this server by its loopback name: a page elsewhere (or a rebound DNS name) cannot
        read retail art or write feedback through the reviewer's browser."""
        port = self.server.server_address[1]
        if self.headers.get('Host', '') not in (f'127.0.0.1:{port}', f'localhost:{port}'):
            return False
        # A cross-site no-cors request (an <img> on another page) can carry no Origin; Fetch Metadata names
        # it. Direct navigation is 'none', the page's own requests 'same-origin'; older browsers send neither.
        if self.headers.get('Sec-Fetch-Site', 'none') not in ('none', 'same-origin'):
            return False
        origin = self.headers.get('Origin')
        return origin is None or origin in (f'http://127.0.0.1:{port}', f'http://localhost:{port}')

    def _send(self, status, body, content_type, cache='no-store'):
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', cache)
        # Nothing here may be embedded or framed by another origin.
        self.send_header('Cross-Origin-Resource-Policy', 'same-origin')
        self.send_header('X-Frame-Options', 'DENY')
        self.send_header('Content-Security-Policy', "frame-ancestors 'none'")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, status, value):
        self._send(status, json.dumps(value).encode('utf-8'), 'application/json')

    def do_GET(self):  # noqa: N802 -- the base class's name
        if not self._addressed_to_us():
            return self._json(403, {'error': 'not addressed to this server'})
        url = urllib.parse.urlsplit(self.path)
        requested = urllib.parse.parse_qs(url.query).get('v', [''])[0]
        tiles = self.server.tiles
        try:
            if url.path == '/':
                return self._send(200, PAGE.read_bytes(), 'text/html; charset=utf-8')
            if url.path == '/state':
                return self._json(200, state(self.server.manifest_path))
            if match := _TILE_PATH.fullmatch(url.path):
                keep = 'max-age=86400' if requested or match.group(2).startswith('retail') else 'no-store'
                return self._send(200, tiles.tile(*match.groups(), requested), 'image/png', keep)
            if match := _VERSION_PATH.fullmatch(url.path):
                return self._send(200, tiles.version(match.group(1), match.group(2), bool(match.group(3))),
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
        print(f"feedback round {record['round']}: {len(record['signs'])} signs", flush=True)
        return self._json(200, record)


def make_server(manifest_path, port=0):
    """The review server on 127.0.0.1 (port 0 picks a free one); call serve_forever() on it."""
    feedback_path(pipeline.load(manifest_path))  # fail now on a bad manifest or batch name
    server = ExclusiveHTTPServer(('127.0.0.1', port), _Handler)
    server.daemon_threads = True
    server.manifest_path = manifest_path
    server.tiles = _Tiles(manifest_path)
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
    """Print the rounds submitted after round `after`, one line per sign; with wait, block until there is one.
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
        for entry in submitted['signs']:
            said = entry['note'] + (f" [use {entry['version']}]" if entry['version'] else '')
            print(f"  {entry['surface']}  {entry['town']:<14} {entry['verdict']:<6}  {said}".rstrip())
    if not rounds:
        print(f'no round after {after} in {path}')
