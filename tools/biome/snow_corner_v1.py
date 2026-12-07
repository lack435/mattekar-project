"""Shared tundra species and terrain-driven dressing streams."""
import math
import random

REVISION = 49
SPECIES = ("species/tundra-wind-grass", "species/tundra-seed-sedge",
           "species/tundra-dwarf-willow", "species/tundra-juniper-mat",
           "species/tundra-loose-gravel", "species/tundra-conifer-litter",
           "species/tundra-ribbon-grass", "species/tundra-frost-reed",
           "species/tundra-cushion-grass", "species/tundra-embedded-slate",
           "species/tundra-scree-cluster", "species/herb-bistort",
           "species/herb-eyebright", "species/herb-yarrow", "species/herb-wormwood",
           "species/tundra-willow-thicket")
# Sphere envelopes for tilted pieces; willow uses its horizontal reach plus wind.
RADII_CM = (65, 70, 50, 130, 30, 45, 175, 100, 55, 400, 270, 65, 40, 50, 60, 145)
# Collisionless fine foliage may visually overlap terrain seams and neighboring
# crowns. These admission footprints preserve density independently of mesh bounds;
# Unreal still derives rendering/culling bounds from the complete authored mesh.
ADMISSION_RADII_CM = (65, 70, 50, 90, 30, 45, 100, 100, 55, 340, 270, 65, 40, 50, 60, 145)
SLOPE_DEGREES = (38, 38, 32, 35, 45, 35, 38, 32, 38, 32, 34, 30, 32, 34, 36, 30)
UPRIGHT_INDICES = frozenset((2, 11, 12, 13, 14))
# The kit rules the world-wide family port (family_dressing_v1) shares with this module.
# Open-ground rigid pieces sink into the sampled support plane by these depths and accept
# these support-fit tolerances; the shelf's long axis follows the contour with this wobble.
OPEN_GROUND_SUPPORT_TOLERANCE_CM = {9: 45, 10: 32, 15: 12}
OPEN_GROUND_SUPPORT_TOLERANCE_DEFAULT_CM = 3
OPEN_GROUND_BURIAL_CM = {9: 50, 10: 24}
SHELF_CONTOUR_WOBBLE_TURNS = .08
RIBBON_CONTOUR_WOBBLE_TURNS = .28
# The four candidate streams that are not part of the curated foreground composition: the
# lattice, ordinal layout, RNG salt, patch cutoff, admission curve and species roll that decide
# each stream's candidates. Each admission tuple is the polynomial a candidate's roll must not
# exceed: (constant, patch coefficient[, scour-transition coefficient]). The cluster geometry
# (member reach and spread) is literal in the stream functions and REVISION identifies the
# whole clustered recipe, so bump REVISION when that geometry moves. The Local corner and the
# world-wide family kit both consume these streams; the family bake binds this table and
# REVISION into its recipe hash, so a change here moves every world tundra record.
STREAM_RULES = {
    # Broad slate anchors on a 9 m lattice, each with an optional shelf-band partner along
    # the material's wind axis and one or two gravel chips binding it to the local deposit.
    # The band and chips take ordinals from their own bases so the pools stay distinct.
    "shelves": {"grid_cm": 900, "ordinal_base": 57000, "ordinal_stride": 22,
                "band_ordinal_base": 55000, "chip_ordinal_base": 58000, "seed_salt": 0xA92458,
                "species": 9, "chip_species": 4, "patch_threshold": .14,
                "transition_threshold": .18, "admission": (.44, .44, .20)},
    # Lore plants form a few irregular two- or three-piece habitat pockets rather than
    # evenly marking the grid. Bistort and eyebright are new; yarrow and wormwood are reused.
    "herbs": {"grid_cm": 840, "ordinal_base": 52000, "ordinal_stride": 24, "ordinal_members": 3,
              "seed_salt": 0xA92440, "patch_threshold": .38, "admission": (.12, .30),
              "species_ladder": ((.25, 11), (.53, 12), (.75, 13), (1.0, 14))},
    # Grass grows from irregular 6.2 m cluster anchors rather than one candidate in every
    # 2.2 m cell: an uneven four- to seven-piece group with a quiet centre and scattered
    # satellites, each rolling its species from the ladder. Low coverage pockets omit whole
    # groups, producing readable gaps as well as close local neighbours.
    "grass": {"grid_cm": 620, "ordinal_base": 32768, "ordinal_stride": 64, "ordinal_members": 8,
              "seed_salt": 0xA92410, "patch_threshold": .24, "admission": (.34, .55),
              "species_ladder": ((.22, 0), (.36, 1), (.61, 6), (.73, 7), (.83, 8), (.91, 2),
                                 (.98, 3), (1.0, 5))},
    # Individual stones on a 2.4 m lattice are candidates for melt-line seams only; surface
    # admission later rejects both open snow and already-exposed BarrenRock.
    "stones": {"grid_cm": 240, "ordinal_base": 0, "ordinal_stride": 128, "seed_salt": 0xA92420,
               "species": 4, "admission": (.08, .45)},
}


def patch_value(word, x, y, salt):
    from tools.biome import production_v1 as p
    gx, gy = (word >> 8)*19200+x, (word & 255)*19200+y
    ix,fx = divmod(gx,1600)
    iy,fy = divmod(gy,1600)
    tx,ty = fx/1600,fy/1600
    tx,ty = tx*tx*(3-2*tx),ty*ty*(3-2*ty)
    v = [p._temperate_coverage_hash01(ix+dx,iy+dy,salt) for dy in (0,1) for dx in (0,1)]
    return (v[0]*(1-tx)+v[1]*tx)*(1-ty)+(v[2]*(1-tx)+v[3]*tx)*ty


def scour_transition_value(word, x, y, breakup):
    """Approximate the material's world-space wind-band edge for prop placement."""
    world_x = (word >> 8)*19200+x
    world_y = -((word & 255)*19200+y)
    length = math.hypot(.83,.55)
    wx,wy = .83/length,.55/length
    u = world_x*wx+world_y*wy
    v = world_x*(-wy)+world_y*wx
    along_warp = math.sin(u*.00017+(breakup-.5)*2.1)
    ribbon_a = .5+.5*math.sin(v*.00112+along_warp*1.35)
    ribbon_b = .5+.5*math.sin(v*.00191-u*.00009+breakup*1.7)
    field = ribbon_a*.72+ribbon_b*.28
    # A broad score around the trunk shoulder; zero in both open snow and deep core.
    return max(0.0,1.0-abs(field-.69)/.24)


# The curated foreground's composition streams (ADR 0049 P4): broad dry cushions, the mixed
# evergreen ribbon and its juniper pool. The Local corner gates them by its hand-drawn ellipses;
# the world kits kit/tundra-foreground (cushions, with the shelf stream) and kit/tundra-ribbon
# (ribbon and pool) gate them by a region-steered density, so a region can plant the
# composition on any tundra. Lattice, ordinal layout, RNG salt, patch cutoff and admission
# (constant, patch coefficient) decide each stream's candidates; the cluster geometry is
# literal in the stream functions and rides on REVISION.
COMPOSITION_RULES = {
    # Each cushion is already an interwoven 2.3 m source mesh: a coarse, sparse middle tier.
    "cushions": {"grid_cm": 900, "jitter_cm": 450, "ordinal_base": 54000, "ordinal_stride": 20,
                 "seed_salt": 0xA92454, "species": 15, "patch_threshold": .12,
                 "admission": (.38, .48)},
    # Coarse habitat anchors produce short evergreen/tan colonies that share a centre and mostly
    # one species, with a few low willow silhouettes from a separate ordinal hash.
    "ribbon": {"grid_cm": 1200, "jitter_cm": 600, "ordinal_base": 60000, "ordinal_stride": 16,
               "ordinal_members": 6, "seed_salt": 0xA92460, "patch_threshold": .24,
               "admission": (.38, .48), "willow_salt": 0xA92415, "willow_share": .10,
               "shuffle_salt": 0xB17E},
    # A separate dark-mat pool enriches juniper without perturbing the ribbon's anchors.
    "juniper_pool": {"grid_cm": 1050, "jitter_cm": 350, "ordinal_base": 56000, "ordinal_stride": 20,
                     "seed_salt": 0xA92463, "species": 3, "patch_threshold": .22,
                     "admission": (.30, .42)},
}


def _jittered_lattice(word, rules):
    """(ordinal, rng, x, y) per lattice cell, the cell's RNG already past its jitter draws."""
    jitter = rules["jitter_cm"]
    for anchor,base_x,base_y in _lattice(rules):
        ordinal = rules["ordinal_base"]+anchor*rules.get("ordinal_members",1)
        rng = random.Random(word*65537 ^ ordinal ^ rules["seed_salt"])
        yield ordinal,rng,base_x+rng.randint(-jitter,jitter),base_y+rng.randint(-jitter,jitter)


def _single_stream(word, admit, rules):
    constant,patch_weight = rules["admission"]
    for ordinal,rng,x,y in _jittered_lattice(word,rules):
        if not admit(x,y,ordinal):
            continue
        patch = patch_value(word,x,y,rules["seed_salt"])
        if patch < rules["patch_threshold"] or rng.random() > constant+patch_weight*patch:
            continue
        yield ordinal,rules["species"],x,y


def cushion_stream(word, admit):
    """Broad dry cushions, one patch-gated candidate per 9 m cell."""
    return _single_stream(word,admit,COMPOSITION_RULES["cushions"])


def juniper_pool_stream(word, admit):
    """Dark juniper mats, one patch-gated candidate per 10.5 m cell."""
    return _single_stream(word,admit,COMPOSITION_RULES["juniper_pool"])


def ribbon_stream(word, admit):
    """Evergreen/tan colonies of three to five members. A member the gate rejects (or that leaves
    the block) skips its species roll, and the whole stream is shuffled once by its own salt."""
    rules = COMPOSITION_RULES["ribbon"]
    constant,patch_weight = rules["admission"]
    candidates = []
    for first_ordinal,rng,center_x,center_y in _jittered_lattice(word,rules):
        if not admit(center_x,center_y,first_ordinal):
            continue
        patch = patch_value(word,center_x,center_y,rules["seed_salt"])
        if patch < rules["patch_threshold"] or rng.random() > constant+patch_weight*patch:
            continue
        count = 3+int(rng.random() < .72)+int(rng.random() < .44)
        cluster_species = 3 if rng.random() < .36 else 6
        phase = rng.random()*math.tau
        for member in range(count):
            radius = 0 if member == 0 else rng.randint(100,340)
            angle = phase+rng.uniform(-1.35,1.35)
            x = center_x+round(math.cos(angle)*radius)
            y = center_y+round(math.sin(angle)*radius)
            if not (0 <= x < 19200 and 0 <= y < 19200) or not admit(x,y,first_ordinal+member):
                continue
            species = (3 if cluster_species == 6 else 6) if rng.random() < .14 else cluster_species
            if random.Random(word*65537 ^ (first_ordinal+member) ^ rules["willow_salt"]).random() < rules["willow_share"]:
                species = 15
            candidates.append((first_ordinal+member,species,x,y))
    random.Random(word ^ rules["seed_salt"] ^ rules["shuffle_salt"]).shuffle(candidates)
    yield from candidates


# Identifies composition_treatment below; the world composition kits carry it as their revision.
COMPOSITION_REVISION = 1


def composition_treatment(stream, index, ordinal, rock, seed, scenery_mask, x, y):
    """The curated foreground's rules for one composition candidate, as the world kits apply
    them (ADR 0049 P4). ``stream`` names its source: 'cushions', 'shelves' (the slate anchors
    and their bands; the stream's gravel chips take the open-ground rules and never reach
    here), 'ribbon' or 'juniper_pool'. None rejects the candidate; otherwise a dict of the
    species index, its size, the spacing (scale cap or None, floor cm, percent of the
    admission radius), the support tolerance and burial in cm, and the contour-yaw wobble
    (turns, or None for a seeded yaw)."""
    size = seed[8]/255
    if stream == "shelves":
        # Authored slate is an exposure through snow: the foreground keeps a looser rock
        # ceiling than open ground. A band partner is a smaller companion; every fifth anchor
        # is a hero shelf.
        if rock > .85 or seed[12]/255 > .82:
            return None
        companion = 55000 <= ordinal < 56000
        hero = 57000 <= ordinal < 58000 and ordinal % 5 == 0
        scale = .58+.18*size if companion else 1.45+.25*size if hero else .78+.26*size
        burial = (47+seed[7]*8//255 if companion else 36+seed[7]*6//255 if hero else
                  46+seed[7]*8//255)
        return dict(index=9, size=scale, spacing=(1.05, 140, 42), tolerance_cm=80,
                    burial_cm=burial, wobble=SHELF_CONTOUR_WOBBLE_TURNS)
    if not open_ground_admitted(index,rock,seed,scenery_mask,x,y):
        return None
    if stream == "cushions":
        # Broader low twig crowns: walk-through volume without a solid trunk.
        return dict(index=15, size=1.20+.30*size, spacing=(None, 120, 70),
                    tolerance_cm=OPEN_GROUND_SUPPORT_TOLERANCE_CM[15], burial_cm=0,
                    wobble=RIBBON_CONTOUR_WOBBLE_TURNS)
    # Ribbon and pool: several modest mats read as one continuous dark band, so the spacing
    # envelope is a fraction of the admission radius and exposed rock caps each species.
    if rock > {3: .82, 6: .75, 15: .62}[index]:
        return None
    scale = {3: 1.35+.35*size, 6: 1.35+.75*size, 15: .82+.20*size}[index]
    spacing = (None, 30, 35) if index == 6 else (1.25, 30, 25)
    return dict(index=index, size=scale, spacing=spacing,
                tolerance_cm=OPEN_GROUND_SUPPORT_TOLERANCE_CM.get(index, OPEN_GROUND_SUPPORT_TOLERANCE_DEFAULT_CM),
                burial_cm=0, wobble=RIBBON_CONTOUR_WOBBLE_TURNS)


def admit_anywhere(x, y, ordinal):
    """The world-wide family kit's admission: any position inside the landblock. Family
    classification and the shared masks decide the rest downstream."""
    return 0 <= x < 19200 and 0 <= y < 19200


def _lattice(rules):
    grid = rules["grid_cm"]
    for iy,base_y in enumerate(range(grid//2,19200,grid)):
        for ix,base_x in enumerate(range(grid//2,19200,grid)):
            yield iy*rules["ordinal_stride"]+ix,base_x,base_y


def _ladder_species(ladder, roll):
    return next(index for cutoff,index in ladder if roll < cutoff)


def shelf_stream(word, admit):
    """Broad slate anchors with their shelf-band partner and gravel chips. ``admit(x, y,
    ordinal)`` gates the anchor before its noise roll and each member before it is emitted;
    the RNG sequence does not depend on the gate."""
    rules = STREAM_RULES["shelves"]
    grid,salt = rules["grid_cm"],rules["seed_salt"]
    constant,patch_weight,transition_weight = rules["admission"]
    for anchor,base_x,base_y in _lattice(rules):
        ordinal = rules["ordinal_base"]+anchor
        rng = random.Random(word*65537 ^ ordinal ^ salt)
        x = base_x+rng.randint(-grid//2,grid//2)
        y = base_y+rng.randint(-grid//2,grid//2)
        if not admit(x,y,ordinal):
            continue
        patch = patch_value(word,x,y,salt)
        transition = scour_transition_value(word,x,y,patch)
        if (patch < rules["patch_threshold"] or transition < rules["transition_threshold"] or
                rng.random() > constant+patch_weight*patch+transition_weight*transition):
            continue
        yield ordinal,rules["species"],x,y
        # Some anchors extend into one short overlapping shelf band.  Offset along the
        # same world-space wind axis used by the material, at a spacing derived from the
        # authored shelf footprint; every member still passes the normal terrain,
        # scenery, exclusion, support, and spacing gates downstream.
        if rng.random() < .64:
            direction = -1 if rng.random() < .5 else 1
            distance = rng.randint(360,650)
            axis_length = math.hypot(.83,.55)
            shelf_x = x+round(direction*.83/axis_length*distance)
            shelf_y = y+round(direction*.55/axis_length*distance)
            band_ordinal = rules["band_ordinal_base"]+anchor
            if (0 <= shelf_x < 19200 and 0 <= shelf_y < 19200 and
                    admit(shelf_x,shelf_y,band_ordinal)):
                yield band_ordinal,rules["species"],shelf_x,shelf_y
        # One or two much smaller fragments bind the broad cap to the local
        # gravel deposit without increasing general-purpose ground clutter.
        companion_count = 1+int(rng.random() < .52)
        phase = rng.random()*math.tau
        for member in range(companion_count):
            radius = rng.randint(250,520)
            angle = phase+rng.uniform(-1.10,1.10)
            chip_x = x+round(math.cos(angle)*radius)
            chip_y = y+round(math.sin(angle)*radius)
            chip_ordinal = rules["chip_ordinal_base"]+anchor*3+member
            if (0 <= chip_x < 19200 and 0 <= chip_y < 19200 and
                    admit(chip_x,chip_y,chip_ordinal)):
                yield chip_ordinal,rules["chip_species"],chip_x,chip_y


def herb_stream(word, admit):
    """Lore-plant pockets: one species per pocket, two or three pieces around a centre."""
    rules = STREAM_RULES["herbs"]
    grid,salt = rules["grid_cm"],rules["seed_salt"]
    constant,patch_weight = rules["admission"]
    for anchor,base_x,base_y in _lattice(rules):
        first_ordinal = rules["ordinal_base"]+anchor*rules["ordinal_members"]
        rng = random.Random(word*65537 ^ first_ordinal ^ salt)
        center_x = base_x+rng.randint(-grid//2,grid//2)
        center_y = base_y+rng.randint(-grid//2,grid//2)
        if not admit(center_x,center_y,first_ordinal):
            continue
        patch = patch_value(word,center_x,center_y,salt)
        if patch < rules["patch_threshold"] or rng.random() > constant+patch_weight*patch:
            continue
        species = _ladder_species(rules["species_ladder"],rng.random())
        count = 2+int(rng.random() < .55)
        phase = rng.random()*math.tau
        for member in range(count):
            radius = rng.randint(0,55) if member == 0 else rng.randint(110,245)
            angle = phase+rng.uniform(-1.5,1.5)
            x = center_x+round(math.cos(angle)*radius)
            y = center_y+round(math.sin(angle)*radius)
            if admit(x,y,first_ordinal+member):
                yield first_ordinal+member,species,x,y


def grass_stream(word, admit):
    """Grass clusters: a quiet centre and scattered satellites, each rolling its own species.
    A member the gate rejects skips its species roll, so the gate shapes the sequence."""
    rules = STREAM_RULES["grass"]
    grid,salt = rules["grid_cm"],rules["seed_salt"]
    constant,patch_weight = rules["admission"]
    for anchor,base_x,base_y in _lattice(rules):
        first_ordinal = rules["ordinal_base"]+anchor*rules["ordinal_members"]
        rng = random.Random(word*65537 ^ first_ordinal ^ salt)
        center_x = base_x+rng.randint(-grid//2,grid//2)
        center_y = base_y+rng.randint(-grid//2,grid//2)
        if not admit(center_x,center_y,first_ordinal):
            continue
        patch = patch_value(word,center_x,center_y,salt)
        if patch < rules["patch_threshold"] or rng.random() > constant+patch_weight*patch:
            continue
        count = (4+int(rng.random() < .62)+int(rng.random() < .48*patch)+
                 int(rng.random() < .34*patch))
        phase = rng.random()*math.tau
        for member in range(count):
            radius = rng.randint(0,50) if member == 0 else rng.randint(120,455)
            angle = phase+rng.uniform(-math.pi,math.pi)
            x = center_x+round(math.cos(angle)*radius)
            y = center_y+round(math.sin(angle)*radius)
            if not admit(x,y,first_ordinal+member):
                continue
            yield first_ordinal+member,_ladder_species(rules["species_ladder"],rng.random()),x,y


def stone_stream(word, admit):
    """Individual melt-seam stones, one jittered candidate per lattice cell."""
    rules = STREAM_RULES["stones"]
    grid,salt = rules["grid_cm"],rules["seed_salt"]
    constant,patch_weight = rules["admission"]
    for anchor,base_x,base_y in _lattice(rules):
        ordinal = rules["ordinal_base"]+anchor
        rng = random.Random(word*65537 ^ ordinal ^ salt)
        x = base_x+rng.randint(-grid//2,grid//2)
        y = base_y+rng.randint(-grid//2,grid//2)
        if not admit(x,y,ordinal):
            continue
        patch = patch_value(word,x,y,salt)
        if rng.random() > constant+patch_weight*patch:
            continue
        yield ordinal,rules["species"],x,y


def open_ground_admitted(index, rock, seed, scenery_mask, x, y):
    """The surface admission every candidate outside the curated foreground passes: authored
    stone is an exposure through snow, so it takes the blended melt seam between snow and
    exposed terrain and leaves broad BarrenRock faces undressed; conifer litter needs retained
    scenery nearby; the lore plants and the shrub/mat pockets have their own rock ceilings."""
    from tools.biome.desert_corner_v1 import _near_scenery
    if index == 4:
        return .18 <= rock <= .68 and seed[12]/255 <= .34
    if index == 5:
        return _near_scenery(scenery_mask,x,y)
    if index in (9,10):
        return .08 <= rock <= .68 and seed[12]/255 <= .24+.24*(1-rock)
    if index == 11:
        return rock <= .70 and seed[12] <= 205
    if index == 12:
        return rock <= .78 and seed[12] <= 190
    if index == 13:
        return seed[12] <= 210
    if index == 14:
        return rock >= .52 and seed[12] <= 205
    if index in (2,3):
        # Shrub/mat pockets are sparser than grass, especially on exposed faces.
        return not (rock > .75 and seed[13] > 96)
    return True


def contour_yaw(rise_x, rise_y, seed, wobble_turns):
    """The long axis follows the local contour with a small deterministic wobble, so
    neighbouring pieces read as bands rather than a scatter."""
    from tools.biome import contracts_v1 as c
    contour_turn = math.atan2(rise_y,rise_x)/math.tau+.25
    return c._turn_i16(contour_turn+(seed[9]/255-.5)*wobble_turns)


def surface_variant(index, rock, seed):
    """Keep the snow foliage, but give exposed ground a legible size hierarchy."""
    scale = 1.45+seed[8]/255*.75
    size = seed[8]/255
    if index == 9:
        return index,.78+.22*size
    if index == 10:
        return index,.82+.24*size
    if index == 11:
        return index,.88+.28*size
    if index == 12:
        return index,1.00+.30*size
    if index == 13:
        return index,.72+.28*size
    if index == 14:
        return index,.68+.27*size
    if index == 15:
        return index,1.30+.50*size
    if rock <= .75:
        return index,scale
    if index == 3:
        # The low radial juniper read as a little rock in dirt. Retain it in snow,
        # and use a branching silhouette or seedheads on exposed ground instead.
        index = 2 if seed[14] < 96 else 1
    if index == 8:
        index = 6
    if index in (0,1,2,6,7):
        # Fewer plants, with visibly distinct small, medium and tall individuals.
        if seed[15] > 174:
            return None
        size = seed[8]/255
        if index == 7:
            scale = .85+.40*size
        else:
            scale = 1.35+.95*size if index == 0 else 1.20+.80*size
    elif index == 4:
        if seed[15] > 165:
            return None
        scale = .90+1.20*seed[8]/255
    return index,scale
