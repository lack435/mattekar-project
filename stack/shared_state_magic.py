"""Magic, journal, crafting, housing, and teleport readers for the AC bridge MCP server.

A mixin composed into SharedState (shared_state.py); the methods read
through the same `self` lifecycle/frame helpers as before. Split out of
ac_mcp_server.py; no behavior change.
"""
from protocol_layout import *
import math
import struct


class _MagicReaders:
    def magic(self, spell_limit=100, effect_limit=100):
        """Read the v69 ADR 0035 learned-spell and ordinary active-effect snapshot."""
        mm = self._open()
        known_snapshot_flags = 0x07  # VALID, COMPLETE, OBSERVED_TIME_VALID (v127)
        known_spell_flags = 0x0F
        known_effect_flags = 0x0F
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, MAGIC_EXTENSION_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            payload = bytes(mm[MAGIC_EXTENSION_OFF:
                               MAGIC_EXTENSION_OFF + MAGIC_SNAPSHOT_SIZE])
            seq1 = struct.unpack_from("<I", mm, MAGIC_EXTENSION_OFF)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            header = struct.unpack_from("<16I", payload, 0)
            if header[1] != 1 or header[2] != MAGIC_SNAPSHOT_SIZE:
                return {"error": "unsupported Magic snapshot contract"}
            # v127 (#2370): word 15 (was reserved) is observed_client_ms, set only with flag 0x04.
            observed_time_valid = bool(header[3] & 4)
            if header[3] & ~known_snapshot_flags or (not observed_time_valid and header[15] != 0):
                return {"error": "invalid Magic snapshot flags or reserved word"}
            valid = bool(header[3] & 1)
            complete = bool(header[3] & 2)
            generation = header[5] | header[6] << 32
            spell_count = header[9]
            source_spell_count = header[10]
            effect_count = header[11]
            source_effect_count = header[12]
            helpful_count = header[13]
            harmful_count = header[14]
            if spell_count > MAGIC_MAX_SPELLS or source_spell_count > 4096 or \
                    effect_count > MAGIC_MAX_EFFECTS or source_effect_count > MAGIC_MAX_EFFECTS:
                return {"error": "Magic snapshot exceeds a bounded channel"}
            if valid and (not complete or not header[4] or not generation or
                          source_spell_count > spell_count or
                          source_effect_count != effect_count or
                          helpful_count + harmful_count != effect_count):
                return {"error": "valid Magic snapshot has inconsistent identity or counts"}
            if not valid and any((header[4], spell_count, source_spell_count,
                                  effect_count, source_effect_count,
                                  helpful_count, harmful_count)):
                return {"error": "invalid Magic snapshot retains player data"}

            def decode(raw):
                return raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")

            spells = []
            spell_by_id = {}
            learned_seen = 0
            for index in range(spell_count):
                off = 64 + index * MAGIC_SPELL_SIZE
                fields = struct.unpack_from("<8I3i", payload, off)
                flags = fields[3]
                if not fields[0] or flags & ~known_spell_flags or not flags & 1:
                    return {"error": "invalid Magic spell record"}
                if fields[0] in spell_by_id:
                    return {"error": "duplicate Magic spell definition"}
                learned = bool(flags & 8)
                learned_seen += int(learned)
                record = {
                    "spell_id": f"0x{fields[0]:04X}",
                    "spell_id_int": fields[0],
                    "icon_id": f"0x{fields[1]:08X}",
                    "icon_power_level": fields[2],
                    "flags": flags,
                    "learned": learned,
                    "school": fields[4],
                    "category": fields[5],
                    "bitfield": f"0x{fields[6]:08X}",
                    "target_type": fields[7],
                    "base_mana": fields[8],
                    "power": fields[9],
                    "display_order": fields[10],
                    "name": decode(payload[off + 44:off + 108]),
                    "description": decode(payload[off + 108:off + 300]),
                    # v125: retail's scarab level (1-10, 0 unknown), which keys the icon bubble.
                    "scarab_level": struct.unpack_from("<I", payload, off + 300)[0],
                }
                spell_by_id[fields[0]] = record
                spells.append(record)
            if valid and learned_seen != source_spell_count:
                return {"error": "Magic learned-spell count mismatch"}

            effects = []
            counted_helpful = 0
            counted_harmful = 0
            for index in range(effect_count):
                off = MAGIC_EFFECTS_REL_OFF + index * MAGIC_EFFECT_SIZE
                fields = struct.unpack_from("<6Ii2I3f", payload, off)
                flags = fields[4]
                helpful = bool(flags & 1)
                harmful = bool(flags & 2)
                timed = bool(flags & 4)
                source_sustained = bool(flags & 8)
                if (not fields[0] or not fields[1] or flags & ~known_effect_flags or
                        helpful == harmful or timed == source_sustained or
                        fields[1] not in spell_by_id or
                        not all(math.isfinite(value) for value in fields[9:12])):
                    return {"error": "invalid Magic effect record"}
                if timed and (fields[10] < 0.0 or fields[11] < 0.0 or
                              fields[11] > fields[10] + 0.01):
                    return {"error": "invalid Magic effect timing"}
                if source_sustained and (fields[10] != 0.0 or fields[11] != 0.0):
                    return {"error": "source-sustained Magic effect carries a timer"}
                counted_helpful += int(helpful)
                counted_harmful += int(harmful)
                definition = spell_by_id[fields[1]]
                effects.append({
                    "raw_enchantment_id": f"0x{fields[0]:08X}",
                    "spell_id": f"0x{fields[1]:04X}",
                    "spell_set_id": f"0x{fields[2]:08X}",
                    "source_iid": f"0x{fields[3]:08X}",
                    "flags": flags,
                    "helpful": helpful,
                    "harmful": harmful,
                    "timed": timed,
                    "source_sustained": source_sustained,
                    "category": fields[5],
                    "power_level": fields[6],
                    "stat_type": f"0x{fields[7]:08X}",
                    "stat_key": fields[8],
                    "stat_value": round(fields[9], 6),
                    "duration_seconds": round(fields[10], 3) if timed else None,
                    "remaining_seconds": round(fields[11], 3) if timed else None,
                    "name": definition["name"],
                    "description": definition["description"],
                    "icon_id": definition["icon_id"],
                })
            if valid and (counted_helpful != helpful_count or
                          counted_harmful != harmful_count):
                return {"error": "Magic effect classification count mismatch"}
            learned_spells = [spell for spell in spells if spell["learned"]]
            # Definitions for active effects the player has not learned and (ADR 0046
            # P3-14c) for the spells on appraised items: catalog names, not the spellbook.
            other_spells = [spell for spell in spells if not spell["learned"]]
            return {
                "seq": seq0,
                "schema": header[1],
                "flags": header[3],
                "valid": valid,
                "complete": complete,
                "player_iid": f"0x{header[4]:08X}",
                "generation": generation,
                "observed_frame": header[7] | header[8] << 32,
                # v127 (#2370): the client clock (low 32 bits of Timer::cur_time in ms) the effects'
                # remaining_seconds were taken at; compare with a frame's lighting game_time * 1000.
                "observed_client_ms": header[15] if observed_time_valid else None,
                "spell_count": spell_count,
                "learned_spell_count": source_spell_count,
                "effect_count": effect_count,
                "helpful_count": helpful_count,
                "harmful_count": harmful_count,
                "spells": learned_spells[:max(0, min(spell_limit, MAGIC_MAX_SPELLS))],
                "other_spell_count": len(other_spells),
                "other_spells": [
                    {"spell_id": spell["spell_id"], "name": spell["name"],
                     "icon_power_level": spell["icon_power_level"]}
                    for spell in other_spells[:max(0, min(spell_limit, MAGIC_MAX_SPELLS))]],
                "effects": effects[:max(0, min(effect_limit, MAGIC_MAX_EFFECTS))],
            }
        return {"error": "could not obtain a consistent Magic snapshot"}

    def journal(self, contract_limit=100):
        """Read the v70 ADR 0037 retained Contracts snapshot."""
        mm = self._open()
        known_snapshot_flags = 0x07
        known_contract_flags = 0xFF
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, JOURNAL_EXTENSION_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            payload = bytes(mm[JOURNAL_EXTENSION_OFF:
                               JOURNAL_EXTENSION_OFF + JOURNAL_SNAPSHOT_SIZE])
            seq1 = struct.unpack_from("<I", mm, JOURNAL_EXTENSION_OFF)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            header = struct.unpack_from("<14Id", payload, 0)
            if header[1] != 1 or header[2] != JOURNAL_SNAPSHOT_SIZE:
                return {"error": "unsupported Journal snapshot contract"}
            if header[3] & ~known_snapshot_flags or header[12] or header[13]:
                return {"error": "invalid Journal snapshot flags or reserved words"}
            valid = bool(header[3] & 1)
            complete = bool(header[3] & 2)
            overflow = bool(header[3] & 4)
            generation = header[5] | header[6] << 32
            source_count = header[9]
            contract_count = header[10]
            overflow_count = header[11]
            client_time = header[14]
            if (contract_count > JOURNAL_MAX_CONTRACTS or contract_count > source_count or
                    overflow_count != source_count - contract_count or
                    overflow != bool(overflow_count) or not math.isfinite(client_time)):
                return {"error": "Journal snapshot has inconsistent bounded counts"}
            if valid and (not complete or not header[4] or not generation):
                return {"error": "valid Journal snapshot has inconsistent identity"}
            if not valid and any((complete, overflow, header[4], source_count,
                                  contract_count, overflow_count, client_time)):
                return {"error": "invalid Journal snapshot retains player data"}

            def decode(raw):
                return raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")

            stage_names = {
                1: "Available",
                2: "In Progress",
                3: "Done / Pending Repeat",
            }
            contracts = []
            seen = set()
            for index in range(contract_count):
                off = 64 + index * JOURNAL_CONTRACT_SIZE
                fields = struct.unpack_from("<8I3d", payload, off)
                flags = fields[2]
                if (not fields[0] or fields[0] in seen or flags & ~known_contract_flags or
                        fields[6] or fields[7] or
                        not all(math.isfinite(value) for value in fields[8:11])):
                    return {"error": "invalid Journal contract record"}
                seen.add(fields[0])
                metadata = bool(flags & 1)
                name = decode(payload[off + 56:off + 184])
                description = decode(payload[off + 184:off + 440])
                progress = decode(payload[off + 440:off + 696])
                contact_start = decode(payload[off + 696:off + 824])
                contact_end = decode(payload[off + 824:off + 952])
                if not metadata and any((flags, name, description, progress,
                                         contact_start, contact_end,
                                         fields[3], fields[4], fields[5])):
                    return {"error": "Journal fallback record carries catalog metadata"}
                remaining_at_publish = None
                if flags & 0x40:
                    remaining_at_publish = max(
                        0.0, fields[8] - (client_time - fields[10]))
                stage = fields[1]
                status = stage_names.get(stage,
                    f"Progress {stage - 4}" if stage >= 4 else "Unknown")
                contracts.append({
                    "contract_id": fields[0],
                    "stage": stage,
                    "status": status,
                    "flags": flags,
                    "metadata_valid": metadata,
                    "name": name or f"Contract #{fields[0]}",
                    "description": description,
                    "description_progress": progress,
                    "contact_start": contact_start,
                    "contact_end": contact_end,
                    "contact_start_cell_id": f"0x{fields[3]:08X}",
                    "contact_end_cell_id": f"0x{fields[4]:08X}",
                    "quest_cell_id": f"0x{fields[5]:08X}",
                    "timed": bool(flags & 0x40),
                    # v194: the catalog entry repeats (a stage-3 row past its
                    # repeat timer is Available again, not Done).
                    "repeatable": bool(flags & 0x80),
                    "time_when_done": fields[8],
                    "time_when_repeats": fields[9],
                    "time_of_server_update": fields[10],
                    "remaining_seconds_at_publish": (
                        round(remaining_at_publish, 3)
                        if remaining_at_publish is not None else None),
                })
            return {
                "seq": seq0,
                "schema": header[1],
                "flags": header[3],
                "valid": valid,
                "complete": complete,
                "overflow": overflow,
                "player_iid": f"0x{header[4]:08X}",
                "generation": generation,
                "observed_frame": header[7] | header[8] << 32,
                "source_count": source_count,
                "contract_count": contract_count,
                "overflow_count": overflow_count,
                "client_time_at_publish": client_time,
                "contracts": contracts[:max(0, min(contract_limit, JOURNAL_MAX_CONTRACTS))],
            }
        return {"error": "could not obtain a consistent Journal snapshot"}

    def crafting_session(self):
        """Read the ADR 0040 client-authored UST session."""
        mm = self._open()
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, CRAFTING_SESSION_OFF + 8)[0]
            if not seq0 or seq0 & 1:
                continue
            payload = bytes(mm[CRAFTING_SESSION_OFF:
                               CRAFTING_SESSION_OFF + CRAFTING_SESSION_SIZE])
            seq1 = struct.unpack_from("<I", mm, CRAFTING_SESSION_OFF + 8)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            fields = struct.unpack_from("<16I", payload, 0)
            schema, byte_size, _, flags = fields[:4]
            if schema != 1 or byte_size != CRAFTING_SESSION_SIZE:
                return {"error": "unsupported Crafting session contract"}
            if flags & ~0x1F or not fields[8] or fields[9] > 3 or fields[14] or fields[15]:
                return {"error": "invalid Crafting session snapshot"}
            valid = bool(flags & 1)
            opened = bool(flags & 2)
            hooks = bool(flags & 4)
            staging_only = bool(flags & 8)
            mutation_ready = bool(flags & 16)
            if valid and (not fields[4] or not fields[5] or not fields[6] or
                          not hooks or not (staging_only or mutation_ready)):
                return {"error": "valid Crafting session has inconsistent identity"}
            if opened and (not valid or not fields[7]):
                return {"error": "open Crafting session has no authoritative UST"}
            return {
                "seq": seq0,
                "schema": schema,
                "flags": flags,
                "valid": valid,
                "open": opened,
                "hooks_installed": hooks,
                "staging_only": staging_only,
                "mutation_ready": mutation_ready,
                "bridge_epoch": fields[4],
                "player_epoch": fields[5],
                "player_iid": f"0x{fields[6]:08X}",
                "tool_iid": f"0x{fields[7]:08X}" if fields[7] else None,
                "session_generation": fields[8],
                "last_event": fields[9],
                "open_count": fields[10],
                "close_count": fields[11],
                "observed_frame": fields[12] | fields[13] << 32,
            }
        return {"error": "could not obtain a consistent Crafting session snapshot"}

    def crafting_confirmation(self):
        """Read the ADR 0040 P3B translated use-on confirmation."""
        mm = self._open()
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, CRAFTING_CONFIRMATION_OFF)[0]
            if seq0 & 1:
                continue
            payload = bytes(mm[CRAFTING_CONFIRMATION_OFF:
                               CRAFTING_CONFIRMATION_OFF + 576])
            seq1 = struct.unpack_from("<I", mm, CRAFTING_CONFIRMATION_OFF)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            if not seq0:
                return {"active": False}
            fields = struct.unpack_from("<16I", payload, 0)
            _, schema, byte_size, flags = fields[:4]
            if schema != 1 or byte_size != 576:
                return {"error": "unsupported Crafting confirmation contract"}
            if flags & ~0x7:
                return {"error": "invalid Crafting confirmation flags"}
            valid = bool(flags & 1)
            active = bool(flags & 2)
            text_valid = bool(flags & 4)
            text_length = fields[15]
            if text_length >= 512:
                return {"error": "invalid Crafting confirmation text length"}
            if active and (not valid or not fields[4] or not fields[5] or
                           not fields[6] or not (fields[7] or fields[8]) or
                           not fields[9] or fields[10] not in (1, 2) or
                           not fields[11] or not fields[12]):
                return {"error": "active Crafting confirmation has inconsistent identity"}
            if text_valid and not text_length:
                return {"error": "Crafting confirmation marks empty text valid"}
            text_value = payload[64:64 + text_length].decode("utf-8", errors="replace")
            return {
                "seq": seq0,
                "schema": schema,
                "flags": flags,
                "valid": valid,
                "active": active,
                "text_valid": text_valid,
                "bridge_epoch": fields[4],
                "player_epoch": fields[5],
                "request_seq": fields[6],
                "request_id": fields[7] | fields[8] << 32,
                "generation": fields[9],
                "kind": fields[10],
                "kind_name": {1: "local_destructive", 2: "server_chance"}.get(fields[10], "none"),
                "source_iid": f"0x{fields[11]:08X}" if fields[11] else None,
                "target_iid": f"0x{fields[12]:08X}" if fields[12] else None,
                "server_type": fields[13],
                "server_context": fields[14],
                "text": text_value if text_valid else None,
            }
        return {"error": "could not obtain a consistent Crafting confirmation snapshot"}

    def housing(self):
        """Read the v79 ADR 0038 retained owned/no-house property snapshot."""
        mm = self._open()
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, HOUSING_EXTENSION_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            payload = bytes(mm[HOUSING_EXTENSION_OFF:
                               HOUSING_EXTENSION_OFF + HOUSING_SNAPSHOT_SIZE])
            seq1 = struct.unpack_from("<I", mm, HOUSING_EXTENSION_OFF)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            header = struct.unpack_from("<16I3f5I", payload, 0)
            flags = header[3]
            purchase_count = header[19]
            maintenance_count = header[20]
            if header[1] != 2 or header[2] != HOUSING_SNAPSHOT_SIZE:
                return {"error": "unsupported Housing snapshot contract"}
            hook_visibility = header[21]
            hook_generation = header[22] | header[23] << 32
            if flags & ~0x0F or hook_visibility > 3:
                return {"error": "invalid Housing snapshot flags or hook visibility"}
            if (purchase_count > HOUSING_MAX_PAYMENTS or
                    maintenance_count > HOUSING_MAX_PAYMENTS or
                    not all(math.isfinite(value) for value in header[16:19])):
                return {"error": "Housing snapshot has invalid counts or position"}
            valid = bool(flags & 1)
            complete = bool(flags & 2)
            has_house = bool(flags & 4)
            overflow = bool(flags & 8)
            generation = header[7] | header[8] << 32
            if valid and (not header[4] or not header[5] or not header[6] or
                          not generation):
                return {"error": "valid Housing snapshot has inconsistent identity"}
            if has_house and not valid:
                return {"error": "Housing snapshot reports a house without valid state"}
            if not has_house and any((header[11], header[12], header[13], header[14],
                                    header[15], *header[16:22])):
                return {"error": "no-house snapshot retains property data"}

            def decode(raw):
                return raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")

            def rows(relative, count):
                result = []
                for index in range(count):
                    off = relative + index * HOUSING_PAYMENT_SIZE
                    wcid, required, paid, row_flags = struct.unpack_from("<4I", payload, off)
                    singular = decode(payload[off + 16:off + 80])
                    plural = decode(payload[off + 80:off + 144])
                    if (not wcid or not required or paid > required or row_flags & ~0x03 or
                            not singular or not plural):
                        raise ValueError("invalid Housing payment row")
                    result.append({
                        "wcid": wcid,
                        "required": required,
                        "paid": paid,
                        "remaining": required - paid,
                        "flags": row_flags,
                        "singular": singular,
                        "plural": plural,
                    })
                return result

            try:
                purchase = rows(96, purchase_count)
                maintenance = rows(
                    96 + HOUSING_MAX_PAYMENTS * HOUSING_PAYMENT_SIZE,
                    maintenance_count)
            except ValueError as exc:
                return {"error": str(exc)}
            return {
                "seq": seq0,
                "schema": header[1],
                "flags": flags,
                "valid": valid,
                "complete": complete,
                "has_house": has_house,
                "overflow": overflow,
                "bridge_epoch": header[4],
                "player_epoch": header[5],
                "player_iid": f"0x{header[6]:08X}",
                "player_iid_int": header[6],
                "generation": generation,
                "observed_frame": header[9] | header[10] << 32,
                "purchase_time": header[11],
                "maintenance_time": header[12],
                "house_type": header[13],
                "maintenance_free": header[14],
                "cell_id": f"0x{header[15]:08X}",
                "origin": [round(value, 4) for value in header[16:19]],
                "hook_visibility": {
                    0: "unknown", 1: "visible", 2: "hidden", 3: "mixed",
                }[hook_visibility],
                "hook_generation": hook_generation,
                "purchase": purchase,
                "maintenance": maintenance,
            }
        return {"error": "could not obtain a consistent Housing snapshot"}

    def link_status(self):
        """Read the v80 ADR 0039 native client-server link snapshot."""
        mm = self._open()
        known_flags = 0x3F
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, LINK_STATUS_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            payload = bytes(mm[LINK_STATUS_OFF:LINK_STATUS_OFF + LINK_STATUS_SIZE])
            seq1 = struct.unpack_from("<I", mm, LINK_STATUS_OFF)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            values = struct.unpack_from("<16I", payload, 0)
            flags = values[3]
            if (values[1] != 1 or values[2] != LINK_STATUS_SIZE or
                    flags & ~known_flags or values[6] > 4 or
                    values[8] > 1000000 or any(values[13:16])):
                return {"error": "invalid Link Status snapshot contract"}
            valid = bool(flags & 1)
            connected = bool(flags & 2)
            if valid and (not values[4] or not values[5]):
                return {"error": "valid Link Status snapshot has no producer identity"}
            if not valid and flags != 0:
                return {"error": "invalid Link Status snapshot carries metric flags"}
            if connected != (valid and values[6] == 3):
                return {"error": "Link Status connection flag disagrees with native state"}
            if not connected and flags & 0x3C:
                return {"error": "disconnected Link Status snapshot carries metrics"}
            return {
                "seq": seq0,
                "schema": values[1],
                "flags": flags,
                "valid": valid,
                "connected": connected,
                "heartbeat_valid": bool(flags & 4),
                "latency_valid": bool(flags & 8),
                "packet_loss_valid": bool(flags & 16),
                "ping_pending": bool(flags & 32),
                "bridge_epoch": values[4],
                "generation": values[5],
                "connection_state": values[6],
                "latency_ms": values[7] if flags & 8 else None,
                "packet_loss_percent": values[8] / 10000.0 if flags & 16 else None,
                "heartbeat_age_ms": values[9] if flags & 4 else None,
                "sample_age_ms": values[10] if flags & 8 else None,
                "observed_frame": values[11] | values[12] << 32,
            }
        return {"error": "could not obtain a consistent Link Status snapshot"}

    def housing_access(self, guest_limit=64):
        """Read the v76 authoritative HAR guest/access snapshot."""
        mm = self._open()
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, HOUSING_ACCESS_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            payload = bytes(mm[HOUSING_ACCESS_OFF:
                               HOUSING_ACCESS_OFF + HOUSING_ACCESS_SIZE])
            seq1 = struct.unpack_from("<I", mm, HOUSING_ACCESS_OFF)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            header = struct.unpack_from("<16I", payload, 0)
            flags = header[3]
            guest_count = header[14]
            roommate_count = header[15]
            if header[1] != 1 or header[2] != HOUSING_ACCESS_SIZE:
                return {"error": "unsupported Housing access contract"}
            if flags & ~0x07 or guest_count > 64:
                return {"error": "invalid Housing access flags or guest count"}
            valid, complete = bool(flags & 1), bool(flags & 2)
            generation = header[7] | header[8] << 32
            if valid and (not complete or not header[4] or not header[5] or
                          not header[6] or not generation or
                          header[11] != 0x10000002):
                return {"error": "valid Housing access has inconsistent identity"}
            guests = []
            for index in range(guest_count):
                offset = 64 + index * 72
                iid, guest_flags = struct.unpack_from("<2I", payload, offset)
                if not iid or guest_flags & ~0x03:
                    return {"error": "invalid Housing guest row"}
                name = payload[offset + 8:offset + 72].split(b"\0", 1)[0].decode(
                    "utf-8", errors="replace")
                if not name:
                    return {"error": "empty Housing guest name"}
                guests.append({
                    "iid": f"0x{iid:08X}",
                    "name": name,
                    "storage": bool(guest_flags & 1),
                    "name_truncated": bool(guest_flags & 2),
                })
            cap = max(0, min(guest_limit, 64))
            return {
                "seq": seq0,
                "schema": header[1],
                "flags": flags,
                "valid": valid,
                "complete": complete,
                "overflow": bool(flags & 4),
                "bridge_epoch": header[4],
                "player_epoch": header[5],
                "player_iid": f"0x{header[6]:08X}",
                "generation": generation,
                "observed_frame": header[9] | header[10] << 32,
                "har_version": f"0x{header[11]:08X}",
                "open": bool(header[12] & 1),
                "allegiance_guest": bool(header[12] & 2),
                "allegiance_storage": bool(header[12] & 4),
                "monarch_iid": f"0x{header[13]:08X}",
                "guest_count": guest_count,
                "roommate_count": roommate_count,
                "guests": guests[:cap],
            }
        return {"error": "could not obtain a consistent Housing access snapshot"}

    def housing_context(self):
        """Read the v74 contextual marker profile and latest action result."""
        mm = self._open()
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, HOUSING_PROFILE_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            payload = bytes(mm[HOUSING_PROFILE_OFF:
                               HOUSING_PROFILE_OFF + HOUSING_PROFILE_SIZE])
            seq1 = struct.unpack_from("<I", mm, HOUSING_PROFILE_OFF)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            header = struct.unpack_from("<24I", payload, 0)
            if header[1] != 1 or header[2] != HOUSING_PROFILE_SIZE:
                return {"error": "unsupported Housing profile contract"}
            flags = header[3]
            if flags & ~0x1F or header[23]:  # v111: bit 4 = owner name truncated
                return {"error": "invalid Housing profile flags or reserved word"}
            purchase_count, maintenance_count = header[21], header[22]
            if (purchase_count > HOUSING_MAX_PAYMENTS or
                    maintenance_count > HOUSING_MAX_PAYMENTS):
                return {"error": "Housing profile has invalid payment counts"}
            valid, complete = bool(flags & 1), bool(flags & 2)
            active, overflow = bool(flags & 4), bool(flags & 8)
            generation = header[7] | header[8] << 32
            if valid and (not header[4] or not header[5] or not header[6] or
                          not generation or not header[11] or not header[12]):
                return {"error": "valid Housing profile has inconsistent identity"}
            if active and not (valid and complete):
                return {"error": "active Housing profile is not valid and complete"}
            owner_raw = payload[HOUSING_PROFILE_OWNER_NAME_REL:
                                HOUSING_PROFILE_OWNER_NAME_REL + HOUSING_OWNER_NAME_MAX]
            if b"\0" not in owner_raw:  # v111: the UE decoder refuses it too
                return {"error": "Housing profile owner name is not terminated"}

            def decode(raw):
                return raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")

            def rows(relative, count):
                result = []
                for index in range(count):
                    off = relative + index * HOUSING_PAYMENT_SIZE
                    wcid, required, paid, row_flags = struct.unpack_from("<4I", payload, off)
                    singular = decode(payload[off + 16:off + 80])
                    plural = decode(payload[off + 80:off + 144])
                    if (not wcid or not required or paid > required or
                            row_flags & ~0x03 or not singular or not plural):
                        raise ValueError("invalid Housing profile payment row")
                    result.append({"wcid": wcid, "required": required, "paid": paid,
                                   "remaining": required - paid, "flags": row_flags,
                                   "singular": singular, "plural": plural})
                return result

            try:
                purchase = rows(96, purchase_count)
                maintenance = rows(
                    96 + HOUSING_MAX_PAYMENTS * HOUSING_PAYMENT_SIZE,
                    maintenance_count)
            except ValueError as exc:
                return {"error": str(exc)}

            result = None
            result_seq0 = struct.unpack_from("<I", mm, HOUSING_ACTION_RESULT_OFF)[0]
            if result_seq0 and not result_seq0 & 1:
                result_payload = bytes(mm[HOUSING_ACTION_RESULT_OFF:
                                          HOUSING_ACTION_RESULT_OFF +
                                          HOUSING_ACTION_RESULT_SIZE])
                result_seq1 = struct.unpack_from("<I", mm, HOUSING_ACTION_RESULT_OFF)[0]
                if result_seq0 == result_seq1 and not result_seq1 & 1:
                    fields = struct.unpack_from("<14I", result_payload, 0)
                    if fields[1]:
                        result = {
                            "seq": result_seq0,
                            "published_seq": fields[1],
                            "request_seq": fields[2],
                            "request_id": fields[3] | fields[4] << 32,
                            "bridge_epoch": fields[5],
                            "player_epoch": fields[6],
                            "action": fields[7],
                            "state": fields[8],
                            "error_code": fields[9],
                            "flags": fields[10],
                            "marker_iid": f"0x{fields[11]:08X}",
                            "observed_profile_generation": fields[12] | fields[13] << 32,
                        }
            return {
                "seq": seq0, "schema": header[1], "flags": flags,
                "valid": valid, "complete": complete, "active": active,
                "overflow": overflow, "bridge_epoch": header[4],
                "player_epoch": header[5], "player_iid": f"0x{header[6]:08X}",
                "player_iid_int": header[6], "generation": generation,
                "observed_frame": header[9] | header[10] << 32,
                "marker_iid": f"0x{header[11]:08X}", "marker_iid_int": header[11],
                "house_id": header[12], "owner_iid": f"0x{header[13]:08X}",
                "owner_iid_int": header[13], "bitmask": header[14],
                "house_type": header[15], "min_level": header[16],
                "max_level": header[17], "min_allegiance_rank": header[18],
                "max_allegiance_rank": header[19],
                "maintenance_free": header[20],
                "owner_name": decode(owner_raw),
                "owner_name_truncated": bool(flags & 0x10),
                "purchase": purchase,
                "maintenance": maintenance, "action_result": result,
            }
        return {"error": "could not obtain a consistent Housing profile"}

    def teleport(self):
        mm = self._open()
        seq, flags, tele, lb, cell, held, warp = struct.unpack_from("<6If", mm, TELEPORT_OFF)
        ur_lb, ur_seq = struct.unpack_from("<2I", mm, INPUT_OFF + 72)  # ue_ready pair (v27)
        # client_exited = the CUT edge (acclient left portal space -- the MIDPOINT of its exit, not the
        # start). client_warp = acclient's own exit distortion 0..1, live only while client_warp_valid;
        # it spans the whole arc, so it is what makes a mistimed exit visible from here.
        return {"seq": seq, "flags": flags, "active": bool(flags & 1),
                "client_exited": bool(flags & 2), "client_warp_valid": bool(flags & 4),
                "client_mode_valid": bool(flags & 8), "client_in_portal_space": bool(flags & 16),
                "client_warp": round(warp, 4),
                "teleport_seq": tele, "dest_landblock": f"0x{lb:04X}",
                "dest_cell_id": f"0x{cell:08X}", "held_ms": held,
                "ue_ready_landblock": f"0x{ur_lb:04X}", "ue_ready_seq": ur_seq}

    @staticmethod
    def _parse(blob, n):
        # count comes from the validated copy, not a separate live read.
        seq, count, player, flags = struct.unpack_from("<4I", blob, 0)
        (frame_index,) = struct.unpack_from("<Q", blob, 16)
        (override_count,) = struct.unpack_from("<I", blob, 64)
        (part_swap_count,) = struct.unpack_from("<I", blob, 68)
        (pal_shift_count,) = struct.unpack_from("<I", blob, 72)
        (palette_count,) = struct.unpack_from("<I", blob, 76)
        # AcLighting at offset 80 (v12): game_time(d), sun_dir(3f), sun/ambient
        # colors + flags (3I), ambient_level(f), ambient_source_color(I) @124
        (game_time,) = struct.unpack_from("<d", blob, 80)
        sun_dir = struct.unpack_from("<3f", blob, 88)
        sun_col, amb_col, lflags = struct.unpack_from("<3I", blob, 100)
        (amb_level,) = struct.unpack_from("<f", blob, 112)
        (amb_source,) = struct.unpack_from("<I", blob, 124)
        header = {"seq": seq, "object_count": count, "player_object_id": player,
                  "flags": flags, "frame_index": frame_index,
                  "override_count": override_count,
                  "part_swap_count": part_swap_count,
                  "pal_shift_count": pal_shift_count,
                  "palette_count": palette_count,
                  "lighting": {"game_time": round(game_time, 3),
                               "sun_dir": [round(v, 4) for v in sun_dir],
                               "sun_color": f"0x{sun_col:08X}",
                               "ambient_color": f"0x{amb_col:08X}",
                               "ambient_source_color": f"0x{amb_source:08X}",
                               "ambient_level": round(amb_level, 4),
                               "flags": lflags,
                               "state_valid": bool(lflags & 1),
                               "ambient_valid": bool(lflags & 4),
                               "recompose_pending": bool(lflags & 8)}}
        objs = []
        for i in range(n):
            o = FRAME_HDR + i * OBJ
            oid, ofl, setup, cell = struct.unpack_from("<4I", blob, o)
            ox, oy, oz = struct.unpack_from("<3f", blob, o + 16)
            qw, qx, qy, qz = struct.unpack_from("<4f", blob, o + 28)
            anim = struct.unpack_from("<I", blob, o + 56)[0]   # anim_state (MotionTable cycle key)
            scale = struct.unpack_from("<f", blob, o + 60)[0]
            aspeed = struct.unpack_from("<f", blob, o + 64)[0]  # anim_speed (play-rate factor, signed)
            aseq = struct.unpack_from("<I", blob, o + 68)[0]    # deprecated action_seq ABI slot; now zero
            placement = struct.unpack_from("<I", blob, o + 72)[0]  # placement_id (Placement enum)
            aux = struct.unpack_from("<I", blob, o + 76)[0]        # aux_cmds (side<<16 | turn)
            sspeed, tspeed = struct.unpack_from("<2f", blob, o + 80)  # side_speed, turn_speed
            pdid, pframe, pfps, plow, phigh, pseq, pflags = struct.unpack_from(
                "<IffiiII", blob, o + 88)
            material, material_flags, weenie_class_id = struct.unpack_from("<3I", blob, o + 116)
            objs.append({"id": oid, "id_hex": f"0x{oid:08X}", "flags": ofl,
                         "flag_names": [v for k, v in OBJ_FLAG.items() if ofl & k],
                         "setup_id": setup, "cell": cell, "cell_hex": f"0x{cell:08X}",
                         "pos": [round(ox, 3), round(oy, 3), round(oz, 3)],
                         "rot": [round(qw, 4), round(qx, 4), round(qy, 4), round(qz, 4)],
                         "anim_state": anim, "anim_state_hex": f"0x{anim:08X}",
                         "anim_speed": round(aspeed, 3), "action_seq": aseq,
                         "placement_id": placement,
                         "aux_cmds": aux, "side_speed": round(sspeed, 3),
                         "turn_speed": round(tspeed, 3),
                         "playback_anim_id": pdid,
                         "playback_anim_id_hex": f"0x{pdid:08X}",
                         "playback_frame": round(pframe, 4),
                         "playback_framerate": round(pfps, 4),
                         "playback_low_frame": plow, "playback_high_frame": phigh,
                         "playback_seq": pseq, "playback_flags": pflags,
                           "playback_valid": bool(pflags & 1),
                           "playback_cyclic": bool(pflags & 2),
                           "item_material_type": material,
                           "weenie_class_id": weenie_class_id,
                           "material_flags": material_flags,
                           "material_valid": bool(material_flags & 1),
                           "scale": round(scale, 3)})
        return header, objs
