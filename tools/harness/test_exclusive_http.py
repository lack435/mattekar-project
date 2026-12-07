"""tools/exclusive_http.py: a second server on a busy port fails instead of binding beside the first (issue 4308),
and the port binds again once its server has closed."""
import http.client
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from tools.exclusive_http import ExclusiveHTTPServer


class _Hello(BaseHTTPRequestHandler):
    def log_message(self, format, *args):  # noqa: A002 -- the base class's signature
        pass

    def do_GET(self):  # noqa: N802 -- the base class's name
        body = self.server.answer
        self.send_response(200)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def _start(server_type, port, answer):
    server = server_type(('127.0.0.1', port), _Hello)
    server.answer = answer
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def _stop(server):
    server.shutdown()
    server.server_close()


def _get(port):
    connection = http.client.HTTPConnection('127.0.0.1', port, timeout=10)
    try:
        connection.request('GET', '/')
        return connection.getresponse().read()
    finally:
        connection.close()


class ExclusiveHTTPServerTest(unittest.TestCase):
    def test_a_second_server_on_a_busy_port_fails(self):
        first = _start(ExclusiveHTTPServer, 0, b'first')
        self.addCleanup(_stop, first)
        port = first.server_address[1]
        with self.assertRaises(OSError):
            ExclusiveHTTPServer(('127.0.0.1', port), _Hello).server_close()
        self.assertEqual(_get(port), b'first')

    def test_a_standard_server_cannot_take_the_port_either(self):
        # A server still running older code (SO_REUSEADDR) must not shadow the exclusive one.
        first = _start(ExclusiveHTTPServer, 0, b'first')
        self.addCleanup(_stop, first)
        port = first.server_address[1]
        with self.assertRaises(OSError):
            ThreadingHTTPServer(('127.0.0.1', port), _Hello).server_close()
        self.assertEqual(_get(port), b'first')

    def test_the_port_binds_again_after_its_server_closed(self):
        first = _start(ExclusiveHTTPServer, 0, b'first')
        port = first.server_address[1]
        for _ in range(3):  # each served connection is closed and left in TIME_WAIT, which must not hold the port
            _get(port)
        _stop(first)
        second = _start(ExclusiveHTTPServer, port, b'second')
        self.addCleanup(_stop, second)
        self.assertEqual(_get(port), b'second')


if __name__ == '__main__':
    unittest.main()
