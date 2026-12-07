"""Save fitted room-mouth skins using the accepted tunnel materials and policy."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_olthoi_tunnel import group

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnelTransitions'


def build():
    group('room_transition', source=SOURCE)


if __name__ == '__main__':
    build()
