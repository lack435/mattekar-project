"""An HTTP server that owns its port alone, for the local servers that bind a fixed port.

http.server's servers set allow_reuse_address, which is SO_REUSEADDR. On Linux that only lets a server rebind a
port still in TIME_WAIT, but on Windows it lets a second socket bind a port another socket is already listening
on: the second server starts without an error while the first keeps answering. A review page started on a
stale batch's port then shows the old batch, and its feedback goes to the old batch's file (issue 4308).

On Windows this server binds with SO_EXCLUSIVEADDRUSE and without SO_REUSEADDR, so a second server on a busy port
fails with OSError, and no later SO_REUSEADDR socket can take the port from it. The port binds again once the old
server and the connections it accepted have closed (TIME_WAIT does not hold it); Windows keeps it while an accepted
connection is still open, which ends with the old server's process. Elsewhere the standard behaviour is already
exclusive and is kept.
"""
import os
import socket
from http.server import ThreadingHTTPServer

_WINDOWS = os.name == 'nt'


class ExclusiveHTTPServer(ThreadingHTTPServer):
    """ThreadingHTTPServer whose bind fails with OSError when another socket already listens on the port."""

    # Windows refuses SO_EXCLUSIVEADDRUSE together with SO_REUSEADDR.
    allow_reuse_address = not _WINDOWS

    def server_bind(self):
        if _WINDOWS:
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()
