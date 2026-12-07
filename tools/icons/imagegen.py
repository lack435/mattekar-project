"""The vendored codex-imagegen MCP server (tools/codex-imagegen), driven from the icon pipeline.

The server only speaks MCP over stdio, so this is a small MCP client: it starts the server's cached copy as
.mcp.json does (tools/mcp_cached_exe.py, so a run never locks the checked-in exe), but as its own child rather than
through the wrapper script, so ending it ends the server. The repository is the project, so the pipeline's sessions
are the same ones the codex_imagegen tools see and can refine. Calls may overlap; the
server runs up to four image turns at once and replies by request id.
"""
import json
import os
import re
import subprocess
import sys
import threading
from concurrent.futures import Future
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SERVER = ROOT / 'tools' / 'codex-imagegen' / 'codex-imagegen.exe'
# The server's own whole-call limit is 300 s; this only catches a server that stopped answering.
CALL_TIMEOUT = 900
_IMAGE_LINE = re.compile(r'^image: (.+?\.png)\b', re.MULTILINE)


class ImageGenError(RuntimeError):
    """A call that produced no image: the server's own explanation, or why the server could not be reached."""


class SessionExists(ImageGenError):
    """generate was refused because the session name is taken (by an earlier run, in this batch or another)."""


class ImageGen:
    def __init__(self, command=None):
        """command replaces the server (tests); by default the vendored server's cached copy is started."""
        options = {'cwd': ROOT, 'stdin': subprocess.PIPE, 'stdout': subprocess.PIPE, 'stderr': subprocess.DEVNULL,
                   'env': {**os.environ, 'CLAUDE_PROJECT_DIR': str(ROOT)}, 'text': True, 'encoding': 'utf-8',
                   'bufsize': 1}
        if command:
            self._process = subprocess.Popen(command, **options)
        else:
            from tools import mcp_cached_exe  # noqa: PLC0415 -- the launcher is not in the public tree; tests fake it
            self._process = mcp_cached_exe.spawn_cached(str(SERVER), [], **options)
        self._pending = {}
        self._exited = False
        self._lock = threading.Lock()
        self._next_id = 0
        threading.Thread(target=self._read, daemon=True).start()
        self._request('initialize', {'protocolVersion': '2025-06-18', 'capabilities': {},
                                     'clientInfo': {'name': 'mattekar-icon-pipeline', 'version': '1'}})
        self._send({'jsonrpc': '2.0', 'method': 'notifications/initialized'})

    def generate(self, prompt, references, session, output_dir):
        """Start session with one image; returns the full-resolution PNG's path."""
        return self._image('codex_imagegen_generate', {
            'prompt': prompt, 'reference_images': [str(path) for path in references], 'session': session,
            'output_dir': str(output_dir)})

    def refine(self, session, feedback, references=()):
        """Edit the session's latest image (into the folder the session was created with); returns the new PNG."""
        return self._image('codex_imagegen_refine', {
            'session': session, 'feedback': feedback, 'reference_images': [str(path) for path in references]})

    def close(self):
        if self._process.stdin:
            try:
                self._process.stdin.close()
            except OSError:
                pass  # the server is already gone (killed after a timeout): nothing left to flush
        try:
            self._process.wait(timeout=30)
        except subprocess.TimeoutExpired:
            self._process.kill()
            self._process.wait()
        self._process.stdout.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def _image(self, tool, arguments):
        result = self._request('tools/call', {'name': tool, 'arguments': arguments})
        text = '\n'.join(item.get('text', '') for item in result.get('content', []) if item.get('type') == 'text')
        found = _IMAGE_LINE.search(text)
        if result.get('isError') or not found:
            error = SessionExists if 'code: SESSION_EXISTS' in text else ImageGenError
            raise error(text.strip() or f'{tool} returned no image')
        return Path(found.group(1))

    def _request(self, method, params):
        future = Future()
        with self._lock:
            if self._exited:
                raise ImageGenError('codex-imagegen exited before answering')
            self._next_id += 1
            request_id = self._next_id
            self._pending[request_id] = future
        self._send({'jsonrpc': '2.0', 'id': request_id, 'method': method, 'params': params})
        try:
            return future.result(timeout=CALL_TIMEOUT)
        except TimeoutError:
            # The server stopped answering: end it and mark it gone here rather than when the reader sees the pipe
            # close, so every other waiting and later call fails now instead of after its own timeout (#3742).
            self._process.kill()
            self._mark_exited()
            raise ImageGenError(f'codex-imagegen did not answer within {CALL_TIMEOUT} s') from None

    def _send(self, message):
        with self._lock:
            try:
                self._process.stdin.write(json.dumps(message) + '\n')
                self._process.stdin.flush()
            except OSError as error:
                raise ImageGenError(f'codex-imagegen is not running: {error}') from None

    def _read(self):
        try:
            for line in self._process.stdout:
                self._dispatch(line)
        except (OSError, ValueError):
            pass  # close() closed the pipe under us
        self._mark_exited()

    def _mark_exited(self):
        with self._lock:  # the server exited: fail whatever was still waiting, and every later call
            self._exited = True
            pending, self._pending = list(self._pending.values()), {}
        for future in pending:
            future.set_exception(ImageGenError('codex-imagegen exited before answering'))

    def _dispatch(self, line):
        try:
            message = json.loads(line)
        except ValueError:
            return
        with self._lock:
            future = self._pending.pop(message.get('id'), None)
        if future is None:
            return  # a notification (progress, logging)
        if 'error' in message:
            future.set_exception(ImageGenError(message['error'].get('message', 'request failed')))
        else:
            future.set_result(message.get('result', {}))
