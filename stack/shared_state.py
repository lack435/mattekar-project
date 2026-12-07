"""Shared-memory reader for the AC bridge MCP server.

`SharedState` maps the live AC1Bridge.State.v<N> section and parses every
semantic channel; `STATE` is the process-wide singleton the server facade and
its logic functions read through. Split out of ac_mcp_server.py; no behavior
change.
"""
import ctypes
import math
import mmap
import struct
import time
from ctypes import wintypes

from protocol_layout import *
from win32_support import (
    _kernel32, _FILE_MAP_READ, _pid_alive, enumerate_state_sections)
from shared_state_world import _WorldReaders
from shared_state_player import _PlayerReaders
from shared_state_preworld import _PreworldReaders
from shared_state_magic import _MagicReaders


class SharedState(_WorldReaders, _PlayerReaders, _PreworldReaders,
                  _MagicReaders):
    """Lazily-opened reader for the bridge region, with seqlock-correct reads."""
    def __init__(self):
        self._mm = None
        self._name = None      # discovered section name currently mapped
        self._version = None   # protocol version read from that section's control block

    @staticmethod
    def _probe(name):
        """Open a candidate section read-only and return (version, writer_pid) if it
        carries a valid magic, else None. Never creates a section (OpenFileMapping
        probe first, then a tiny control-block view)."""
        h = _kernel32.OpenFileMappingW(_FILE_MAP_READ, False, name)
        if not h:
            return None
        try:
            mm = mmap.mmap(-1, CONTROL, tagname=name, access=mmap.ACCESS_READ)
            try:
                magic, version, _active, pid = struct.unpack_from("<4I", mm, 0)
            finally:
                mm.close()
            return (version, pid) if magic == MAGIC else None
        except (OSError, ValueError):
            return None  # existence without a readable control block -- skip
        finally:
            _kernel32.CloseHandle(h)

    def _candidate_names(self):
        """Every AC1Bridge.State.v<N> section that currently exists, as Win32 names.
        Primary path is namespace enumeration (no version ceiling). Only when
        enumeration is UNAVAILABLE (returns None) do we fall back to the bounded
        numeric probe -- an empty enumeration result is authoritative (no section)."""
        names = enumerate_state_sections()
        if names is not None:
            return names
        return [NAME_TEMPLATE.format(scope=s, version=v) + instance_suffix()
                for v in SCAN_VERSIONS for s in ("Global", "Local")]

    def _discover(self):
        """Find the LIVE bridge section without knowing its version in advance, and
        return (name, version). Among all sections with a valid magic, prefer one
        whose writer process is still alive, then the highest version -- so a stale
        section left pinned by a dead writer never wins over the running client, and
        the newest is chosen among live candidates. A section whose writer has EXITED is
        an orphan (a frozen frame still pinned by some reader's mapping), never a live
        bridge, so it is not returned either. Returns (None, None) when nothing live maps."""
        best = None  # (rank_tuple, version, name); rank = (writer_alive, version)
        for name in self._candidate_names():
            r = self._probe(name)
            if r is None:
                continue
            version, pid = r
            rank = (_pid_alive(pid), version)
            if best is None or rank > best[0]:
                best = (rank, version, name)
        # best[0] is (writer_alive, version). NEVER serve a section whose writer has exited:
        # it is an orphan (a frozen frame still pinned by some reader's mapping), not a live
        # bridge. Returning None makes get_status/list_objects/read_channels report the client
        # as disconnected instead of presenting a dead client's stale frame as live.
        if best is None or not best[0][0]:
            return (None, None)
        return (best[2], best[1])

    def _open(self):
        # Invalidate a cached mapping whose writer has exited. Our mmap view pins the
        # section object alive, so a dead writer's frozen bytes keep reading fine --
        # without this, a client restart (possibly at a NEW protocol version / new
        # section name) would be served as live forever and never rediscovered.
        if self._mm is not None:
            try:
                pid = struct.unpack_from("<I", self._mm, 12)[0]  # control.writer_pid
            except (OSError, ValueError):
                pid = 0
            if not _pid_alive(pid):
                self._close()  # drop the pin so _discover can find the live section
        if self._mm is not None:
            # Live-writer staleness: rebuild_bridge ejects+reinjects into the SAME
            # client pid, publishing a NEW version-namespaced section while the old
            # one stays pinned by our own view -- same writer_pid, so the liveness
            # check above never fires and we would serve the frozen old section
            # forever (the classic post-rebuild stale-frame_index bug). Re-discover
            # cheaply (a handful of OpenFileMapping probes) and drop the pin if a
            # better (live-writer, higher-version) section now exists. _discover runs
            # once per top-level read (snapshot/control/channels each call _open once
            # before their loops), so this is not in any seqlock hot path.
            best_name, _ = self._discover()
            if best_name is not None and best_name != self._name:
                self._close()
        if self._mm is None:
            name, version = self._discover()
            if not name:
                # Bridge not running yet. Do NOT create the section (that would
                # lock it read-only and starve the writer -- see note above).
                raise FileNotFoundError(NAME)
            if version != LAYOUT_VERSION:
                raise OSError(f'Bridge protocol v{version} requires a matching reader (v{LAYOUT_VERSION})')
            # Re-open the chosen name and keep the probe handle OPEN across the
            # mmap. While we hold a handle the section can't be destroyed-and-
            # recreated, so mmap(-1, tagname) is guaranteed to attach to the
            # existing (writer-created, read-write) object rather than create a
            # fresh read-only one if the writer happened to exit just now.
            h = _kernel32.OpenFileMappingW(_FILE_MAP_READ, False, name)
            if not h:
                raise FileNotFoundError(name)  # vanished between discover and open
            try:
                self._mm = mmap.mmap(-1, TOTAL, tagname=name, access=mmap.ACCESS_READ)
                self._name, self._version = name, version
            finally:
                _kernel32.CloseHandle(h)
        return self._mm

    def _close(self):
        if self._mm is not None:
            try:
                self._mm.close()
            except Exception:
                pass
            self._mm = None
        self._name = None
        self._version = None

    def control(self):
        # Reopen on any read failure so the server recovers if the client (and
        # its shared section) restarts while we hold a stale handle.
        try:
            mm = self._open()
            magic, version, active, pid, maxobj, status = struct.unpack_from("<6I", mm, 0)
        except (OSError, ValueError):
            self._close()
            return None
        return {"magic": magic, "version": version, "active_buffer": active,
                "writer_pid": pid, "max_objects": maxobj, "status": status,
                "ok": magic == MAGIC}


STATE = SharedState()
