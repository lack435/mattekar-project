"""Read back the saved crossing canopy through the shared tunnel verifier."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_olthoi_tunnel_crossing import SOURCE
from verify_olthoi_tunnel import verify as verify_tunnel


def verify():
    return verify_tunnel(source=SOURCE)


if __name__ == '__main__':
    verify()
