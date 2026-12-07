"""Import the four-way canopy using the accepted tunnel materials and save policy."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_olthoi_tunnel import group

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnelCrossing'


def build():
    group('four_way', source=SOURCE)


if __name__ == '__main__':
    build()
