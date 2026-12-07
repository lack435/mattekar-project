"""Emit runtime identity/slot tables from the public payload and scalar fit map."""
import json
from pathlib import Path


def write(parts, shapes, destination):
    lines=['// Runtime identities and representative slots; no native geometry.',
           'static const FCrownedPart CrownedParts[] = {']
    for name,part in parts.items():
        lines.append('\t{0x%s, TEXT("%s")},' % (part['identity'],name))
    lines.extend(['};','','static const FCrownedRoom CrownedRooms[] = {'])
    for identity,room in sorted(shapes.items()):
        palette=', '.join('0x'+surface for surface in room['surfaces'])
        slots=', '.join('{0x%s, %d}' % (label.split('0x')[1],index) for label,index in room['slots'].items())
        lines.append('\t{0x%s, {%s}, {%s}},' % (identity,palette,slots))
    lines.extend(['};',''])
    Path(destination).write_text('\n'.join(lines),encoding='ascii',newline='\n')


if __name__=='__main__':
    root=Path(__file__).resolve().parents[1]
    parts=json.loads((root/'SourceArt/Mattekar/Rendition/WorldArt/CragstoneStructures/CrownedShrine/geometry.mesh.json').read_text())['parts']
    shapes=json.loads(Path(__file__).with_name('sanctuary_crowned_shrine_fit.json').read_text())['shapes']
    write(parts,shapes,root/'Plugins/AcBridge/Source/AcBridge/Private/AcSanctuaryCrownedShrineData.inl')
