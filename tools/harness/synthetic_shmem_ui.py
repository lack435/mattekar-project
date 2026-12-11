"""Synthetic packers for native UI channels (ADR 0046 P1 UI gallery).

Each packer is the inverse of the matching stack parser (stack/shared_state_magic.py,
shared_state_player.py, shared_state_preworld.py) and writes real protocol bytes the UE
reader validates exactly as it validates the bridge's. A packer owns its channel's seqlock
word -- the offset differs between channels -- and follows the producer protocol: the odd
value while writing, the new even value once stable. seq=0 zeroes the channel and leaves it
"never published", which every reader ignores.

The contextual-window packers (vendor, external, crafting, housing_context) take an active
keyword: active=False is the valid "no window" publish the gallery rests them with.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass, replace

try:
    from . import ac1_shmem as ac
    from . import external_v43 as external
    from . import synthetic_shmem_character as character
except ImportError:  # direct script execution
    import ac1_shmem as ac
    import external_v43 as external
    import synthetic_shmem_character as character


@dataclass(frozen=True)
class MagicSpell:
    spell_id: int
    name: str
    description: str = ""
    school: int = 1
    level: int = 1
    learned: bool = True
    icon_id: int = 0
    helpful: bool = True  # the client's helpful bit (CSpellBase bitfield 0x04)
    bitfield: int = 0  # more CSpellBase bitfield bits (0x08 self, 0x10 reversed, 0x2000 fellowship)
    scarab_level: int = 0  # v125: the scarab level (1-10) that keys the icon's level bubble


@dataclass(frozen=True)
class MagicEffect:
    """An active enchantment of a spell in the same snapshot. A positive duration makes it
    timed; zero makes it source-sustained (no timer), as the protocol requires."""
    raw_enchantment_id: int
    spell_id: int
    helpful: bool = True
    duration_seconds: float = 0.0
    remaining_seconds: float = 0.0
    source_iid: int = 0  # the item or caster sustaining it; 0: the player


@dataclass(frozen=True)
class Contract:
    contract_id: int
    name: str
    stage: int = 2
    description: str = ""
    progress: str = ""
    contact_start: str = ""
    contact_end: str = ""


@dataclass(frozen=True)
class InventoryItem:
    """One node of the player's inventory graph. parent_iid 0 is the player's main pack; a
    nonzero wield_location makes the item wielded (equipped on the player). valid_locations is
    where it may be worn (0: where it is worn, or nowhere)."""
    iid: int
    name: str
    parent_iid: int = 0
    ordinal: int = 0
    container: bool = False
    item_capacity: int = 0
    container_capacity: int = 0
    stack_size: int = 1
    max_stack_size: int = 1
    wield_location: int = 0
    icon_id: int = 0x060029C2
    wcid: int = 0  # 0 = a unique placeholder; payment and vendor matching need the real one
    valid_locations: int = 0
    # v104 units (a salvage bag's, a kit's uses); max_structure 0 publishes none.
    structure: int = 0
    max_structure: int = 0
    # The material (ACE MaterialType); nonzero, or material_known (an item with none, as a pyreal),
    # publishes it (META_MATERIAL_WORKMANSHIP), which salvage reads.
    material: int = 0
    material_known: bool = False
    # v135 (#2679): the item's shared cooldown group (0: none); pack_item_cooldowns says it is running.
    cooldown_id: int = 0
    # v140 (#2914): the item's coverage layers (retail's ClothingPriority); 0 for anything but armour and clothing.
    clothing_priority: int = 0
    # The retail UI_EFFECT_TYPE mask (1 magical, 0x20 fire, ...): the icon's magical/elemental effect.
    ui_effects: int = 0


@dataclass(frozen=True)
class FellowshipMember:
    """object_id 0 names the player (the publisher supplies its iid)."""
    object_id: int
    name: str
    level: int = 50
    xp_share_percent: int = 25
    health: tuple = (150, 150)
    stamina: tuple = (170, 170)
    mana: tuple = (190, 190)


@dataclass(frozen=True)
class AllegianceMember:
    """object_id 0 names the player (the publisher supplies its iid)."""
    object_id: int
    name: str
    title: str = "Squire"
    rank: int = 1
    level: int = 20
    xp_produced: int = 0


@dataclass(frozen=True)
class Friend:
    object_id: int
    name: str
    online: bool = False


@dataclass(frozen=True)
class Squelch:
    name: str
    account: bool = False


@dataclass(frozen=True)
class HousingPayment:
    wcid: int
    required: int
    paid: int
    singular: str
    plural: str


@dataclass(frozen=True)
class House:
    """An owned property: the snapshot fields the Housing tab renders."""
    house_type: int = 2
    cell_id: int = 0
    origin: tuple = (0.0, 0.0, 0.0)
    purchase_time: int = 0
    maintenance_time: int = 0
    purchase: tuple = ()
    maintenance: tuple = ()


@dataclass(frozen=True)
class HousingGuest:
    iid: int
    name: str
    storage: bool = False


@dataclass(frozen=True)
class VendorItem:
    """One vendor row. category is stock (quantity None = unlimited), recent (recently
    sold), or sell (a player sell candidate; an unaccepted one is listed only under SHOW
    UNSAFE/REJECTED). item_type is the item's ItemType bits (the Vendor's category filter,
    #2403); 0 shows only under All."""
    iid: int
    name: str
    category: str = "stock"
    unit_price: int = 100
    unit_value: int | None = None
    quantity: int | None = 1
    accepted: bool = True
    wcid: int = 0
    icon_id: int = 0x060029C2
    item_type: int = 0


def abi_max_text(width: int, prefix: str = "") -> str:
    """The longest text a width-byte NUL-terminated field holds: ASCII, width-1 bytes,
    W/M-heavy so it is as wide as rendered text gets."""
    body = prefix + "WM" * width
    return body[:width - 1]


def _check_seq(seq: int) -> None:
    if seq < 0 or seq > 0xFFFFFFFF or seq & 1:
        raise ValueError(f"seq must be an even uint32 (0 = never published), got {seq}")


def _pack_text(region, off: int, text: str, width: int) -> None:
    encoded = text.encode("ascii", "replace")[:width - 1]
    region[off:off + width] = encoded + b"\0" * (width - len(encoded))


def _begin(region, off: int, size: int, seq: int) -> None:
    """Mark the channel write-in-progress and clear everything after the seq word, so a
    shorter publish never inherits stale records."""
    struct.pack_into("<I", region, off, (seq - 1) & 0xFFFFFFFF)
    region[off + 4:off + size] = bytes(size - 4)


def pack_magic(region, *, seq: int, player_iid: int = 0, generation: int = 0,
               spells: tuple = (), effects: tuple = (), valid: bool = True,
               reserved: int = 0, observed_client_ms: int | None = None) -> None:
    """Publish the ADR 0035 Magic snapshot. valid=False is the retail "no data" publish:
    no player, no records. observed_client_ms stamps the client clock the countdowns were taken
    at (v127, with its flag); a nonzero reserved word without that flag is a malformed publish."""
    off = ac.MAGIC_EXTENSION_OFF
    size = ac.MAGIC_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        region[off:off + size] = bytes(size)
        return
    if not valid:
        spells, effects, player_iid, generation = (), (), 0, 0
    if len(spells) > ac.MAGIC_MAX_SPELLS or len(effects) > ac.MAGIC_MAX_EFFECTS:
        raise ValueError("Magic snapshot exceeds its bounded channel")
    learned = sum(1 for spell in spells if spell.learned)
    if learned > ac.MAGIC_MAX_LEARNED_SPELLS:
        raise ValueError("Magic snapshot exceeds the learned-spell cap")
    helpful = sum(1 for effect in effects if effect.helpful)
    flags = ac.AC_MAGIC_VALID | ac.AC_MAGIC_COMPLETE if valid else 0
    if observed_client_ms is not None:
        flags |= ac.AC_MAGIC_OBSERVED_TIME_VALID
        reserved = observed_client_ms & 0xFFFFFFFF
    _begin(region, off, size, seq)
    struct.pack_into(
        "<15I", region, off + 4,
        ac.AC_MAGIC_SCHEMA, size, flags, player_iid,
        generation & 0xFFFFFFFF, generation >> 32, 0, 0,
        len(spells), learned, len(effects), len(effects),
        helpful, len(effects) - helpful, reserved)
    for index, spell in enumerate(spells):
        record = off + 64 + index * ac.MAGIC_SPELL_SIZE
        spell_flags = ac.AC_MAGIC_SPELL_METADATA_VALID
        if spell.learned:
            spell_flags |= ac.AC_MAGIC_SPELL_LEARNED
        if len(spell.description.encode("ascii", "replace")) >= ac.MAGIC_SPELL_DESC_MAX:
            # Cut at the field's width, as the bridge flags it.
            spell_flags |= ac.AC_MAGIC_SPELL_DESCRIPTION_TRUNCATED
        struct.pack_into(
            "<8I3i", region, record,
            spell.spell_id, spell.icon_id, spell.level, spell_flags, spell.school,
            0, (0x04 if spell.helpful else 0) | spell.bitfield, 0, 0, 0, index)
        struct.pack_into("<I", region, record + 300, spell.scarab_level)
        _pack_text(region, record + 44, spell.name, ac.MAGIC_SPELL_NAME_MAX)
        _pack_text(region, record + 44 + ac.MAGIC_SPELL_NAME_MAX, spell.description,
                   ac.MAGIC_SPELL_DESC_MAX)
    for index, effect in enumerate(effects):
        record = off + ac.MAGIC_EFFECTS_REL_OFF + index * ac.MAGIC_EFFECT_SIZE
        timed = effect.duration_seconds > 0.0
        effect_flags = ac.AC_MAGIC_EFFECT_HELPFUL if effect.helpful else ac.AC_MAGIC_EFFECT_HARMFUL
        effect_flags |= (ac.AC_MAGIC_EFFECT_TIMING_VALID if timed
                         else ac.AC_MAGIC_EFFECT_SOURCE_SUSTAINED)
        struct.pack_into(
            "<6Ii2I3f", region, record,
            effect.raw_enchantment_id, effect.spell_id, 0, effect.source_iid or player_iid, effect_flags,
            0, 1, 0, 0, 0.0,
            effect.duration_seconds if timed else 0.0,
            effect.remaining_seconds if timed else 0.0)
    struct.pack_into("<I", region, off, seq)


def _pack_contract_action_state(region, *, seq: int, player_iid: int) -> None:
    # The UE Journal reader rejects a snapshot unless this independently seqlocked action
    # state is coherent and names the same player, so every Contracts publish carries it.
    off = ac.CONTRACT_ACTION_STATE_OFF
    size = ac.CONTRACT_ACTION_STATE_SIZE
    if seq == 0:
        region[off:off + size] = bytes(size)
        return
    _begin(region, off, size, seq)
    struct.pack_into("<5I", region, off + 4,
                     ac.AC_CONTRACT_ACTION_STATE_SCHEMA, size, 1, 1, player_iid)
    struct.pack_into("<I", region, off, seq)


def pack_contracts(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                   contracts: tuple = (), source_count: int | None = None,
                   valid: bool = True, reserved: int = 0) -> None:
    """Publish the ADR 0037 Contracts snapshot plus its contract-action state. A
    source_count above len(contracts) is the bounded-view overflow the bridge reports."""
    off = ac.JOURNAL_EXTENSION_OFF
    size = ac.JOURNAL_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        region[off:off + size] = bytes(size)
        _pack_contract_action_state(region, seq=0, player_iid=0)
        return
    if not valid:
        contracts, player_iid, generation, source_count = (), 0, 0, 0
    if len(contracts) > ac.JOURNAL_MAX_CONTRACTS:
        raise ValueError("Contracts snapshot exceeds its bounded channel")
    if source_count is None:
        source_count = len(contracts)
    if source_count < len(contracts):
        raise ValueError("source_count cannot be below the published contract count")
    overflow_count = source_count - len(contracts)
    flags = 0
    if valid:
        flags = ac.AC_JOURNAL_VALID | ac.AC_JOURNAL_COMPLETE
        if overflow_count:
            flags |= ac.AC_JOURNAL_OVERFLOW
    _pack_contract_action_state(region, seq=seq, player_iid=player_iid)
    _begin(region, off, size, seq)
    struct.pack_into(
        "<13Id", region, off + 4,
        ac.AC_JOURNAL_SCHEMA, size, flags, player_iid,
        generation & 0xFFFFFFFF, generation >> 32, 0, 0,
        source_count, len(contracts), overflow_count, reserved, 0, 0.0)
    name_max = ac.JOURNAL_CONTRACT_NAME_MAX
    desc_max = ac.JOURNAL_CONTRACT_DESC_MAX
    contact_max = ac.JOURNAL_CONTACT_NAME_MAX
    for index, contract in enumerate(contracts):
        record = off + 64 + index * ac.JOURNAL_CONTRACT_SIZE
        struct.pack_into(
            "<8I3d", region, record,
            contract.contract_id, contract.stage, ac.AC_JOURNAL_CONTRACT_METADATA_VALID,
            0, 0, 0, 0, 0, 0.0, 0.0, 0.0)
        text = record + 56
        _pack_text(region, text, contract.name, name_max)
        _pack_text(region, text + name_max, contract.description, desc_max)
        _pack_text(region, text + name_max + desc_max, contract.progress, desc_max)
        _pack_text(region, text + name_max + 2 * desc_max, contract.contact_start, contact_max)
        _pack_text(region, text + name_max + 2 * desc_max + contact_max,
                   contract.contact_end, contact_max)
    struct.pack_into("<I", region, off, seq)


# Every ADR 0034-0038 snapshot (Social, Titles, Housing) spells VALID as bit 0 and
# COMPLETE as bit 1; a valid publish of these channels is always complete.
_VALID_COMPLETE = 1 | 2


def _identity(valid: bool, player_iid: int, generation: int) -> tuple:
    """(bridge_epoch, player_epoch, player_iid, generation_lo, generation_hi) for a header
    that carries epochs: a valid publish names epoch 1 (the synthetic bridge's), an
    unavailable one carries no identity at all."""
    if not valid:
        return 0, 0, 0, 0, 0
    return 1, 1, player_iid, generation & 0xFFFFFFFF, generation >> 32


def _as_player(member, player_iid: int):
    return replace(member, object_id=player_iid) if member.object_id == 0 else member


def _zero(region, off: int, size: int) -> None:
    region[off:off + size] = bytes(size)


def pack_inventory_snapshot(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                            items: tuple = (), valid: bool = True, complete: bool = True,
                            declared_count: int | None = None, burden: tuple = (40, 1000),
                            encumbrance: int = 0, item_capacity: int = 102,
                            container_capacity: int = 7, heritage_group: int | None = None,
                            aetheria_bitfield: int | None = None, gender: int | None = None,
                            pk_status: int | None = None) -> None:
    """Publish the ADR 0017 player inventory graph. complete=False with declared_count above
    len(items) is the bridge's still-enumerating publish; valid=False carries no graph. The
    extension directory is the region's (initialize_region), never rewritten here.
    heritage_group / aetheria_bitfield (v102) publish behind their KNOWN bits on a valid
    snapshot, aetheria only with a heritage (as the bridge does); None leaves them unknown.
    gender (1 Male, 2 Female) and pk_status (1 Non-Player Killer, 2 Player Killer, 3 Player
    Killer Lite) (v199) publish the same way, each on its own."""
    off = ac.INVENTORY_SNAPSHOT_OFF
    size = ac.INVENTORY_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    if not valid:
        items, complete, player_iid, declared_count = (), False, 0, 0
    if len(items) > ac.INVENTORY_MAX_NODES:
        raise ValueError("inventory snapshot exceeds its bounded channel")
    if declared_count is None:
        declared_count = len(items)
    if declared_count < len(items) or (complete and declared_count != len(items)):
        raise ValueError("declared_count must cover the nodes, exactly when complete")
    by_iid = {item.iid: item for item in items}

    def depth(item: InventoryItem) -> int:
        hops = 0
        while item.parent_iid:
            item = by_iid[item.parent_iid]
            hops += 1
        return hops

    main = [i for i in items if not i.parent_iid and not i.wield_location]
    main_items = sum(1 for i in main if not i.container)
    main_containers = len(main) - main_items
    wielded = sum(1 for i in items if i.wield_location)
    flags = 0
    if valid:
        flags = ac.AC_INVENTORY_SNAPSHOT_VALID
        if complete:
            flags |= ac.AC_INVENTORY_SNAPSHOT_COMPLETE
    traits = (0, 0)
    if valid and heritage_group:
        flags |= (ac.AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN |
                  ac.AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN)
        traits = (heritage_group, aetheria_bitfield or 0)
    identity = (gender or 0, pk_status or 0) if valid else (0, 0)
    if identity[0]:
        flags |= ac.AC_INVENTORY_SNAPSHOT_GENDER_KNOWN
    if identity[1]:
        flags |= ac.AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN
    _begin(region, off, size, seq)
    struct.pack_into(
        "<22I", region, off + 4,
        1, size, 1 if valid else 0, generation & 0xFFFFFFFF, generation >> 32, flags,
        declared_count, len(items), len(main), wielded, len(items) - wielded,
        burden[0], burden[1], encumbrance,
        max(item_capacity - main_items, 0), max(container_capacity - main_containers, 0),
        item_capacity, container_capacity, 0, 0, player_iid, player_iid)
    struct.pack_into("<4I", region, off + 92, *traits, *identity)
    metadata = (ac.AC_INVENTORY_META_NAME | ac.AC_INVENTORY_META_WIELD |
                ac.AC_INVENTORY_META_CAPACITY | ac.AC_INVENTORY_META_STACK |
                ac.AC_INVENTORY_META_ICONS)
    for index, item in enumerate(items):
        node = off + 128 + index * ac.INVENTORY_NODE_SIZE
        if item.wield_location:
            parent, parent_kind, slot_kind = (player_iid, ac.AC_INVENTORY_PARENT_WIELDER,
                                              ac.AC_INVENTORY_SLOT_WIELDED)
        else:
            parent = item.parent_iid or player_iid
            parent_kind = (ac.AC_INVENTORY_PARENT_CONTAINER if item.parent_iid
                           else ac.AC_INVENTORY_PARENT_PLAYER)
            slot_kind = (ac.AC_INVENTORY_SLOT_CONTAINER if item.container
                         else ac.AC_INVENTORY_SLOT_ITEM)
        struct.pack_into(
            "<28I", region, node,
            item.iid, item.wcid or 1000 + index, parent, parent_kind, item.ordinal, depth(item),
            0, 0, 1 if item.wield_location else 0, item.valid_locations or item.wield_location,
            item.wield_location,
            item.item_capacity, item.container_capacity, item.stack_size,
            item.max_stack_size, 0, 0, item.material, 0, item.icon_id, 0, 0, 0, 0,
            metadata | (ac.AC_INVENTORY_META_STRUCTURE if item.max_structure else 0)
            | (ac.AC_INVENTORY_META_MATERIAL_WORKMANSHIP if item.material or item.material_known else 0)
            | ac.AC_INVENTORY_META_COOLDOWN | ac.AC_INVENTORY_META_CLOTHING_PRIORITY, item.ui_effects, 0,
            slot_kind)
        struct.pack_into("<4I", region, node + 112, item.structure, item.max_structure, item.cooldown_id,
                         item.clothing_priority)
        _pack_text(region, node + 128, item.name, ac.INVENTORY_NAME_MAX)
    struct.pack_into("<I", region, off, seq)


def pack_item_cooldowns(region, *, seq: int, player_iid: int = 0, valid: bool = True,
                        cooldowns: tuple = ()) -> None:
    """Publish the v135 active item cooldowns (#2679): (cooldown_id, duration, remaining) per running group."""
    off = ac.ITEM_COOLDOWNS_OFF
    _begin(region, off, ac.ITEM_COOLDOWNS_SIZE, seq)
    struct.pack_into("<3I", region, off + 4, ac.AC_ITEM_COOLDOWNS_VALID if valid else 0, player_iid,
                     len(cooldowns))
    for index, (cooldown_id, duration, remaining) in enumerate(cooldowns):
        struct.pack_into("<IffI", region, off + 16 + index * ac.ITEM_COOLDOWN_SIZE,
                         cooldown_id, duration, remaining, 0)
    struct.pack_into("<I", region, off, seq)


def pack_character(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                   valid: bool = True, skill_credits: int | None = None, level: int | None = None,
                   total_xp: int | None = None, available_xp: int | None = None,
                   vitae: tuple[float, int, int] | None = None) -> None:
    """Publish the ADR 0018 character snapshot: the synthetic_shmem_character records under
    this seq and generation, or (valid=False) the header-only no-data publish. skill_credits
    replaces the records' unspent skill credits (8), for the menu bar's Character tooltip (#2225); level,
    total_xp and available_xp replace the header's (42, 5,000,000, 1,250,000), for the
    experience bar (#2624); vitae (multiplier, pool, threshold) publishes a vitae penalty
    (v148, #3311)."""
    off = ac.CHARACTER_SNAPSHOT_OFF
    size = ac.CHARACTER_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    _begin(region, off, size, seq)
    if valid:
        scratch = bytearray(size)
        character.pack_character_snapshot(scratch, 0)
        struct.pack_into("<I", scratch, 12, player_iid)
        struct.pack_into("<2I", scratch, 24, generation & 0xFFFFFFFF, generation >> 32)
        if skill_credits is not None:
            # Header word 13: the available skill credits, after the level.
            struct.pack_into("<I", scratch, 52, skill_credits)
        # Header words 8-9 and 10-11: the total and available XP (64-bit); word 12: the level.
        if total_xp is not None:
            struct.pack_into("<Q", scratch, 32, total_xp)
        if available_xp is not None:
            struct.pack_into("<Q", scratch, 40, available_xp)
        if level is not None:
            struct.pack_into("<I", scratch, 48, level)
        if vitae is not None:
            # Header words 20-22 and flag 1 << 5 (AC_CHARACTER_SNAPSHOT_VITAE).
            flags = struct.unpack_from("<I", scratch, 8)[0]
            struct.pack_into("<I", scratch, 8, flags | (1 << 5))
            struct.pack_into("<f2I", scratch, 80, *vitae)
        region[off + 4:off + size] = scratch[4:]
        # v107 (#1926): the helpful/harmful split for this same player and generation.
        character.pack_character_buff_split(region, ac.BUFF_SPLIT_OFF, player_iid=player_iid,
                                            generation=generation, seq=seq)
    else:
        struct.pack_into("<I", region, off + 4, 1)  # schema; no flags, identity, or counts
    struct.pack_into("<I", region, off, seq)


# The server's context word for a pending invite (any nonzero value; the reader requires one).
_INVITE_CONTEXT = 0x51


def pack_fellowship(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                    name: str = "", leader_iid: int = 0, members: tuple = (),
                    open_fellowship: bool = False, valid: bool = True,
                    reserved: int = 0, invite_from: str = "") -> None:
    """Publish the ADR 0034 Fellowship snapshot. No members is the not-in-a-fellowship
    state; leader_iid 0 makes the first member the leader; a nonzero reserved word is a
    coherent but malformed publish; invite_from names a pending invite to join a fellowship."""
    off = ac.SOCIAL_EXTENSION_OFF
    size = ac.SOCIAL_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    members = tuple(_as_player(member, player_iid) for member in members) if valid else ()
    if len(members) > ac.AC_FELLOWSHIP_MAX_MEMBERS:
        raise ValueError("Fellowship exceeds its member bound")
    flags = 0
    invite = valid and bool(invite_from)
    if valid:
        flags = _VALID_COMPLETE
        if members:
            flags |= ac.AC_SOCIAL_FELLOWSHIP_PRESENT
        if invite:
            flags |= ac.AC_SOCIAL_FELLOWSHIP_INVITE_PENDING
    fellowship_flags = 0
    if members:
        fellowship_flags = ac.AC_FELLOWSHIP_SHARE_XP
        if open_fellowship:
            fellowship_flags |= ac.AC_FELLOWSHIP_OPEN
    _begin(region, off, size, seq)
    struct.pack_into(
        "<15I", region, off + 4,
        ac.AC_SOCIAL_SCHEMA, size, flags, *_identity(valid, player_iid, generation), 0, 0,
        fellowship_flags, (leader_iid or members[0].object_id) if members else 0,
        len(members), _INVITE_CONTEXT if invite else 0, reserved)
    _pack_text(region, off + 64, name if members else "", ac.AC_SOCIAL_NAME_MAX)
    _pack_text(region, off + 128, invite_from if invite else "", ac.AC_SOCIAL_NAME_MAX)
    for index, member in enumerate(members):
        record = off + 192 + index * ac.SOCIAL_MEMBER_SIZE
        struct.pack_into(
            "<12I", region, record,
            member.object_id, member.level, 0, 0, 0,
            member.health[1], member.stamina[1], member.mana[1],
            member.health[0], member.stamina[0], member.mana[0], member.xp_share_percent)
        _pack_text(region, record + 48, member.name, ac.AC_SOCIAL_NAME_MAX)
    struct.pack_into("<I", region, off, seq)


def _pack_allegiance_member(region, off: int, member: AllegianceMember) -> None:
    struct.pack_into("<10I", region, off, member.object_id, member.rank, member.level,
                     1, 1, 0, member.xp_produced, 0, 0, 0)
    _pack_text(region, off + 40, member.name, ac.AC_SOCIAL_NAME_MAX)
    _pack_text(region, off + 40 + ac.AC_SOCIAL_NAME_MAX, member.title, ac.AC_SOCIAL_NAME_MAX)


def pack_allegiance(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                    name: str = "", self_member: AllegianceMember | None = None,
                    monarch: AllegianceMember | None = None,
                    patron: AllegianceMember | None = None, vassals: tuple = (),
                    total_members: int = 0, valid: bool = True,
                    invite_from: str = "") -> None:
    """Publish the ADR 0034 Allegiance snapshot. self_member=None is the not-sworn state;
    otherwise self_member is the player (object_id 0 or player_iid) and monarch is
    required (object_id 0 makes the player its own monarch). invite_from names a player
    waiting to swear allegiance to the player."""
    off = ac.ALLEGIANCE_SNAPSHOT_OFF
    size = ac.ALLEGIANCE_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    if not valid:
        self_member = None
    present = self_member is not None
    if not present:
        monarch, patron, vassals, name, total_members = None, None, (), "", 0
    elif monarch is None or self_member.object_id not in (0, player_iid):
        raise ValueError("a present Allegiance names the player and its monarch")
    else:
        self_member = _as_player(self_member, player_iid)
        monarch = _as_player(monarch, player_iid)
    if len(vassals) > ac.AC_ALLEGIANCE_MAX_VASSALS:
        raise ValueError("Allegiance exceeds its vassal bound")
    flags = 0
    invite = valid and bool(invite_from)
    if valid:
        flags = _VALID_COMPLETE
        if present:
            flags |= ac.AC_ALLEGIANCE_PRESENT
        if invite:
            flags |= ac.AC_ALLEGIANCE_SWEAR_INVITE_PENDING
    total_members = max(total_members, 1 + len(vassals)) if present else 0
    _begin(region, off, size, seq)
    struct.pack_into(
        "<19I", region, off + 4,
        ac.AC_SOCIAL_SCHEMA, size, flags, *_identity(valid, player_iid, generation), 0, 0,
        self_member.rank if present else 0, total_members, len(vassals),
        monarch.object_id if present else 0, patron.object_id if patron else 0,
        len(vassals), _INVITE_CONTEXT if invite else 0, 0, 0)
    _pack_text(region, off + 80, name, ac.AC_SOCIAL_NAME_MAX)
    _pack_text(region, off + 80 + ac.AC_SOCIAL_NAME_MAX, invite_from if invite else "",
               ac.AC_SOCIAL_NAME_MAX)
    for record, member in ((208, self_member), (376, monarch), (544, patron)):
        if member is not None:
            _pack_allegiance_member(region, off + record, member)
    for index, vassal in enumerate(vassals):
        _pack_allegiance_member(region, off + 712 + index * ac.ALLEGIANCE_MEMBER_SIZE, vassal)
    struct.pack_into("<I", region, off, seq)


def _pack_social_list(region, *, off: int, size: int, seq: int, player_iid: int,
                      generation: int, valid: bool, count: int, bound: int) -> None:
    """Begin a Friends or Squelch publish: the shared 64-byte header, rows left to the
    caller, seq still odd."""
    if count > bound:
        raise ValueError("list exceeds its bounded channel")
    flags = _VALID_COMPLETE if valid else 0
    _begin(region, off, size, seq)
    struct.pack_into(
        "<11I", region, off + 4,
        ac.AC_SOCIAL_SCHEMA, size, flags, *_identity(valid, player_iid, generation), 0, 0,
        count)


def pack_friends(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                 friends: tuple = (), valid: bool = True) -> None:
    """Publish the ADR 0034 Friends list."""
    off = ac.FRIENDS_SNAPSHOT_OFF
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, ac.FRIENDS_SNAPSHOT_SIZE)
        return
    friends = friends if valid else ()
    _pack_social_list(region, off=off, size=ac.FRIENDS_SNAPSHOT_SIZE, seq=seq,
                      player_iid=player_iid, generation=generation, valid=valid,
                      count=len(friends), bound=ac.AC_FRIENDS_MAX_ENTRIES)
    for index, friend in enumerate(friends):
        record = off + 64 + index * ac.FRIEND_ENTRY_SIZE
        struct.pack_into("<2I", region, record, friend.object_id,
                         ac.AC_FRIEND_ONLINE if friend.online else 0)
        _pack_text(region, record + 8, friend.name, ac.AC_SOCIAL_NAME_MAX)
    struct.pack_into("<I", region, off, seq)


def pack_squelch(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                 entries: tuple = (), valid: bool = True) -> None:
    """Publish the ADR 0034 Squelch list."""
    off = ac.SQUELCH_SNAPSHOT_OFF
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, ac.SQUELCH_SNAPSHOT_SIZE)
        return
    entries = entries if valid else ()
    _pack_social_list(region, off=off, size=ac.SQUELCH_SNAPSHOT_SIZE, seq=seq,
                      player_iid=player_iid, generation=generation, valid=valid,
                      count=len(entries), bound=ac.AC_SQUELCH_MAX_ENTRIES)
    for index, entry in enumerate(entries):
        record = off + 64 + index * ac.SQUELCH_ENTRY_SIZE
        struct.pack_into("<I", region, record, ac.AC_SQUELCH_ACCOUNT if entry.account else 0)
        _pack_text(region, record + 4, entry.name, ac.AC_SOCIAL_NAME_MAX)
    struct.pack_into("<I", region, off, seq)


def pack_titles(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                titles: tuple = (), display_title: int = 0, valid: bool = True) -> None:
    """Publish the ADR 0036 earned-title list; display_title is 0 or one of titles."""
    off = ac.TITLE_SNAPSHOT_OFF
    size = ac.TITLE_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    if not valid:
        titles, display_title = (), 0
    if len(titles) > ac.AC_TITLE_MAX_ENTRIES:
        raise ValueError("title list exceeds its bounded channel")
    flags = _VALID_COMPLETE if valid else 0
    _begin(region, off, size, seq)
    struct.pack_into(
        "<12I", region, off + 4,
        ac.AC_TITLE_SCHEMA, size, flags, *_identity(valid, player_iid, generation), 0, 0,
        display_title, len(titles))
    if titles:
        struct.pack_into(f"<{len(titles)}I", region, off + 64, *titles)
    struct.pack_into("<I", region, off, seq)


def _pack_housing_access(region, *, seq: int, player_iid: int, generation: int,
                         valid: bool, guests: tuple) -> None:
    off = ac.HOUSING_ACCESS_OFF
    size = ac.HOUSING_ACCESS_SIZE
    if seq == 0:
        _zero(region, off, size)
        return
    if len(guests) > ac.AC_HOUSING_MAX_GUESTS:
        raise ValueError("guest list exceeds its bounded channel")
    flags = _VALID_COMPLETE if valid else 0
    _begin(region, off, size, seq)
    struct.pack_into(
        "<15I", region, off + 4,
        ac.AC_HOUSING_ACCESS_SCHEMA, size, flags, *_identity(valid, player_iid, generation),
        0, 0, ac.AC_HOUSING_HAR_VERSION if valid else 0, ac.AC_HOUSING_HAR_OPEN if valid else 0,
        0, len(guests), 0)
    for index, guest in enumerate(guests):
        record = off + 64 + index * 72
        struct.pack_into("<2I", region, record, guest.iid,
                         ac.AC_HOUSING_GUEST_STORAGE if guest.storage else 0)
        _pack_text(region, record + 8, guest.name, 64)
    struct.pack_into("<I", region, off, seq)


def pack_housing(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                 house: House | None = None, guests: tuple = (), valid: bool = True) -> None:
    """Publish the ADR 0038 property snapshot plus its access (guest) record. house=None
    is the authoritative no-house state."""
    off = ac.HOUSING_EXTENSION_OFF
    size = ac.HOUSING_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        _pack_housing_access(region, seq=0, player_iid=0, generation=0, valid=False,
                             guests=())
        return
    if not valid:
        house, guests = None, ()
    if house is not None and max(len(house.purchase), len(house.maintenance)) > \
            ac.HOUSING_MAX_PAYMENTS:
        raise ValueError("Housing payments exceed their bound")
    flags = _VALID_COMPLETE if valid else 0
    _pack_housing_access(region, seq=seq, player_iid=player_iid, generation=generation,
                         valid=valid, guests=guests if house is not None else ())
    _begin(region, off, size, seq)
    struct.pack_into("<10I", region, off + 4, ac.AC_HOUSING_SCHEMA, size,
                     flags | (ac.AC_HOUSING_HAS_HOUSE if house is not None else 0),
                     *_identity(valid, player_iid, generation), 0, 0)
    if house is not None:
        struct.pack_into(
            "<5I3f5I", region, off + 44,
            house.purchase_time, house.maintenance_time, house.house_type, 0, house.cell_id,
            *house.origin, len(house.purchase), len(house.maintenance),
            ac.AC_HOUSING_HOOK_VISIBILITY_VISIBLE, 1, 0)
        _pack_payments(region, off, house.purchase, house.maintenance)
    struct.pack_into("<I", region, off, seq)


def _pack_payments(region, off: int, purchase: tuple, maintenance: tuple) -> None:
    """The purchase then maintenance HousingPayment rows the property snapshot and the
    marker profile both carry at +96 (the caller checks the bound before it begins)."""
    for base, payments in ((96, purchase),
                           (96 + ac.HOUSING_MAX_PAYMENTS * ac.HOUSING_PAYMENT_SIZE,
                            maintenance)):
        for index, payment in enumerate(payments):
            record = off + base + index * ac.HOUSING_PAYMENT_SIZE
            struct.pack_into("<4I", region, record, payment.wcid, payment.required,
                             payment.paid, 0)
            _pack_text(region, record + 16, payment.singular, 64)
            _pack_text(region, record + 80, payment.plural, 64)


_VENDOR_CATEGORIES = {
    "stock": ac.AC_VENDOR_ITEM_STOCK,
    "recent": ac.AC_VENDOR_ITEM_RECENTLY_SOLD,
    "sell": ac.AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE,
}
_UNLIMITED = 0xFFFFFFFF


def _vendor_item_words(item: VendorItem, ordinal: int, currency_wcid: int) -> tuple:
    flags = _VENDOR_CATEGORIES[item.category]
    if item.quantity is None:
        if item.category != "stock":
            raise ValueError("only stock can be unlimited")
        flags |= ac.AC_VENDOR_ITEM_UNLIMITED
        quantity = _UNLIMITED
    else:
        quantity = item.quantity
    if item.category == "sell":
        flags |= ac.AC_VENDOR_ITEM_ACCEPTED if item.accepted else ac.AC_VENDOR_ITEM_REJECTED_TYPE
    # A sell candidate shows its total; stock and recently sold rows show the unit price.
    total = min(item.unit_price * (1 if item.quantity is None else quantity), _UNLIMITED)
    return (item.iid, item.wcid or 2000 + ordinal, ordinal, flags, quantity, quantity,
            item.unit_price, total, currency_wcid, item.icon_id, 0, 0, item.item_type,
            ac.AC_INVENTORY_META_NAME | ac.AC_INVENTORY_META_ICONS, 0, 0)


def pack_vendor_snapshot(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                         items: tuple = (), active: bool = True, valid: bool = True,
                         complete: bool = True, declared_count: int | None = None,
                         alternate_currency: bool = False,
                         vendor_name: str = "Synthetic Shopkeeper",
                         currency_name: str = "Pyreal", currency_wcid: int = 273,
                         available_currency: int = 7848,
                         vendor_iid: int = 0x70000001) -> None:
    """Publish the ADR 0017 read-only vendor session. The header names no player (player
    is accepted for the PACKERS signature). The session generation follows the snapshot
    generation, so each publish is a new session that never regresses. complete=False with
    declared_count above len(items) is the still-loading publish; valid=False carries
    nothing. The extension directory is the region's, never rewritten here."""
    off = ac.VENDOR_SNAPSHOT_OFF
    size = ac.VENDOR_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    if not valid:
        active, complete = False, False
    if not active:
        items = ()
    if len(items) > ac.VENDOR_MAX_ITEMS:
        raise ValueError("vendor snapshot exceeds its bounded channel")
    if declared_count is None:
        declared_count = len(items)
    if declared_count < len(items) or (complete and declared_count != len(items)):
        raise ValueError("declared_count must cover the items, exactly when complete")
    counts = [sum(1 for item in items if item.category == category)
              for category in _VENDOR_CATEGORIES]
    if alternate_currency and counts[1]:
        raise ValueError("an alternate-currency vendor lists no recently sold items")
    flags = 0
    if valid:
        flags = ac.AC_VENDOR_SNAPSHOT_VALID
        flags |= ac.AC_VENDOR_SNAPSHOT_COMPLETE if complete else 0
        flags |= ac.AC_VENDOR_SNAPSHOT_ACTIVE if active else 0
        flags |= ac.AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY if alternate_currency else 0
    _begin(region, off, size, seq)
    struct.pack_into(
        "<26I2f3I", region, off + 4,
        2, size, 1, generation & 0xFFFFFFFF, generation >> 32, flags,
        declared_count, len(items), *counts, vendor_iid if active else 0, currency_wcid,
        max(generation, 1) & 0xFFFFFFFF, 0, available_currency, 0, 0, 0, 0, 0, 0,
        _UNLIMITED, 0, 0x7FFFFFFF, 1, 0.9, 1.35, 1 if active else 0, 0, 0)
    _pack_text(region, off + 128, currency_name, ac.AC_VENDOR_NAME_MAX)
    _pack_text(region, off + 192, vendor_name if active else "", ac.AC_VENDOR_NAME_MAX)
    ordinals = dict.fromkeys(_VENDOR_CATEGORIES, 0)
    for index, item in enumerate(items):
        record = off + ac.VENDOR_SNAPSHOT_HEADER_SIZE + index * ac.VENDOR_ITEM_SIZE
        struct.pack_into("<16I", region, record,
                         *_vendor_item_words(item, ordinals[item.category], currency_wcid))
        ordinals[item.category] += 1
        _pack_text(region, record + 64, item.name, ac.AC_VENDOR_NAME_MAX)
        struct.pack_into("<I", region, record + 128,
                         int(item.unit_price / 1.35) if item.unit_value is None else item.unit_value)
    struct.pack_into("<I", region, off, seq)


_EXTERNAL_ROOT_IID = 0x80001000
_EXTERNAL_ITEM_IID = 0x80002000
_EXTERNAL_ICON = 0x060029C2
_EXTERNAL_PACK_IID = 0x80003000
_EXTERNAL_PACK_ROOM = 24


def pack_external(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                  name: str = "", items: tuple = (), active: bool = True,
                  complete: bool = True, house_storage: bool = False,
                  house_hook: bool = False, item_capacity: int = 120,
                  container_capacity: int = 0, packs: tuple = ()) -> None:
    """Publish the ADR 0017 external-container session through external_v43.pack_snapshot,
    with the player's identity, the root's name, and items (names) as direct children.
    packs are (name, item names) entries: a pack directly in the root (room for
    _EXTERNAL_PACK_ROOM items) holding those items (#1800). The session generation follows
    the snapshot generation. complete=False is the still-enumerating publish; house_hook
    marks the root a housing hook."""
    off = ac.EXTERNAL_SNAPSHOT_OFF
    size = ac.EXTERNAL_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    if not active:
        name, items, packs = "", (), ()
        complete, house_storage, house_hook = False, False, False
    if len(items) + len(packs) > external.MAX_DIRECT:
        raise ValueError("external container exceeds its direct-item bound")
    root = _EXTERNAL_ROOT_IID if active else 0
    # (node, name, item room) in node order: the direct items, then each pack and its items.
    entries = [(external.Node(_EXTERNAL_ITEM_IID + index, root, external.PARENT_EXTERNAL,
                              index, 0), item_name, 0)
               for index, item_name in enumerate(items)]
    for pack_index, (pack_name, pack_items) in enumerate(packs):
        pack_iid = _EXTERNAL_PACK_IID + pack_index * 0x100
        entries.append((external.Node(pack_iid, root, external.PARENT_EXTERNAL, pack_index, 0,
                                      is_container=True), pack_name, _EXTERNAL_PACK_ROOM))
        entries.extend((external.Node(pack_iid + 1 + index, pack_iid, external.PARENT_CONTAINER,
                                      index, 1), item_name, 0)
                       for index, item_name in enumerate(pack_items))
    snapshot = external.Snapshot(
        generation=generation, player_iid=player_iid, active=active,
        house_storage=house_storage, house_hook=house_hook, root_iid=root, requested_iid=root,
        session_generation=max(generation, 1) & 0xFFFFFFFF, complete=complete,
        nodes=tuple(entry[0] for entry in entries))
    data = bytearray(external.pack_snapshot(snapshot, seq=seq))
    if active:
        struct.pack_into("<I", data, 11 * 4, item_capacity)
        struct.pack_into("<I", data, 12 * 4, container_capacity)
        struct.pack_into("<I", data, 22 * 4, _EXTERNAL_ICON)
    _pack_text(data, 128, name, ac.INVENTORY_NAME_MAX)
    for index, (_, item_name, room) in enumerate(entries):
        node = external.HEADER_SIZE + index * external.NODE_SIZE
        struct.pack_into("<I", data, node + 11 * 4, room)
        struct.pack_into("<I", data, node + 19 * 4, _EXTERNAL_ICON)
        struct.pack_into("<I", data, node + 24 * 4,
                         ac.AC_INVENTORY_META_NAME | ac.AC_INVENTORY_META_ICONS)
        _pack_text(data, node + 128, item_name, ac.INVENTORY_NAME_MAX)
    _begin(region, off, size, seq)
    region[off + 4:off + size] = data[4:]
    struct.pack_into("<I", region, off, seq)


def pack_crafting_session(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                          tool_iid: int = 0, active: bool = True,
                          staging_only: bool = False, valid: bool = True) -> None:
    """Publish the ADR 0040 client UST session. Unlike the snapshot channels its seq is
    word 2, after schema and byte_size. The session generation follows the publish
    generation (never zero, as the reader requires); active=True is an open session on
    tool_iid, active=False a closed one; valid=False (closed) is a not-valid session, which also
    ends the window's result history."""
    off = ac.CRAFTING_SESSION_OFF
    size = ac.CRAFTING_SESSION_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    if active and not tool_iid:
        raise ValueError("an open Crafting session names its tool")
    if active and not valid:
        raise ValueError("an open Crafting session is valid")
    flags = ((ac.AC_CRAFTING_SESSION_VALID if valid else 0) | ac.AC_CRAFTING_SESSION_HOOKS_INSTALLED |
             (ac.AC_CRAFTING_SESSION_STAGING_ONLY if staging_only
              else ac.AC_CRAFTING_SESSION_MUTATION_READY))
    if active:
        flags |= ac.AC_CRAFTING_SESSION_OPEN
    struct.pack_into("<I", region, off + 8, seq - 1)
    region[off:off + 8] = bytes(8)
    region[off + 12:off + size] = bytes(size - 12)
    struct.pack_into("<2I", region, off, ac.AC_CRAFTING_SESSION_SCHEMA, size)
    struct.pack_into(
        "<9I", region, off + 12,
        flags, 1, 1, player_iid, tool_iid if active else 0,
        max(generation, 1) & 0xFFFFFFFF,
        ac.AC_CRAFTING_EVENT_OPEN if active else ac.AC_CRAFTING_EVENT_CLOSE,
        1, 0 if active else 1)
    struct.pack_into("<I", region, off + 8, seq)


def pack_housing_profile(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                         marker_iid: int = 0x7A000001, house_id: int = 0x1234,
                         owner_iid: int = 0, owned_by_player: bool = False,
                         house_type: int = 2, min_level: int = 20, purchase: tuple = (),
                         maintenance: tuple = (), active: bool = True,
                         owner_name: str = "") -> None:
    """Publish the ADR 0038 housing-marker profile the Housing context window presents.
    owner_iid 0 is an unowned (purchasable) property; owned_by_player names the player;
    owner_name is the profile's owner name (v111)."""
    off = ac.HOUSING_PROFILE_OFF
    size = ac.HOUSING_PROFILE_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    if max(len(purchase), len(maintenance)) > ac.HOUSING_MAX_PAYMENTS:
        raise ValueError("Housing profile payments exceed their bound")
    name = owner_name.encode("utf-8")
    if len(name) >= ac.HOUSING_OWNER_NAME_MAX:
        raise ValueError("Housing profile owner name exceeds its bound")
    flags = _VALID_COMPLETE | (ac.AC_HOUSING_PROFILE_ACTIVE if active else 0)
    _begin(region, off, size, seq)
    struct.pack_into(
        "<22I", region, off + 4,
        ac.AC_HOUSING_PROFILE_SCHEMA, size, flags, *_identity(True, player_iid, generation),
        0, 0, marker_iid, house_id, player_iid if owned_by_player else owner_iid, 0,
        house_type, min_level, 0, 0, 0, 0, len(purchase), len(maintenance))
    _pack_payments(region, off, purchase, maintenance)
    struct.pack_into(f"{ac.HOUSING_OWNER_NAME_MAX}s", region,
                     off + ac.HOUSING_PROFILE_OWNER_NAME_REL, name)
    struct.pack_into("<I", region, off, seq)


# ADR 0039 link-status connection states and flags (shared/include/ac_bridge_protocol.h).
LINK_CONNECTION_CREATED, LINK_CONNECTION_INITIALIZED, LINK_CONNECTION_CONNECTING = 0, 1, 2
LINK_CONNECTION_CONNECTED, LINK_CONNECTION_DISCONNECTED = 3, 4
_LINK_VALID, _LINK_CONNECTED, _LINK_HEARTBEAT, _LINK_LATENCY, _LINK_LOSS, _LINK_PING = (
    1, 2, 4, 8, 16, 32)


def pack_link_status(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                     valid: bool = True, connection_state: int = LINK_CONNECTION_CONNECTED,
                     latency_ms: int | None = 42, packet_loss_ppm: int | None = 2500,
                     heartbeat_age_ms: int | None = 400, sample_age_ms: int = 3000,
                     ping_pending: bool = False) -> None:
    """Publish the ADR 0039 link-status snapshot (stack/protocol_layout.py LINK_STATUS_OFF/SIZE;
    the seq is word 0). valid=False is the bridge's "no link data" publish (no flags, no
    metrics). Only a connected link carries metrics (a disconnected or starting one drops them, as
    the bridge does); a None measurement leaves its flag clear.
    The link has no player; player_iid is accepted for the PACKERS signature only."""
    del player_iid
    off = ac.LINK_STATUS_OFF
    size = ac.LINK_STATUS_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, size)
        return
    connected = valid and connection_state == LINK_CONNECTION_CONNECTED
    if ping_pending and not connected:
        raise ValueError("only a valid connected link has a ping pending")
    flags = 0
    words = [0, 0, 0, 0, 0]
    if valid:
        flags = _LINK_VALID
    if connected:
        flags |= _LINK_CONNECTED
        if heartbeat_age_ms is not None:
            flags |= _LINK_HEARTBEAT
            words[3] = heartbeat_age_ms
        if packet_loss_ppm is not None:
            flags |= _LINK_LOSS
            words[2] = packet_loss_ppm
        if latency_ms is not None:
            flags |= _LINK_LATENCY
            words[1] = latency_ms
            words[4] = sample_age_ms
        if ping_pending:
            flags |= _LINK_PING
    _begin(region, off, size, seq)
    struct.pack_into(
        "<12I", region, off + 4,
        1, size, flags, 1 if valid else 0, max(generation, 1) & 0xFFFFFFFF if valid else 0,
        connection_state if valid else 0, words[1], words[2], words[3], words[4],
        seq & 0xFFFFFFFF, 0)
    struct.pack_into("<I", region, off, seq)


# v138 (#2902): AcServerDialogKind, and the entry's OPEN flag (ac_bridge_protocol.h); v149 (#3326): the client's
# own question, published with its dialog context.
_SERVER_DIALOG_KINDS = {"notice": 1, "question": 2, "client_question": 3}
_SERVER_DIALOG_OPEN = 1 << 0
_SERVER_DIALOG_TEXT_MAX = 512
_SERVER_DIALOG_MAX = 4
_SERVER_DIALOG_SNAPSHOT_SIZE = 32 + _SERVER_DIALOG_MAX * (32 + _SERVER_DIALOG_TEXT_MAX)


def pack_server_dialogs(region, *, seq: int, player_iid: int = 0, generation: int = 0,
                        dialogs: tuple = (), epoch: int = 1) -> None:
    """Publish the v138 server-dialog snapshot: dialogs are (kind, text) pairs, kind "notice" (OK), "question"
    (an open server yes/no) or "client_question" (an open yes/no the client asked itself, v149), oldest first, at
    most four. Serials come from seq, so each publish's dialogs are newer than
    the last publish's (a reader shows only serials it has not seen). The response stays the reader's, with the
    bridge's schema word set so an answer is taken."""
    off = ac.SERVER_DIALOG_OFF
    size = _SERVER_DIALOG_SNAPSHOT_SIZE
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, ac.SERVER_DIALOG_SIZE)
        return
    if len(dialogs) > _SERVER_DIALOG_MAX:
        raise ValueError("server dialogs exceed the ring")
    base = (seq // 2) * _SERVER_DIALOG_MAX
    latest = base + len(dialogs)
    _begin(region, off, size, seq)
    struct.pack_into("<4I", region, off + 4, 1, 1, epoch, latest)
    for index, (kind, text) in enumerate(dialogs):
        serial = base + index + 1
        entry = off + 32 + ((serial - 1) % _SERVER_DIALOG_MAX) * (32 + _SERVER_DIALOG_TEXT_MAX)
        code = _SERVER_DIALOG_KINDS[kind]
        encoded = text.encode("ascii", "replace")[:_SERVER_DIALOG_TEXT_MAX - 1]
        struct.pack_into("<6I", region, entry, serial, code, _SERVER_DIALOG_OPEN if code != 1 else 0,
                         7 if code == 2 else 0, 0x100 + serial if code != 1 else 0, len(encoded))
        _pack_text(region, entry + 32, text, _SERVER_DIALOG_TEXT_MAX)
    struct.pack_into("<I", region, off + size + 8, 1)  # the response's schema word
    struct.pack_into("<I", region, off, seq)


# v139 (#2903): the barber session's flags, and the creation channels' flags and option kinds the barber publishes
# (ac_bridge_protocol.h).
_BARBER_SESSION_VALID = 1 << 0
_BARBER_SESSION_OPEN = 1 << 1
_BARBER_CATALOG_FLAGS = 1 | 2 | (1 << 4)   # VALID | COMPLETE | BARBER
_BARBER_STATE_FLAGS = 1 | 2 | (1 << 5)     # VALID | COMPLETE | BARBER
_BARBER_OPTION_COUNTS = ((9, 4), (10, 3), (11, 2), (7, 3), (6, 3), (8, 2))  # eyes, nose, mouth, hair style/colour, eye colour
# The creation channels' seqs start past the baseline fixture's own (2), so every barber publish is new to the reader.
_BARBER_CREATION_SEQ_BASE = 1000


def _pack_barber_creation(region, seq: int, look: bool, heritage: int, gender: int, generation: int) -> None:
    """The creation catalog and state as the bridge publishes them for the barber page (look) or once it is gone
    (unavailable: flags 0, the reader's invalid publish)."""
    creation_seq = _BARBER_CREATION_SEQ_BASE + seq
    catalog_off = ac.PREWORLD_CREATION_CATALOG_OFF
    _begin(region, catalog_off, ac.PREWORLD_CREATION_CATALOG_SIZE, creation_seq)
    options = []
    if look:
        options = [(2, heritage, heritage, 0, "Undead" if heritage == 11 else "Heritage"),
                   (3, gender, heritage, gender, "Male" if gender == 1 else "Female")]
        options += [(kind, index, heritage, gender, "") for kind, count in _BARBER_OPTION_COUNTS
                    for index in range(count)]
    struct.pack_into("<13I", region, catalog_off + 4, 1, _BARBER_CATALOG_FLAGS if look else 0, 1,
                     generation if look else 0, 0, 0xBA4BE400 + generation if look else 0, 0, len(options), 0,
                     1 if look else 0, 1 if look else 0, 0, 0)
    for index, (kind, native, option_heritage, option_gender, label) in enumerate(options):
        option_off = catalog_off + ac.PREWORLD_CREATION_CATALOG_HEADER_SIZE + index * ac.PREWORLD_CREATION_OPTION_SIZE
        struct.pack_into("<7I2i3I64s", region, option_off, kind, native, option_heritage, option_gender,
                         1 if label else 0, 0, 0, 0, 0, 0, 0, 0, label.encode("ascii").ljust(64, b"\0"))
    struct.pack_into("<I", region, catalog_off, creation_seq)

    state_off = ac.PREWORLD_CREATION_STATE_OFF
    _begin(region, state_off, ac.PREWORLD_CREATION_STATE_SIZE, creation_seq)
    struct.pack_into("<9I", region, state_off + 4, 1, _BARBER_STATE_FLAGS if look else 0, 1,
                     generation if look else 0, 0, generation if look else 0, 0,
                     0xBA4BE500 + generation if look else 0, 0)
    if look:
        # The echo: the heritage and gender, then the appearance fields; every other field zero (the barber's).
        proposal_off = state_off + ac.PREWORLD_CREATION_STATE_HEADER_SIZE
        struct.pack_into("<8I6i", region, proposal_off, 1, 0, generation, 0, heritage, gender, 0, 0,
                         2, 0, 1, 1, 0, 2)  # eyes, nose, mouth, hair colour, eye colour, hair style
        struct.pack_into("<2f", region, proposal_off + 88, 0.4, 0.6)  # skin and hair shade
    struct.pack_into("<I", region, state_off, creation_seq)


def pack_barber(region, *, seq: int, player_iid: int = 0, generation: int = 0, active: bool = False,
                look: bool = True, heritage: int = 11, gender: int = 1, option_mask: int = 1,
                option_state: int = 0, epoch: int = 1) -> None:
    """Publish the v139 barber session (active: retail's barber page open, a new session per generation) and the
    creation channels the barber publishes through: its catalog and look (look), or unavailable while the look has
    not arrived or the page is gone. The request stays the reader's, with the bridge's schema word set so an edit
    is taken."""
    off = ac.BARBER_OFF
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, ac.BARBER_SIZE)
        return
    _pack_barber_creation(region, seq, active and look, heritage, gender, max(generation, 1))
    _begin(region, off, 64, seq)
    struct.pack_into("<10I", region, off + 4, 1, _BARBER_SESSION_VALID | (_BARBER_SESSION_OPEN if active else 0),
                     epoch, max(generation, 1), heritage, gender, option_mask if active else 0,
                     option_state if active else 0, 0, 0)
    struct.pack_into("<I", region, off + 64 + 8, 1)  # the request's schema word
    struct.pack_into("<I", region, off, seq)


# v144 (#3019): the trade session's flags, its partner and the partner's items' ids (ac_bridge_protocol.h).
_TRADE_SESSION_VALID = 1 << 0
_TRADE_SESSION_OPEN = 1 << 1
_TRADE_SESSION_INITIATOR = 1 << 2
_TRADE_SESSION_ACCEPTED = 1 << 3
_TRADE_SESSION_PARTNER_ACCEPTED = 1 << 4
_TRADE_MAX_ITEMS = 128
_TRADE_PARTNER_IID = 0x50000016
_TRADE_PARTNER_ITEM_IID = 0x80070000
_TRADE_SESSION_HEADER_SIZE = 128


def _pack_trade_list(region, off: int, entries: tuple) -> None:
    """(iid, name) entries as the bridge publishes a trade list: inventory nodes in the trade's order."""
    for index, (iid, name) in enumerate(entries):
        node = off + index * ac.INVENTORY_NODE_SIZE
        struct.pack_into("<I", region, node, iid)
        struct.pack_into("<I", region, node + 4 * 4, index)  # ordinal
        struct.pack_into("<2I", region, node + 13 * 4, 1, 1)  # stack size, max stack size
        struct.pack_into("<I", region, node + 19 * 4, _EXTERNAL_ICON)
        struct.pack_into("<I", region, node + 24 * 4, ac.AC_INVENTORY_META_NAME | ac.AC_INVENTORY_META_ICONS |
                         ac.AC_INVENTORY_META_STACK)
        struct.pack_into("<I", region, node + 27 * 4, ac.AC_INVENTORY_SLOT_ITEM)
        _pack_text(region, node + 128, name, ac.INVENTORY_NAME_MAX)


def pack_trade(region, *, seq: int, player_iid: int = 0, generation: int = 0, active: bool = False,
               partner: str = "Ander", self_items: tuple = (), partner_items: tuple = (), accepted: bool = False,
               partner_accepted: bool = False, epoch: int = 1) -> None:
    """Publish the v144 trade session (active: a partner registered, a new trade per generation). self_items are
    (iid, name) entries of the player's own items; partner_items are names, given ids of their own. The request
    stays the reader's, with the bridge's schema word set so an action is taken."""
    off = ac.TRADE_OFF
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, ac.TRADE_SIZE)
        return
    if len(self_items) > _TRADE_MAX_ITEMS or len(partner_items) > _TRADE_MAX_ITEMS:
        raise ValueError("a trade list exceeds its bound")
    if not active:
        self_items, partner_items, accepted, partner_accepted = (), (), False, False
    flags = _TRADE_SESSION_VALID
    if active:
        flags |= _TRADE_SESSION_OPEN | _TRADE_SESSION_INITIATOR
        flags |= _TRADE_SESSION_ACCEPTED if accepted else 0
        flags |= _TRADE_SESSION_PARTNER_ACCEPTED if partner_accepted else 0
    lists_off = off + _TRADE_SESSION_HEADER_SIZE
    list_size = _TRADE_MAX_ITEMS * ac.INVENTORY_NODE_SIZE
    _begin(region, off, ac.TRADE_SIZE - 64, seq)
    struct.pack_into("<10I", region, off + 4, 1, flags, epoch, max(generation, 1),
                     _TRADE_PARTNER_IID if active else 0, len(self_items), len(partner_items), 0, 0, 0)
    _pack_text(region, off + 64, partner if active else "", ac.INVENTORY_NAME_MAX)
    _pack_trade_list(region, lists_off, tuple(self_items))
    _pack_trade_list(region, lists_off + list_size,
                     tuple((_TRADE_PARTNER_ITEM_IID + index, name) for index, name in enumerate(partner_items)))
    struct.pack_into("<I", region, off + ac.TRADE_SIZE - 64 + 8, 1)  # the request's schema word
    struct.pack_into("<I", region, off, seq)


# v147 (#3225): the chess board's session flags, pieces and the board's object id (ac_bridge_protocol.h).
_MINIGAME_SESSION_VALID = 1 << 0
_MINIGAME_SESSION_SHOWN = 1 << 1
_MINIGAME_SESSION_IN_GAME = 1 << 2
_MINIGAME_SESSION_STALEMATE_OFFERED = 1 << 3
_MINIGAME_SESSION_CHECK = 1 << 4
_MINIGAME_TEAM_ONE = 8
_MINIGAME_BOARD_IID = 0x77C66000
_MINIGAME_SESSION_SIZE = 192
_MINIGAME_STATES = {"not_playing": 0, "joining": 1, "waiting_to_start": 2, "my_turn": 3, "moving": 4,
                    "opponent_turn": 5}
_MINIGAME_OUTCOMES = {"none": 0, "won": 1, "lost": 2, "stalemate": 3, "ended": 4, "resigned": 5,
                      "join_refused": 6}
# Retail's piece icons as the live window loaded them: per team pawn, rook, knight, bishop, queen, king.
_MINIGAME_PIECE_ICONS = tuple(0x06004CFD + index for index in range(12))
_MINIGAME_BACK_RANK = (2, 3, 4, 5, 6, 4, 3, 2)  # rook, knight, bishop, queen, king, bishop, knight, rook


def _minigame_square(name: str) -> int:
    """A square's index, [x * 8 + y], from its name ("e2": x the file, y the rank)."""
    file, rank = ord(name[0]) - ord("a"), int(name[1:]) - 1
    if not (0 <= file < 8 and 0 <= rank < 8):
        raise ValueError(f"no such square: {name}")
    return file * 8 + rank


def minigame_board(moves: tuple = ()) -> bytes:
    """Chess's starting position (team 0 on ranks 1-2), then each (from, to) move by square name ("e2", "e4")."""
    board = bytearray(64)
    for file, kind in enumerate(_MINIGAME_BACK_RANK):
        board[file * 8 + 0] = kind
        board[file * 8 + 1] = 1
        board[file * 8 + 6] = 1 | _MINIGAME_TEAM_ONE
        board[file * 8 + 7] = kind | _MINIGAME_TEAM_ONE
    for origin, target in moves:
        board[_minigame_square(target)] = board[_minigame_square(origin)]
        board[_minigame_square(origin)] = 0
    return bytes(board)


def pack_minigame(region, *, seq: int, player_iid: int = 0, generation: int = 0, active: bool = False,
                  state: str = "my_turn", team: int = 0, moves: tuple = (), in_game: bool = True,
                  check: bool = False, stalemate_offered: bool = False, outcome: str = "none",
                  outcome_generation: int = 0, game: int = 1, epoch: int = 1) -> None:
    """Publish the v147 chess board (active: retail's window shown). The board is the starting position after moves;
    game is the game generation (rows of one game share it, so the window shows each row's last move); outcome is how
    the last game ended, said once per outcome_generation. The request stays the reader's, with the bridge's schema
    word set so a request is taken."""
    off = ac.MINIGAME_OFF
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, ac.MINIGAME_SIZE)
        return
    if state not in _MINIGAME_STATES or outcome not in _MINIGAME_OUTCOMES:
        raise ValueError(f"unknown mini-game state or outcome: {state}, {outcome}")
    in_game = active and in_game
    flags = _MINIGAME_SESSION_VALID
    if active:
        flags |= _MINIGAME_SESSION_SHOWN
        flags |= _MINIGAME_SESSION_IN_GAME if in_game else 0
        flags |= _MINIGAME_SESSION_STALEMATE_OFFERED if in_game and stalemate_offered else 0
        flags |= _MINIGAME_SESSION_CHECK if in_game and check else 0
    side_to_move = team if state in ("my_turn", "moving") else 1 - team
    _begin(region, off, _MINIGAME_SESSION_SIZE, seq)
    struct.pack_into("<5I2i8I", region, off + 4, 1, flags, epoch, _MINIGAME_BOARD_IID if in_game else 0,
                     _MINIGAME_STATES[state] if in_game else 0, team if active else -1, side_to_move,
                     max(game, 1), 0, 0, 0, 0, _MINIGAME_OUTCOMES[outcome],
                     _MINIGAME_BOARD_IID if outcome != "none" else 0, outcome_generation)
    struct.pack_into("<12I", region, off + 64, *_MINIGAME_PIECE_ICONS)
    region[off + 128:off + 192] = minigame_board(tuple(moves)) if active else bytes(64)
    struct.pack_into("<I", region, off + _MINIGAME_SESSION_SIZE + 8, 1)  # the request's schema word
    struct.pack_into("<I", region, off, seq)


BOOK_IID = 0x7B00C001  # the gallery's book object
BOOK_PREWRITTEN_AUTHOR = 0xFFFFFFFF  # PageData.authorID of a prewritten page


def _pack_book_text(region, off: int, text: str, width: int) -> int:
    """The client's single-byte text, NUL-terminated and zeroed to width; returns the bytes kept."""
    encoded = text.encode("cp1252", "replace")[:width - 1]
    region[off:off + width] = encoded + b"\0" * (width - len(encoded))
    return len(encoded)


def pack_book(region, *, seq: int, player_iid: int = 0, generation: int = 1, flags: int | None = None,
              iid: int = BOOK_IID, title: str = "", current_page: int = 0, pages: tuple = (),
              scribe_id: int = 0, scribe_name: str = "", max_pages: int | None = None,
              max_chars_per_page: int = 1000, epoch: int = 1) -> None:
    """Publish the v159 book session (#3987) as the bridge does.

    flags: the AcBookFlags word; None is VALID | OPEN | SHOWN with an iid (VALID alone with iid 0, "no book").
    TRUNCATED is added when pages holds more than AC_BOOK_MAX_PAGES (the first 100 are published, the
    source count is len(pages)). pages: (author, text, page_flags) tuples in book order; page_flags is the
    AcBookPageFlags word (TEXT_INCLUDED to show the text; without it the text is left empty, a page still to
    fetch). A page flagged EDITABLE is the player's own (author_id player_iid), any other a prewritten one.
    Text longer than a page holds is cut and flagged TEXT_TRUNCATED, as the bridge cuts it. generation is
    book_generation; max_pages defaults to the page count. The request stays the reader's, with the bridge's
    schema word set so a request is taken."""
    off = ac.BOOK_OFF
    _check_seq(seq)
    if seq == 0:
        _zero(region, off, ac.BOOK_SIZE)
        return
    if flags is None:
        flags = ac.AC_BOOK_VALID | (ac.AC_BOOK_OPEN | ac.AC_BOOK_SHOWN if iid else 0)
    is_open = bool(flags & ac.AC_BOOK_OPEN)
    pages = tuple(pages) if is_open else ()
    published = pages[:ac.AC_BOOK_MAX_PAGES]
    if len(pages) > ac.AC_BOOK_MAX_PAGES:
        flags |= ac.AC_BOOK_TRUNCATED
    _begin(region, off, ac.BOOK_SESSION_SIZE, seq)
    struct.pack_into("<9IiI", region, off + 4, ac.AC_BOOK_SCHEMA, flags, epoch, iid if is_open else 0, generation,
                     (len(pages) if max_pages is None else max_pages) if is_open else 0,
                     max_chars_per_page if is_open else 0, len(pages), len(published),
                     current_page if is_open else -1, scribe_id if is_open else 0)
    _pack_book_text(region, off + 64, title if is_open else "", ac.AC_BOOK_TITLE_MAX)
    _pack_book_text(region, off + 64 + ac.AC_BOOK_TITLE_MAX, scribe_name if is_open else "", ac.AC_BOOK_AUTHOR_MAX)
    for index, (author, text, page_flags) in enumerate(published):
        page_off = off + ac.BOOK_SESSION_HEADER_SIZE + index * ac.BOOK_PAGE_SIZE
        if len(author.encode("cp1252", "replace")) > ac.AC_BOOK_AUTHOR_MAX - 1:
            page_flags |= ac.AC_BOOK_PAGE_AUTHOR_TRUNCATED
        _pack_book_text(region, page_off + 16, author, ac.AC_BOOK_AUTHOR_MAX)
        length = 0
        if page_flags & ac.AC_BOOK_PAGE_TEXT_INCLUDED:
            if len(text.encode("cp1252", "replace")) > ac.AC_BOOK_PAGE_TEXT_MAX - 1:
                page_flags |= ac.AC_BOOK_PAGE_TEXT_TRUNCATED
            length = _pack_book_text(region, page_off + 16 + ac.AC_BOOK_AUTHOR_MAX, text, ac.AC_BOOK_PAGE_TEXT_MAX)
        author_id = player_iid if page_flags & ac.AC_BOOK_PAGE_EDITABLE else BOOK_PREWRITTEN_AUTHOR
        struct.pack_into("<3I", region, page_off, page_flags, author_id, length)
    struct.pack_into("<I", region, off + ac.BOOK_SESSION_SIZE + 8, ac.AC_BOOK_SCHEMA)  # the request's schema word
    struct.pack_into("<I", region, off, seq)


# Channel name -> packer. Every packer takes seq, player_iid, and generation keywords.
PACKERS = {
    "magic": pack_magic,
    "contracts": pack_contracts,
    "inventory": pack_inventory_snapshot,
    "character": pack_character,
    "fellowship": pack_fellowship,
    "allegiance": pack_allegiance,
    "friends": pack_friends,
    "squelch": pack_squelch,
    "titles": pack_titles,
    "housing": pack_housing,
    "vendor": pack_vendor_snapshot,
    "external": pack_external,
    "crafting": pack_crafting_session,
    "housing_context": pack_housing_profile,
    "link_status": pack_link_status,
    "server_dialogs": pack_server_dialogs,
    "barber": pack_barber,
    "trade": pack_trade,
    "minigame": pack_minigame,
    "book": pack_book,
}
