"""Read back saved room-mouth skins, fields, useful LODs and dependencies."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_olthoi_tunnel_transitions import SOURCE
from verify_olthoi_tunnel import verify as verify_tunnel


def verify():
    return verify_tunnel(source=SOURCE)


if __name__ == '__main__':
    verify()
