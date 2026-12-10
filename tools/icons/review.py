"""The review page for a batch: every icon as the review sheet shows it, a note box per icon, and a Submit that
writes the reviewer's notes to out/icons/review/<batch>-feedback.json for the agent to act on.

    py -m tools.icons.pipeline review <manifest.json>      # then open the printed http://127.0.0.1:<port>/

The page reads the manifest and the finals afresh every few seconds, so a refine or a fresh generate shows up as
a new revision without a reload. It serves retail icons from out/icons/ and therefore listens on 127.0.0.1 only
and answers only requests addressed to it there (ADR 0045: retail pixels never leave the machine).

The feedback file is the hand-off, not an instruction to the pipeline. It keeps every submitted round
({"rounds": [{"round", "submitted", "icons"}]}), so a second Submit before the agent has read the first loses
nothing. Each entry is the reviewer's verdict ('ok' or 'change'), their note in their own words, an earlier
version they picked (a concepts/ path) and the revision stamp they were looking at ('seen'). A note on an icon
already accepted into the batch carries 'reopens': the reviewer has taken it back out of the accepted set. The
agent turns each note into a refine note, a fresh generate or a post (clearing `accepted` on a reopened icon).
"""
import functools
import io
import json
import os
import re
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler
from pathlib import Path

from PIL import Image

from tools.exclusive_http import ExclusiveHTTPServer
from tools.icons import batch, images, pipeline, sheet

PAGE = Path(__file__).with_name('review.html')
VERDICTS = ('ok', 'change')
TILES = {'retail': 128, 'remaster': 150, 's32': 32, 's48': 48, 'magical': 96, 'fire': 96}
# The remaster tiles are cut from one smaller copy of the final: resizing the full final for every tile of a
# 96-icon batch takes most of a minute.
_WORKING_SIZE = 300
_THUMB = 72
_LIMIT = 256
_DRAIN = 4 * _LIMIT


# Submissions are read, appended to and written back: one at a time, or two at once would both take round N+1.
_FEEDBACK_LOCK = threading.Lock()
_BATCH_NAME = re.compile(r'[A-Za-z0-9][\w-]*')


class StaleRevision(Exception):
    """A tile was asked for at a revision the icon has since moved past."""


def feedback_path(manifest):
    if not _BATCH_NAME.fullmatch(manifest['name']):
        raise ValueError(f"batch name {manifest['name']!r} cannot name a feedback file")
    return pipeline.REVIEW / f"{manifest['name']}-feedback.json"


def stamp(path):
    """A stamp for a file: changes whenever the file is rewritten."""
    status = path.stat()
    return f'{status.st_mtime_ns:x}-{status.st_size:x}'


def revision(final):
    """An icon's revision: its final's stamp."""
    return stamp(final)


def concept_files(folder):
    """{file name: modification time} for the asset folder's concepts/, read once: a batch of hundreds of icons
    globbing a folder of thousands of concepts per icon made the page's state take seconds."""
    concepts = folder / 'concepts'
    if not concepts.is_dir():
        return {}
    with os.scandir(concepts) as entries:
        return {entry.name: entry.stat().st_mtime_ns for entry in entries if entry.is_file()}


def versions(folder, did, listing=None):
    """The icon's concept files, oldest first: its imagegen drafts, a derived concept, its approved concept.
    listing is concept_files(folder), when the caller lists it once for many icons."""
    listing = concept_files(folder) if listing is None else listing
    # normcase keeps the glob's matching: case-insensitive on Windows, exact elsewhere.
    exact, prefix, suffix = (os.path.normcase(text) for text in (f'{did}.png', f'icon-{did}', '.png'))
    found = [name for name in listing
             if (folded := os.path.normcase(name)) == exact or (folded.startswith(prefix) and folded.endswith(suffix))]
    # Files written within one timestamp tick tie; the name breaks it, numbers by value (v9 before v10), since
    # scandir's order is alphabetical on NTFS but arbitrary on ext4.
    return [f'concepts/{name}' for name in sorted(found, key=lambda name: (listing[name], _natural(name)))]


def _natural(name):
    return [(0, int(part), '') if part.isdigit() else (1, 0, part) for part in re.split(r'(\d+)', name)]


@functools.lru_cache(maxsize=None)
def retail_size(did):
    """The side of the retail icon a DID replaces: 32 for an item or spell, 20 or 25 for a skill or attribute (only
    those are loaded to see)."""
    return pipeline.retail(did).width if did in pipeline.character_dids() else 32


def state(manifest_path):
    """What the page shows, read afresh: the batch, each icon with its revision stamp and versions, and the last
    submitted feedback."""
    manifest = batch.load(manifest_path)
    folder = pipeline.asset_folder(manifest_path)
    listing = concept_files(folder)
    icons = []
    for icon in manifest['icons']:
        final = folder / icon['final'] if icon.get('final') else None
        names = icon.get('names') or []
        icons.append({'did': icon['did'], 'names': names if isinstance(names, list) else [names],
                      'object': icon.get('object', ''), 'flags': icon.get('flags') or [],
                      'accepted': bool(icon.get('accepted')), 'concept': icon.get('concept', ''),
                      'derive_from': icon.get('derive_from', ''), 'size': retail_size(icon['did']),
                      'stamp': revision(final) if final and final.is_file() else '',
                      'versions': versions(folder, icon['did'], listing)})
    return {'batch': manifest['name'], 'icons': icons, 'feedback': latest_feedback(feedback_path(manifest))}


def save_feedback(manifest_path, body):
    """Validate a submission and append it to the batch's feedback file as the next round; returns the round."""
    with _FEEDBACK_LOCK:
        return _append_round(manifest_path, body)


def _append_round(manifest_path, body):
    manifest = batch.load(manifest_path)
    folder = pipeline.asset_folder(manifest_path)
    entries = []
    for entry in body.get('icons', []):
        icon = batch.find(manifest, str(entry.get('did', '')))  # ValueError for a DID not in the batch
        verdict, note, version = entry.get('verdict'), str(entry.get('note', '')).strip(), entry.get('version') or ''
        if verdict not in VERDICTS:
            raise ValueError(f"{icon['did']}: verdict must be one of {', '.join(VERDICTS)}")
        # A note on an icon already accepted into the batch reopens it (#4172). An ok on one says nothing new: it is
        # a mark made before the agent accepted the icon, by a page that has not polled since, so it is dropped
        # rather than refusing the rest of the round (before the version check: accepting pruned its versions).
        reopens = bool(icon.get('accepted'))
        if reopens and verdict == 'ok':
            continue
        if verdict == 'change' and not (note or version):
            raise ValueError(f"{icon['did']}: a change needs a note or an earlier version")
        if verdict == 'ok' and not (icon.get('final') and (folder / icon['final']).is_file()):
            raise ValueError(f"{icon['did']}: has no final yet, so there is nothing to accept")
        if version and version not in versions(folder, icon['did']):
            raise ValueError(f"{icon['did']}: {version} is not one of its versions")
        recorded = {'did': icon['did'], 'verdict': verdict, 'note': note, 'version': version,
                    'seen': str(entry.get('seen', ''))}
        if reopens:
            recorded['reopens'] = True
        entries.append(recorded)
    if not entries:
        raise ValueError('nothing to submit: mark an icon ok or describe a change')
    path = feedback_path(manifest)
    record = _read_feedback(path) or {'batch': manifest['name'], 'manifest': str(Path(manifest_path).resolve()),
                                      'rounds': []}
    submitted = {'round': len(record['rounds']) + 1, 'submitted': time.strftime('%Y-%m-%dT%H:%M:%S%z'),
                 'icons': entries}
    record['rounds'].append(submitted)
    path.parent.mkdir(parents=True, exist_ok=True)
    pipeline.write_json_atomic(path, record, indent=1, encoding='utf-8', newline='\n', trailing_newline=True)
    return submitted


def _read_feedback(path):
    return json.loads(path.read_text(encoding='utf-8')) if path.is_file() else None


def latest_feedback(path):
    """Each icon's most recent submitted entry, with the round it came in."""
    record = _read_feedback(path)
    latest = {}
    for submitted in (record or {}).get('rounds', []):
        for entry in submitted['icons']:
            latest[entry['did']] = dict(entry, round=submitted['round'])
    return list(latest.values())


class _Tiles:
    """The page's images, made on demand and kept per revision."""

    def __init__(self, manifest_path):
        self.manifest_path = manifest_path
        self.cache = {}
        self.lock = threading.Lock()
        self.effects = None

    def _remember(self, key, make):
        with self.lock:
            if key in self.cache:
                return self.cache[key]
        made = make()
        with self.lock:
            if len(self.cache) > 4096:
                self.cache.clear()
            self.cache[key] = made
        return made

    def _forget(self, did, current):
        with self.lock:
            for key in [key for key in self.cache if key[0] == did and key[-1] == current]:
                del self.cache[key]

    def tile(self, did, kind, requested=''):
        """A tile of the icon's current revision. requested is the revision the page asked for: when the icon has
        moved on, or moves on while the tile is made, StaleRevision is raised and nothing is kept, so pixels are
        never served or cached under a revision they do not belong to."""
        icon = batch.find(batch.load(self.manifest_path), did)
        if kind == 'retail':
            return self._remember((did, kind), lambda: _png(images.on_grey(
                pipeline.retail(did).resize((TILES[kind],) * 2, Image.NEAREST))))
        if not icon.get('final'):
            raise FileNotFoundError(f'{did} has no final yet')
        art_path = pipeline.asset_folder(self.manifest_path) / icon['final']
        current = revision(art_path)
        if requested and requested != current:
            raise StaleRevision(did)
        art = self._remember((did, 'art', current), lambda: images.resize(Image.open(art_path), _WORKING_SIZE))
        if kind in ('magical', 'fire'):
            if self.effects is None:
                self.effects = {did: pipeline.retail(f'0x{did:08X}') for did in (sheet.MAGICAL, sheet.FIRE)}
            gradient = self.effects[sheet.MAGICAL if kind == 'magical' else sheet.FIRE]
            made = self._remember((did, kind, current), lambda: _png(images.on_grey(
                sheet.effect_preview(art, gradient, TILES[kind]))))
        else:
            # s32 is the icon at the size it replaces: 32 px for an item or spell, 20 or 25 for a skill or attribute.
            size = retail_size(did) if kind == 's32' else TILES[kind]
            made = self._remember((did, kind, current), lambda: _png(images.on_grey(images.resize(art, size))))
        if revision(art_path) != current:  # rewritten while it was read: what was made may mix two revisions
            self._forget(did, current)
            raise StaleRevision(did)
        return made

    def master(self, did):
        """The remaster a derived icon was made from, as a thumbnail: the reviewer confirms the sibling is that
        object recoloured (a leather hood is not a mail coif recoloured, whatever their outlines share)."""
        manifest = batch.load(self.manifest_path)
        source = batch.find(manifest, did).get('derive_from')
        if not source:
            raise FileNotFoundError(f'{did} is not derived')
        folder = pipeline.asset_folder(self.manifest_path)
        master = next((icon for icon in manifest['icons'] if icon['did'] == source), None)
        if master is None:
            master = next((icon for _, other in pipeline.batches(folder) for icon in other['icons']
                           if icon['did'] == source), None)
        if not (master and master.get('final')):
            raise FileNotFoundError(f'{source} has no final')
        path = folder / master['final']
        return self._remember(('master', source, stamp(path)),
                              lambda: _png(images.on_grey(images.resize(Image.open(path), TILES['magical']))))

    def version(self, did, name):
        folder = pipeline.asset_folder(self.manifest_path)
        if name not in versions(folder, did):
            raise FileNotFoundError(name)
        path = folder / name
        return self._remember((name, stamp(path)), lambda: _png(images.on_grey(images.resize(Image.open(path), _THUMB))))


def _png(image):
    out = io.BytesIO()
    image.save(out, format='PNG')
    return out.getvalue()


_TILE_PATH = re.compile(r'/tile/(0x06[0-9A-F]{6})/(' + '|'.join(TILES) + r')')
_VERSION_PATH = re.compile(r'/version/(0x06[0-9A-F]{6})/(concepts/[\w.-]+\.png)')
_MASTER_PATH = re.compile(r'/master/(0x06[0-9A-F]{6})')


class _Handler(BaseHTTPRequestHandler):
    server_version = 'IconReview'
    timeout = 30  # a client that stops sending mid-request does not hold its handler thread

    def log_message(self, format, *args):  # noqa: A002 -- the base class's signature
        pass

    def _addressed_to_us(self):
        """Only requests for this server by its loopback name: a page elsewhere (or a rebound DNS name) cannot
        read retail icons or write feedback through the reviewer's browser."""
        host = self.headers.get('Host', '')
        port = self.server.server_address[1]
        if host not in (f'127.0.0.1:{port}', f'localhost:{port}'):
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
        path, requested = url.path, urllib.parse.parse_qs(url.query).get('v', [''])[0]
        tiles, manifest_path = self.server.tiles, self.server.manifest_path
        try:
            if path == '/':
                return self._send(200, PAGE.read_bytes(), 'text/html; charset=utf-8')
            if path == '/state':
                return self._json(200, state(manifest_path))
            # A tile URL names its revision (the retail tile never changes), so the browser may keep it.
            if match := _TILE_PATH.fullmatch(path):
                keep = 'max-age=86400' if requested or match.group(2) == 'retail' else 'no-store'
                return self._send(200, tiles.tile(*match.groups(), requested), 'image/png', keep)
            if match := _VERSION_PATH.fullmatch(path):
                return self._send(200, tiles.version(*match.groups()), 'image/png', 'max-age=86400')
            if match := _MASTER_PATH.fullmatch(path):
                return self._send(200, tiles.master(match.group(1)), 'image/png')
        except StaleRevision as stale:
            return self._json(409, {'error': f'{stale} has a newer revision; refresh the state'})
        except (FileNotFoundError, ValueError, SystemExit) as error:
            return self._json(404, {'error': str(error)})
        return self._json(404, {'error': 'no such page'})

    def _read_body(self):
        """The request body, or None past the limit. It is read before any answer, refusals included: closing a
        socket with bytes still unread aborts the connection on Windows (WinError 10053), and the client loses the
        response sent before it. A body far past the limit is left unread, so no one ties a handler up with it."""
        declared = self.headers.get('Content-Length', '0')
        if not (declared.isascii() and declared.isdigit()):
            raise ValueError(declared)
        length = int(declared)
        if length <= _LIMIT * 1024:
            return self.rfile.read(length)
        if length <= _DRAIN * 1024:
            while length > 0 and (chunk := self.rfile.read(min(length, 65536))):
                length -= len(chunk)
        return None

    def do_POST(self):  # noqa: N802
        try:
            body = self._read_body()
        except ValueError:
            return self._json(400, {'error': 'Content-Length is not a length'})
        if not self._addressed_to_us() or self.path != '/feedback':
            return self._json(403, {'error': 'not addressed to this server'})
        if self.headers.get('Content-Type', '').split(';')[0].strip() != 'application/json':
            return self._json(415, {'error': 'send application/json'})
        if body is None:
            return self._json(413, {'error': 'too large'})
        try:
            record = save_feedback(self.server.manifest_path, json.loads(body or b'{}'))
        except (ValueError, json.JSONDecodeError, AttributeError) as error:
            return self._json(400, {'error': str(error)})
        print(f"feedback round {record['round']}: {len(record['icons'])} icons", flush=True)
        return self._json(200, record)


def show_feedback(manifest_path, after, wait, interval=2.0):
    """Print the rounds submitted after round `after`, one line per icon; with wait, block until there is one.
    Run in the background, it is the agent's notification that the reviewer pressed Submit."""
    path = feedback_path(batch.load(manifest_path))
    while True:
        rounds = [submitted for submitted in (_read_feedback(path) or {}).get('rounds', [])
                  if submitted['round'] > after]
        if rounds or not wait:
            break
        time.sleep(interval)
    for submitted in rounds:
        print(f"round {submitted['round']} ({submitted['submitted']}):")
        for entry in submitted['icons']:
            said = entry['note'] + (f" [use {entry['version']}]" if entry['version'] else '')
            if entry.get('reopens'):
                said += ' [reopens an accepted icon: batch set ... accepted=false]'
            print(f"  {entry['did']}  {entry['verdict']:<6}  {said}".rstrip())
    if not rounds:
        print(f'no round after {after} in {path}')


def make_server(manifest_path, port=0):
    """The review server for a manifest on 127.0.0.1 (port 0 picks a free one); call serve_forever() on it."""
    feedback_path(batch.load(manifest_path))  # fail now on a bad manifest or batch name, not in the browser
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
    manifest = batch.load(manifest_path)
    print(f"review page for {manifest['name']}: http://127.0.0.1:{server.server_address[1]}/", flush=True)
    print(f'feedback goes to {feedback_path(manifest)}', flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
