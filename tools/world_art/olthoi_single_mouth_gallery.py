"""Fit the exposed half of the single-mouth Olthoi gallery in its closed bank's frame."""
from pathlib import Path

from tools.world_art import audition_olthoi_room as surfaces
from tools.world_art import olthoi_patch_fit as fit, olthoi_spine_fit as spine
from tools.world_art import olthoi_wide_room_profile as profile

PROFILE = Path(__file__).with_suffix('.json')


def candidate(patches, finishes):
    # The irregular bank on the closed end is a cheap seed. Admission compares
    # every section and its openings, including the adjoining tunnel, below.
    return fit.WALL in finishes and any(
        finishes[slot] == fit.GROUND and abs(normal[0] + .172312) < .0001
        and abs(normal[1] + .506800) < .0001 and abs(normal[2] - .844667) < .0001
        for slot, normal, _, _ in patches)


def bank_frame(row):
    axis = fit.rotate((1, 0, 0), spine.rotation(row))
    return spine.Frame(spine.world_point(row, (0, 0, 0)), axis[:2], (1, 1))


def layout(rows, frame):
    # Corners and crowns repeat. Keep each analytic section once in the profile.
    sections, cells = [], []
    for row in profile.describe(rows, frame):
        section = dict(bounds=row['bounds'], faces=row['faces'])
        if section not in sections:
            sections.append(section)
        cells.append(dict(section=sections.index(section), room=row['room'], position=row['position'],
                          facing=row['facing'], portals=row['portals']))
    return dict(sections=sections, cells=cells)


def select(rows, seed, specification):
    if len(rows) != len(specification['layout']['cells']):
        return {}
    bank = next(row for row in rows if int(row['cell'], 0) == seed)
    frame = bank_frame(bank)
    if layout(rows, frame) != specification['layout']:
        return {}
    # The original gallery already dresses the core and two returns. Here a
    # null donor requests a fitted solid wall and bank with no mouth cutout.
    groups = {tuple(item['position']): item['group'] for item in specification['fit']}
    selected = {}
    for row in rows:
        position = tuple(profile.rounded(frame.local(spine.world_point(row, (0, 0, 0)))))
        if row['room'] and position in groups:
            selected[row['cell']] = groups[position]
    return selected


def generate(rows, groups):
    fitted = surfaces.fit_surfaces(rows, [r for r in rows if r['cell'] in groups])
    for cell, donor in groups.items():
        fitted[cell]['reuse_group'] = donor
    return fitted
