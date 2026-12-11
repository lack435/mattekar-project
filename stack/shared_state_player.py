"""Player option, social, title, marker, and inventory readers for the AC bridge MCP server.

A mixin composed into SharedState (shared_state.py); the methods read
through the same `self` lifecycle/frame helpers as before. Split out of
ac_mcp_server.py; no behavior change.
"""
from protocol_layout import *
import math
import struct


class _PlayerReaders:
    def player_options(self):
        """Return the v56 authoritative option snapshot and operation status."""
        mm = self._open()
        # v197 (#7119): every option retail's Options > Character page shows (0-48, 50 and 52) is
        # writable; an id without a name here reads as option_<id>.
        option_names = {
            0: ("auto_repeat_attack", False),
            1: ("accept_allegiance_requests", True),
            2: ("accept_fellowship_requests", True),
            3: ("accept_trade_requests", True),
            4: ("disable_most_weather_effects", False),
            5: ("persistent_at_day", False),
            6: ("allow_give", False),
            7: ("keep_target_in_view", False),
            9: ("use_deception", False),
            11: ("stay_in_chat_mode", False),
            12: ("advanced_combat_ui", False),
            13: ("auto_target", False),
            14: ("vivid_targeting_indicator", False),
            15: ("fellowship_share_xp", False),
            16: ("accept_loot_permits", False),
            17: ("fellowship_share_loot", False),
            18: ("auto_accept_fellowship_requests", False),
            20: ("coordinates_on_radar", False),
            22: ("disable_house_restriction_effects", False),
            23: ("drag_item_on_player_opens_secure_trade", False),
            24: ("display_allegiance_logon_notifications", False),
            25: ("use_charge_attack", False),
            26: ("use_craft_success_dialog", False),
            27: ("hear_allegiance_chat", False),
            28: ("display_date_of_birth", False),
            29: ("display_age", False),
            30: ("display_chess_rank", False),
            31: ("display_fishing_skill", False),
            32: ("display_number_deaths", False),
            33: ("display_chat_timestamps", False),
            34: ("salvage_multiple", False),
            35: ("hear_general_chat", False),
            36: ("hear_trade_chat", False),
            37: ("hear_lfg_chat", False),
            38: ("hear_roleplay_chat", False),
            39: ("appear_offline", False),
            40: ("display_number_character_titles", False),
            41: ("main_pack_preferred", False),
            42: ("lead_missile_targets", False),
            43: ("use_fast_missiles", False),
            44: ("filter_language", False),
            45: ("confirm_volatile_rare_use", False),
            46: ("hear_society_chat", False),
            47: ("show_helm", False),
            50: ("show_cloak", False),
            52: ("hear_pk_death_messages", False),
        }
        expected_supported = ((1 << 49) - 1) | (1 << 50) | (1 << 52)
        for _ in range(16):
            header = struct.unpack_from(
                "<20I", mm, PLAYER_OPTION_SNAPSHOT_OFF)
            seq0 = header[0]
            if not seq0 or seq0 & 1:
                continue
            if struct.unpack_from(
                    "<I", mm, PLAYER_OPTION_SNAPSHOT_OFF)[0] != seq0:
                continue
            if (header[1] != 1 or
                    header[2] != PLAYER_OPTION_SNAPSHOT_SIZE or
                    header[3] & ~3 or
                    header[12] & 0xFFE00000 or
                    header[14] & 0xFFE00000):
                return {"error": "unsupported player option snapshot contract"}
            if any(header[17:20]):
                return {"error": "player option snapshot reserved words are nonzero"}
            supported = header[9] | header[10] << 32
            if supported != expected_supported:
                return {"error": "unsupported player option allowlist"}
            values = header[11] | header[12] << 32
            defaults = header[13] | header[14] << 32
            if (header[3] & 1 and
                    (header[3] & 3 != 3 or not header[4] or
                     not header[5] or not header[6] or
                     not (header[7] | header[8] << 32))):
                return {"error": "valid player option snapshot has incomplete identity"}
            options = []
            for option_id in range(64):
                if not (supported & (1 << option_id)):
                    continue
                name, inverted = option_names.get(
                    option_id, ("option_%d" % option_id, False))
                native_value = bool(values & (1 << option_id))
                native_default = bool(defaults & (1 << option_id))
                options.append({
                    "id": option_id,
                    "name": name,
                    "inverted": inverted,
                    "native_value": native_value,
                    "value": not native_value if inverted else native_value,
                    "native_default": native_default,
                    "default": not native_default if inverted else native_default,
                })
            operation = None
            for _ in range(16):
                mailbox = struct.unpack_from(
                    "<20I", mm, PLAYER_OPTION_MAILBOX_OFF)
                control = struct.unpack_from(
                    "<8I", mm, PLAYER_OPTION_RESULT_CONTROL_OFF)
                if control[0] & 1:
                    continue
                result = struct.unpack_from(
                    "<24I", mm, PLAYER_OPTION_RESULT_OFF)
                if (control != struct.unpack_from(
                        "<8I", mm, PLAYER_OPTION_RESULT_CONTROL_OFF) or
                        mailbox != struct.unpack_from(
                            "<20I", mm, PLAYER_OPTION_MAILBOX_OFF)):
                    continue
                active_request = (
                    mailbox[0] != mailbox[1] or mailbox[13] != 0)
                if (mailbox[3] != 1 or mailbox[12] > 1 or
                        mailbox[13] > 3 or mailbox[16] > 4 or
                        mailbox[17] > 11 or any(mailbox[18:20]) or
                        (active_request and
                         (not (mailbox[7] | mailbox[8] << 32) or
                          not mailbox[4] or not mailbox[5] or not mailbox[6] or
                          not (mailbox[9] | mailbox[10] << 32) or
                          mailbox[11] >= PLAYER_OPTION_COUNT))):
                    return {"error": "malformed player option mailbox"}
                if (control[1] != 1 or
                        control[2] != PLAYER_OPTION_RESULT_SIZE or
                        not control[3] or
                        control[5] & ~3 or any(control[6:8])):
                    return {"error": "malformed player option result control"}
                has_terminal_result = bool(control[5] & 1)
                if has_terminal_result:
                    succeeded = result[11] == 1
                    observed_generation = result[20] | result[21] << 32
                    if (not control[0] or not (control[5] & 1) or
                            result[0] != control[4] or not result[1] or
                            not (result[2] | result[3] << 32) or
                            not result[4] or not result[5] or not result[6] or
                            not (result[7] | result[8] << 32) or
                            result[9] >= PLAYER_OPTION_COUNT or result[10] > 1 or
                            result[11] < 1 or result[11] > 4 or
                            result[12] > 11 or result[13] > 1 or
                            result[14] != control[5] or result[15] > 1 or
                            result[16] > 1 or any(result[22:24]) or
                            (succeeded and
                             (result[12] != 0 or not (result[14] & 2) or
                              result[17] != control[3] or not result[18] or
                              not result[19] or not observed_generation)) or
                            (not succeeded and
                             (result[12] == 0 or result[14] & 2))):
                        return {"error": "malformed player option result"}
                    terminal_mailbox = mailbox[13] == 3
                    acknowledged = mailbox[2] == control[4]
                    if (terminal_mailbox and
                            (mailbox[1] != result[1] or
                             mailbox[7] != result[2] or mailbox[8] != result[3] or
                             mailbox[4] != result[4] or mailbox[5] != result[5] or
                             mailbox[6] != result[6] or mailbox[9] != result[7] or
                             mailbox[10] != result[8] or mailbox[11] != result[9] or
                             mailbox[12] != result[10] or mailbox[14] != result[1] or
                             mailbox[15] != control[4] or mailbox[16] != result[11] or
                             mailbox[17] != result[12])):
                        return {"error": "player option terminal identity mismatch"}
                    if not terminal_mailbox and not acknowledged:
                        return {"error": "orphaned player option terminal"}
                operation = {
                    "publish_seq": mailbox[0],
                    "accepted_seq": mailbox[1],
                    "terminal_ack_seq": mailbox[2],
                    "request_id": mailbox[7] | mailbox[8] << 32,
                    "expected_generation": mailbox[9] | mailbox[10] << 32,
                    "option_id": mailbox[11],
                    "desired_value": bool(mailbox[12]),
                    "dispatch_state": mailbox[13],
                    "terminal_request_seq": mailbox[14],
                    "terminal_result_seq": mailbox[15],
                    "terminal_state": mailbox[16],
                    "error_code": mailbox[17],
                    "result_control_seq": control[0],
                    "result_publish_seq": control[4],
                    "result_flags": control[5],
                    "result_request_id": (
                        result[2] | result[3] << 32
                        if has_terminal_result else 0),
                    "result_option_id": result[9] if has_terminal_result else 0,
                    "result_terminal_state": (
                        result[11] if has_terminal_result else 0),
                    "result_error_code": (
                        result[12] if has_terminal_result else 0),
                    "result_observed_bridge_epoch": (
                        result[17] if has_terminal_result else 0),
                    "result_observed_player_epoch": (
                        result[18] if has_terminal_result else 0),
                    "result_observed_player_iid": (
                        result[19] if has_terminal_result else 0),
                    "result_observed_generation": (
                        result[20] | result[21] << 32
                        if has_terminal_result else 0),
                }
                break
            if operation is None:
                return {"error": "could not obtain stable player option operation status"}
            return {
                "seq": seq0,
                "schema": header[1],
                "flags": header[3],
                "valid": bool(header[3] & 1),
                "complete": bool(header[3] & 2),
                "bridge_epoch": header[4],
                "player_epoch": header[5],
                "player_iid": f"0x{header[6]:08X}",
                "player_iid_int": header[6],
                "generation": header[7] | header[8] << 32,
                "supported_bits": f"0x{supported:016X}",
                "value_bits": f"0x{values:016X}",
                "default_bits": f"0x{defaults:016X}",
                "observed_frame": header[15] | header[16] << 32,
                "options": options,
                "operation": operation,
            }
        return {"error": "could not obtain a consistent player option snapshot"}

    def social(self):
        """Read the v68 ADR 0034 Fellowship, Allegiance, Friends, and Squelch state."""
        mm = self._open()
        known_flags = 0x0F
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, SOCIAL_EXTENSION_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            payload = bytes(mm[SOCIAL_EXTENSION_OFF:SOCIAL_EXTENSION_OFF + SOCIAL_SNAPSHOT_SIZE])
            seq1 = struct.unpack_from("<I", mm, SOCIAL_EXTENSION_OFF)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            header = struct.unpack_from("<16I", payload, 0)
            if header[1] != 1 or header[2] != SOCIAL_SNAPSHOT_SIZE:
                return {"error": "unsupported social snapshot contract"}
            if header[3] & ~known_flags or header[15] != 0:
                return {"error": "invalid social snapshot flags or reserved word"}
            valid = bool(header[3] & 1)
            complete = bool(header[3] & 2)
            present = bool(header[3] & 4)
            invite_pending = bool(header[3] & 8)
            generation = header[7] | header[8] << 32
            if valid and (not complete or not header[4] or not header[5] or
                          not header[6] or not generation):
                return {"error": "valid social snapshot has incomplete identity"}
            if header[13] > 9:
                return {"error": "social snapshot exceeds Fellowship bound"}
            if present and (not valid or not header[12] or not header[13]):
                return {"error": "present Fellowship has incomplete identity"}
            if not present and (header[12] or header[13] or header[11]):
                return {"error": "absent Fellowship retains state"}
            if invite_pending != bool(header[14]):
                return {"error": "Fellowship invitation identity mismatch"}

            def decode_name(raw):
                return raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")

            fellowship_name = decode_name(payload[64:128])
            inviter_name = decode_name(payload[128:192])
            members = []
            seen = set()
            for index in range(header[13]):
                values = struct.unpack_from(
                    "<12I64s", payload, 192 + index * SOCIAL_MEMBER_SIZE)
                if not values[0] or values[0] in seen:
                    return {"error": "invalid or duplicate Fellowship member id"}
                seen.add(values[0])
                members.append({
                    "object_id": f"0x{values[0]:08X}",
                    "object_id_int": values[0],
                    "name": decode_name(values[12]),
                    "level": values[1],
                    "cached_cp": values[2],
                    "cached_luminance": values[3],
                    "share_loot_flags": values[4],
                    "max_health": values[5],
                    "max_stamina": values[6],
                    "max_mana": values[7],
                    "current_health": values[8],
                    "current_stamina": values[9],
                    "current_mana": values[10],
                    "xp_share_percent": values[11],
                })
            allegiance = None
            for _allegiance_attempt in range(16):
                allegiance_seq0 = struct.unpack_from(
                    "<I", mm, ALLEGIANCE_SNAPSHOT_OFF)[0]
                if not allegiance_seq0 or allegiance_seq0 & 1:
                    continue
                allegiance_payload = bytes(mm[
                    ALLEGIANCE_SNAPSHOT_OFF:
                    ALLEGIANCE_SNAPSHOT_OFF + ALLEGIANCE_SNAPSHOT_SIZE])
                allegiance_seq1 = struct.unpack_from(
                    "<I", mm, ALLEGIANCE_SNAPSHOT_OFF)[0]
                if allegiance_seq0 != allegiance_seq1 or allegiance_seq1 & 1:
                    continue
                allegiance_header = struct.unpack_from(
                    "<20I", allegiance_payload, 0)
                if (allegiance_header[1] != 1 or
                        allegiance_header[2] != ALLEGIANCE_SNAPSHOT_SIZE or
                        allegiance_header[3] & ~0x0F or
                        allegiance_header[16] > 32 or
                        allegiance_header[18] or allegiance_header[19]):
                    return {"error": "invalid Allegiance snapshot contract"}
                allegiance_valid = bool(allegiance_header[3] & 1)
                allegiance_complete = bool(allegiance_header[3] & 2)
                allegiance_present = bool(allegiance_header[3] & 4)
                swear_pending = bool(allegiance_header[3] & 8)
                allegiance_generation = (
                    allegiance_header[7] | allegiance_header[8] << 32)
                if allegiance_valid and (
                        not allegiance_complete or not allegiance_header[4] or
                        not allegiance_header[5] or not allegiance_header[6] or
                        not allegiance_generation):
                    return {"error": "valid Allegiance snapshot has incomplete identity"}
                if swear_pending != bool(allegiance_header[17]):
                    return {"error": "Allegiance invitation identity mismatch"}

                def decode_allegiance_member(offset):
                    row = struct.unpack_from(
                        "<10I64s64s", allegiance_payload, offset)
                    return {
                        "object_id": f"0x{row[0]:08X}" if row[0] else None,
                        "object_id_int": row[0],
                        "rank": row[1],
                        "level": row[2],
                        "heritage": row[3],
                        "gender": row[4],
                        "bitfield": row[5],
                        "xp_produced": row[6],
                        "xp_cached": row[7],
                        "loyalty": row[8],
                        "leadership": row[9],
                        "name": decode_name(row[10]),
                        "title": decode_name(row[11]),
                    }

                vassals = []
                vassal_ids = set()
                for vassal_index in range(allegiance_header[16]):
                    row = decode_allegiance_member(
                        712 + vassal_index * ALLEGIANCE_MEMBER_SIZE)
                    if not row["object_id_int"] or row["object_id_int"] in vassal_ids:
                        return {"error": "invalid or duplicate Allegiance vassal id"}
                    vassal_ids.add(row["object_id_int"])
                    vassals.append(row)
                self_member = decode_allegiance_member(208)
                monarch = decode_allegiance_member(376)
                patron = decode_allegiance_member(544)
                if allegiance_present and (
                        self_member["object_id_int"] != allegiance_header[6] or
                        monarch["object_id_int"] != allegiance_header[14] or
                        not allegiance_header[12]):
                    return {"error": "present Allegiance has incomplete identity"}
                allegiance = {
                    "seq": allegiance_seq0,
                    "valid": allegiance_valid,
                    "complete": allegiance_complete,
                    "present": allegiance_present,
                    "bridge_epoch": allegiance_header[4],
                    "player_epoch": allegiance_header[5],
                    "player_iid": f"0x{allegiance_header[6]:08X}",
                    "generation": allegiance_generation,
                    "observed_frame": (
                        allegiance_header[9] | allegiance_header[10] << 32),
                    "name": decode_name(allegiance_payload[80:144]),
                    "rank": allegiance_header[11],
                    "total_members": allegiance_header[12],
                    "total_followers": allegiance_header[13],
                    "monarch_iid": (
                        f"0x{allegiance_header[14]:08X}"
                        if allegiance_header[14] else None),
                    "patron_iid": (
                        f"0x{allegiance_header[15]:08X}"
                        if allegiance_header[15] else None),
                    "self": self_member,
                    "monarch": monarch,
                    "patron": patron if allegiance_header[15] else None,
                    "vassals": vassals,
                    "pending_swear": ({
                        "context": allegiance_header[17],
                        "swearer_name": decode_name(
                            allegiance_payload[144:208]),
                    } if swear_pending else None),
                }
                break
            if allegiance is None:
                  return {"error": "could not obtain a consistent Allegiance snapshot"}
            friends_state = None
            for _friends_attempt in range(16):
                  friends_seq0 = struct.unpack_from(
                      "<I", mm, FRIENDS_SNAPSHOT_OFF)[0]
                  if not friends_seq0 or friends_seq0 & 1:
                      continue
                  friends_payload = bytes(mm[
                      FRIENDS_SNAPSHOT_OFF:
                      FRIENDS_SNAPSHOT_OFF + FRIENDS_SNAPSHOT_SIZE])
                  friends_seq1 = struct.unpack_from(
                      "<I", mm, FRIENDS_SNAPSHOT_OFF)[0]
                  if friends_seq0 != friends_seq1 or friends_seq1 & 1:
                      continue
                  friends_header = struct.unpack_from("<16I", friends_payload, 0)
                  if (friends_header[1] != 1 or
                          friends_header[2] != FRIENDS_SNAPSHOT_SIZE or
                          friends_header[3] & ~0x03 or
                          friends_header[11] > 100 or
                          any(friends_header[12:16])):
                      return {"error": "invalid Friends snapshot contract"}
                  friends_valid = bool(friends_header[3] & 1)
                  friends_complete = bool(friends_header[3] & 2)
                  friends_generation = friends_header[7] | friends_header[8] << 32
                  if friends_valid and (
                          not friends_complete or not friends_header[4] or
                          not friends_header[5] or not friends_header[6] or
                          not friends_generation):
                      return {"error": "valid Friends snapshot has incomplete identity"}
                  friend_rows = []
                  friend_ids = set()
                  friend_names = set()
                  for friend_index in range(friends_header[11]):
                      friend_id, friend_flags, raw_name = struct.unpack_from(
                          "<2I64s", friends_payload,
                          64 + friend_index * FRIEND_ENTRY_SIZE)
                      friend_name = decode_name(raw_name)
                      folded_name = friend_name.casefold()
                      if (not friend_id or friend_id in friend_ids or
                              not friend_name or folded_name in friend_names or
                              friend_flags & ~1):
                          return {"error": "invalid or duplicate Friend entry"}
                      friend_ids.add(friend_id)
                      friend_names.add(folded_name)
                      friend_rows.append({
                          "object_id": f"0x{friend_id:08X}",
                          "object_id_int": friend_id,
                          "name": friend_name,
                          "online": bool(friend_flags & 1),
                      })
                  friends_state = {
                      "seq": friends_seq0,
                      "valid": friends_valid,
                      "complete": friends_complete,
                      "bridge_epoch": friends_header[4],
                      "player_epoch": friends_header[5],
                      "player_iid": f"0x{friends_header[6]:08X}",
                      "generation": friends_generation,
                      "observed_frame": (
                          friends_header[9] | friends_header[10] << 32),
                      "friend_count": friends_header[11],
                      "entries": friend_rows,
                  }
                  break
            if friends_state is None:
                return {"error": "could not obtain a consistent Friends snapshot"}
            squelch_state = None
            for _squelch_attempt in range(16):
                    squelch_seq0 = struct.unpack_from(
                        "<I", mm, SQUELCH_SNAPSHOT_OFF)[0]
                    if not squelch_seq0 or squelch_seq0 & 1:
                        continue
                    squelch_payload = bytes(mm[
                        SQUELCH_SNAPSHOT_OFF:
                        SQUELCH_SNAPSHOT_OFF + SQUELCH_SNAPSHOT_SIZE])
                    squelch_seq1 = struct.unpack_from(
                        "<I", mm, SQUELCH_SNAPSHOT_OFF)[0]
                    if squelch_seq0 != squelch_seq1 or squelch_seq1 & 1:
                        continue
                    squelch_header = struct.unpack_from("<16I", squelch_payload, 0)
                    if (squelch_header[1] != 1 or
                            squelch_header[2] != SQUELCH_SNAPSHOT_SIZE or
                            squelch_header[3] & ~0x03 or
                            squelch_header[11] > 100 or
                            any(squelch_header[12:16])):
                        return {"error": "invalid Squelch snapshot contract"}
                    squelch_valid = bool(squelch_header[3] & 1)
                    squelch_complete = bool(squelch_header[3] & 2)
                    squelch_generation = (
                        squelch_header[7] | squelch_header[8] << 32)
                    if squelch_valid and (
                            not squelch_complete or not squelch_header[4] or
                            not squelch_header[5] or not squelch_header[6] or
                            not squelch_generation):
                        return {"error": "valid Squelch snapshot has incomplete identity"}
                    squelch_rows = []
                    squelch_names = set()
                    for squelch_index in range(squelch_header[11]):
                        entry_flags, raw_name = struct.unpack_from(
                            "<I64s", squelch_payload,
                            64 + squelch_index * SQUELCH_ENTRY_SIZE)
                        squelch_name = decode_name(raw_name)
                        folded_name = squelch_name.casefold()
                        if (not squelch_name or folded_name in squelch_names or
                                entry_flags & ~1):
                            return {"error": "invalid or duplicate Squelch entry"}
                        squelch_names.add(folded_name)
                        squelch_rows.append({
                            "name": squelch_name,
                            "account": bool(entry_flags & 1),
                        })
                    squelch_state = {
                        "seq": squelch_seq0,
                        "valid": squelch_valid,
                        "complete": squelch_complete,
                        "bridge_epoch": squelch_header[4],
                        "player_epoch": squelch_header[5],
                        "player_iid": f"0x{squelch_header[6]:08X}",
                        "generation": squelch_generation,
                        "observed_frame": (
                            squelch_header[9] | squelch_header[10] << 32),
                        "entry_count": squelch_header[11],
                        "entries": squelch_rows,
                    }
                    break
            if squelch_state is None:
                return {"error": "could not obtain a consistent Squelch snapshot"}
            return {
                "seq": seq0,
                "schema": header[1],
                "flags": header[3],
                "valid": valid,
                "complete": complete,
                "bridge_epoch": header[4],
                "player_epoch": header[5],
                "player_iid": f"0x{header[6]:08X}",
                "player_iid_int": header[6],
                "generation": generation,
                "observed_frame": header[9] | header[10] << 32,
                "fellowship": {
                    "present": present,
                    "name": fellowship_name,
                    "leader_iid": f"0x{header[12]:08X}" if header[12] else None,
                    "leader_iid_int": header[12],
                    "member_count": header[13],
                    "share_xp": bool(header[11] & 1),
                    "even_xp_split": bool(header[11] & 2),
                    "open": bool(header[11] & 4),
                    "locked": bool(header[11] & 8),
                    "members": members,
                },
                "pending_invite": ({
                    "context": header[14],
                    "inviter_name": inviter_name,
                } if invite_pending else None),
                "allegiance": allegiance,
                "friends": friends_state,
                "squelch": squelch_state,
                }
        return {"error": "could not obtain a consistent social snapshot"}

    def titles(self, limit=1024):
        """Copy and structurally validate the ADR 0036 native title state."""
        mm = self._open()
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, TITLE_SNAPSHOT_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            payload = bytes(mm[TITLE_SNAPSHOT_OFF:
                               TITLE_SNAPSHOT_OFF + TITLE_SNAPSHOT_SIZE])
            seq1 = struct.unpack_from("<I", mm, TITLE_SNAPSHOT_OFF)[0]
            if seq0 != seq1 or seq1 & 1:
                continue
            header = struct.unpack_from("<16I", payload, 0)
            errors = []
            if header[1] != 1 or header[2] != TITLE_SNAPSHOT_SIZE:
                errors.append("contract")
            if header[3] & ~0x7 or any(header[13:16]):
                errors.append("flags_or_reserved")
            count = header[12]
            if count > 1024:
                errors.append("title_count")
                count = min(count, 1024)
            valid = bool(header[3] & 1)
            complete = bool(header[3] & 2)
            overflow = bool(header[3] & 4)
            generation = header[7] | header[8] << 32
            if valid and (not complete or overflow or not header[4] or not header[5] or
                          not header[6] or not generation):
                errors.append("identity")
            ids = list(struct.unpack_from(f"<{count}I", payload, 64)) if count else []
            if any(not value for value in ids) or len(set(ids)) != len(ids):
                errors.append("title_ids")
            if header[11] and header[11] not in ids:
                errors.append("display_title")
            mailbox = struct.unpack_from("<20I", mm, TITLE_MAILBOX_OFF)
            return {
                "valid": valid and complete and not errors,
                "validation_errors": errors,
                "seq": seq0,
                "flags": header[3],
                "bridge_epoch": header[4],
                "player_epoch": header[5],
                "player_iid": f"0x{header[6]:08X}",
                "player_iid_int": header[6],
                "generation": generation,
                "observed_frame": header[9] | header[10] << 32,
                "display_title_id": header[11],
                "title_count": header[12],
                "returned": min(max(int(limit), 0), len(ids)),
                "title_ids": ids[:min(max(int(limit), 0), len(ids))],
                "mailbox": {
                    "publish_seq": mailbox[0],
                    "accepted_seq": mailbox[1],
                    "terminal_ack_seq": mailbox[2],
                    "schema": mailbox[3],
                    "bridge_epoch": mailbox[4],
                    "player_epoch": mailbox[5],
                    "player_iid": f"0x{mailbox[6]:08X}",
                    "request_id": mailbox[7] | mailbox[8] << 32,
                    "expected_generation": mailbox[9] | mailbox[10] << 32,
                    "title_id": mailbox[11],
                    "dispatch_state": mailbox[12],
                    "terminal_request_seq": mailbox[13],
                    "terminal_state": mailbox[14],
                    "error_code": mailbox[15],
                    "observed_generation": mailbox[16] | mailbox[17] << 32,
                },
            }
        return {"error": "could not obtain a consistent title snapshot"}

    def legacy_input(self):
        """Read the ADR 0022 ordered-input ring cursors and health."""
        mm = self._open()
        values = struct.unpack_from("<8I", mm, LEGACY_INPUT_OFF)
        event_depth = (values[0] - values[1]) & 0xFFFFFFFF
        result_depth = (values[2] - values[3]) & 0xFFFFFFFF
        return {
            "event_write_seq": values[0],
            "event_read_seq": values[1],
            "event_depth": event_depth,
            "result_write_seq": values[2],
            "result_read_seq": values[3],
            "result_depth": result_depth,
            "status_flags": values[4],
            "ready": bool(values[4] & 1),
            "text_mode": bool(values[4] & 2),
            "failure": values[5],
            "cursor_did": f"0x{values[6]:08X}",
              "cursor_seq": values[7],
          }

    def cursor_state(self):
        """Read one complete ADR 0023 v59 final-application cursor commit."""
        mm = self._open()
        for _ in range(8):
            seq0 = struct.unpack_from("<I", mm, CURSOR_STATE_OFF)[0]
            if seq0 & 1:
                continue
            values = struct.unpack_from("<14I2I", mm, CURSOR_STATE_OFF)
            seq1 = struct.unpack_from("<I", mm, CURSOR_STATE_OFF)[0]
            if seq0 == seq1 and not (seq1 & 1):
                busy_counter = struct.unpack_from("<i", mm, CURSOR_STATE_OFF + 52)[0]
                return {
                    "seq": values[0],
                    "bridge_epoch": values[1],
                    "commit_seq": values[2],
                    "client_tick_ms": values[3],
                    "input_fence": values[4],
                    "source_did": f"0x{values[5]:08X}",
                    "source_did_int": values[5],
                    "hotspot_x": struct.unpack_from("<i", mm, CURSOR_STATE_OFF + 24)[0],
                    "hotspot_y": struct.unpack_from("<i", mm, CURSOR_STATE_OFF + 28)[0],
                    "role": values[8],
                    "mode": values[9],
                    "flags": values[10],
                    "classification": values[11],
                    "application_generation": values[12],
                    "busy_counter": busy_counter,
                    "reserved_zero": values[14] == 0 and values[15] == 0,
                }
        return {"error": "could not obtain a consistent cursor-state commit"}

    def markers(self, cap=50):
        """Read the ADR 0008 D3DService marker set under its channel seqlock.

        The bridge publishes a complete replacement set when its interception
        path observes a change. A stable empty set means that path published no
        marker; it does not independently prove producer-hook health or that no
        plugin marker exists. A torn or over-capacity set is an explicit error,
        never empty.
        """
        mm = self._open()
        limit = min(max(int(cap), 0), MAX_MARKERS)
        anchor_names = ("none", "object", "coords")
        orient_names = ("none", "camera", "player", "object", "coords")
        visual_names = ("none", "shape", "icon", "text", "pointer")
        shape_names = (
            "harrow", "varrow", "ring", "cylinder", "sphere", "cube",
            "tilted_cube",
        )
        def rounded(value):
            return round(value, 4)

        for _ in range(8):
            seq0, count = struct.unpack_from("<2I", mm, MARKERS_OFF)
            if seq0 & 1:
                continue
            if count > MAX_MARKERS:
                if struct.unpack_from("<I", mm, MARKERS_OFF)[0] != seq0:
                    continue
                return {
                    "error": (f"marker count {count} exceeds protocol capacity "
                              f"{MAX_MARKERS}"),
                    "seq": seq0,
                    "marker_count": count,
                }
            blob = bytes(mm[MARKERS_OFF + 16:
                            MARKERS_OFF + 16 + count * MARKER_SIZE])
            if struct.unpack_from("<I", mm, MARKERS_OFF)[0] != seq0:
                continue
            markers = []
            for index in range(min(count, limit)):
                values = MARKER_STRUCT.unpack_from(blob, index * MARKER_SIZE)
                text = values[22].split(b"\0", 1)[0].decode(
                    "utf-8", errors="replace")
                anchor_kind = values[2]
                orient_kind = values[11]
                visual_kind = values[17]
                shape = values[18]
                flags = values[1]
                markers.append({
                    "id": f"0x{values[0]:08X}",
                    "id_int": values[0],
                    "flags": flags,
                    "visible": bool(flags & 1),
                    "tilt": bool(flags & 2),
                    "text_3d": bool(flags & 4),
                    "anchor": {
                        "kind": (anchor_names[anchor_kind]
                                 if anchor_kind < len(anchor_names) else "unknown"),
                        "kind_id": anchor_kind,
                        "guid": f"0x{values[3]:08X}",
                        "guid_int": values[3],
                        "coords": [rounded(value) for value in values[4:7]],
                        "fraction": rounded(values[7]),
                        "offset": [rounded(value) for value in values[8:11]],
                    },
                    "orient": {
                        "kind": (orient_names[orient_kind]
                                 if orient_kind < len(orient_names) else "unknown"),
                        "kind_id": orient_kind,
                        "guid": f"0x{values[12]:08X}",
                        "guid_int": values[12],
                        "coords": [rounded(value) for value in values[13:16]],
                        "fraction": rounded(values[16]),
                    },
                    "visual": {
                        "kind": (visual_names[visual_kind]
                                 if visual_kind < len(visual_names) else "unknown"),
                        "kind_id": visual_kind,
                        "shape": (shape_names[shape]
                                  if visual_kind == 1 and shape < len(shape_names)
                                  else None),
                        "shape_or_icon_id": shape,
                    },
                    "color": f"0x{values[19]:08X}",
                    "color_int": values[19],
                    "color2": f"0x{values[20]:08X}",
                    "color2_int": values[20],
                    "scale": rounded(values[21]),
                    "text": text,
                })
            return {
                "seq": seq0,
                "marker_count": count,
                "returned": len(markers),
                "truncated_by_limit": len(markers) < count,
                "markers": markers,
            }
        return {"error": "could not obtain a consistent marker set"}

    def inventory_v41_status(self, cap=0):
        """Raw and structurally validated ADR 0017 inventory generations.

        Copies the complete channel under its seqlock and applies the same graph
        invariants as the UE reader so raw producer progress can be compared with
        a genuinely validated generation.
        """
        mm = self._open()
        directory = struct.unpack_from("<16I", mm, INVENTORY_EXTENSION_OFF)
        expected = (
            INVENTORY_EXTENSION_MAGIC, INVENTORY_EXTENSION_SCHEMA,
            INVENTORY_EXTENSION_SIZE,
            directory[3],
            INVENTORY_SNAPSHOT_OFF - INVENTORY_EXTENSION_OFF,
            INVENTORY_SNAPSHOT_SIZE,
            EXTERNAL_SNAPSHOT_OFF - INVENTORY_EXTENSION_OFF,
            EXTERNAL_SNAPSHOT_SIZE,
            VENDOR_SNAPSHOT_OFF - INVENTORY_EXTENSION_OFF,
            VENDOR_SNAPSHOT_SIZE,
            ITEM_DETAIL_SNAPSHOT_OFF - INVENTORY_EXTENSION_OFF,
            ITEM_DETAIL_SNAPSHOT_SIZE,
            INVENTORY_MAILBOX_OFF - INVENTORY_EXTENSION_OFF,
            INVENTORY_MAILBOX_SIZE,
            INVENTORY_RESULTS_OFF - INVENTORY_EXTENSION_OFF,
            INVENTORY_RESULTS_SIZE,
        )
        directory_valid = directory == expected and directory[3] != 0
        snapshot = None
        stable = False
        for _ in range(8):
            seq0 = struct.unpack_from("<I", mm, INVENTORY_SNAPSHOT_OFF)[0]
            if seq0 & 1:
                continue
            snapshot = bytes(mm[INVENTORY_SNAPSHOT_OFF:
                                INVENTORY_SNAPSHOT_OFF + INVENTORY_SNAPSHOT_SIZE])
            if (struct.unpack_from("<I", mm, INVENTORY_SNAPSHOT_OFF)[0] == seq0 and
                    struct.unpack_from("<I", snapshot, 0)[0] == seq0):
                stable = True
                break
        if snapshot is None:
            return {"directory_valid": directory_valid,
                    "error": "inventory snapshot remained write-locked"}
        header = struct.unpack_from("<32I", snapshot, 0)
        flags = header[6]
        node_count = header[8]
        declared = header[7]
        raw_generation = (header[5] << 32) | header[4]
        known_flags = INVENTORY_SNAPSHOT_KNOWN_FLAGS
        complete = bool(flags & 2)
        valid = bool(flags & 1)
        errors = []
        if not stable:
            errors.append("torn_snapshot")
        if not directory_valid:
            errors.append("directory")
        if header[1] != 1 or header[2] != INVENTORY_SNAPSHOT_SIZE:
            errors.append("schema")
        if flags & ~known_flags:
            errors.append("flags")
        if (node_count > INVENTORY_MAX_NODES or declared < node_count or
                header[9] + header[10] > node_count or header[11] > node_count):
            errors.append("counts")
        incomplete_flags = (1 << 2) | (1 << 3) | (1 << 4)
        if ((not valid and (node_count != 0 or complete)) or
                (complete and (flags & incomplete_flags)) or
                (complete and declared != node_count) or
                (valid and header[21] == 0)):
            errors.append("state")
        # v102 player traits, the same invariants as the UE reader.
        heritage_known = bool(flags & INVENTORY_SNAPSHOT_HERITAGE_KNOWN)
        aetheria_known = bool(flags & INVENTORY_SNAPSHOT_AETHERIA_KNOWN)
        if ((not valid and (heritage_known or aetheria_known)) or
                heritage_known != aetheria_known or
                heritage_known != (header[23] != 0) or
                (not aetheria_known and header[24] != 0)):
            errors.append("state")
        aetheria = header[24] if aetheria_known else None
        # v199 player identity: each value behind its own bit, as the UE reader checks.
        gender_known = bool(flags & INVENTORY_SNAPSHOT_GENDER_KNOWN)
        pk_status_known = bool(flags & INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN)
        if ((not valid and (gender_known or pk_status_known)) or
                gender_known != (header[25] != 0) or
                pk_status_known != (header[26] != 0)):
            errors.append("state")

        nodes = []
        by_iid = {}
        if node_count <= INVENTORY_MAX_NODES:
            for index in range(node_count):
                off = 128 + index * INVENTORY_NODE_SIZE
                fields = struct.unpack_from("<32I", snapshot, off)
                node = {"iid": fields[0], "parent_iid": fields[2],
                        "parent_kind": fields[3], "depth": fields[5],
                        "fields": fields, "offset": off}
                if (not node["iid"] or node["iid"] in by_iid or
                        node["depth"] > 16 or node["parent_kind"] not in (1, 2, 3) or
                        fields[27] not in (1, 2, 3) or
                        bool(fields[8]) != (fields[27] == 3) or
                        bool(fields[8]) != (node["parent_kind"] == 3)):
                    errors.append("node")
                if fields[24] & 1 and b"\0" not in snapshot[off + 128:off + 192]:
                    errors.append("name")
                by_iid[node["iid"]] = node
                nodes.append(node)
            for node in nodes:
                if node["parent_kind"] in (1, 3):
                    if node["parent_iid"] != header[21] or node["depth"] != 0:
                        errors.append("player_parent")
                    continue
                parent = by_iid.get(node["parent_iid"])
                if parent is None or node["depth"] != parent["depth"] + 1:
                    errors.append("container_parent")
                    continue
                seen = set()
                cursor = node
                for _ in range(17):
                    if cursor["parent_kind"] != 2:
                        break
                    if cursor["iid"] in seen:
                        errors.append("cycle")
                        break
                    seen.add(cursor["iid"])
                    cursor = by_iid.get(cursor["parent_iid"])
                    if cursor is None:
                        errors.append("container_parent")
                        break
                else:
                    errors.append("depth")
        errors = sorted(set(errors))
        header_valid = not errors
        return {
            "directory_valid": directory_valid,
            "bridge_epoch": directory[3],
            "seq": header[0],
            "stable": stable,
            "flags": flags,
            "valid": valid,
            "complete": complete,
            "declared_node_count": declared,
            "node_count": node_count,
            "current_burden": header[12],
            "maximum_burden": header[13],
            "encumbrance_state": header[14],
            "player_epoch": header[3],
            "player_object_id": f"0x{header[21]:08X}",
            "heritage_known": heritage_known,
            "heritage_group": header[23] if heritage_known else None,
            "heritage": (HERITAGE_GROUP_NAMES.get(header[23], "unknown")
                         if heritage_known else None),
            "gender_known": gender_known,
            "gender": header[25] if gender_known else None,
            "gender_name": (GENDER_NAMES.get(header[25], "unknown")
                            if gender_known else None),
            "pk_status_known": pk_status_known,
            "pk_status": header[26] if pk_status_known else None,
            "pk_status_name": (PLAYER_KILLER_STATUS_NAMES.get(header[26], "unknown")
                               if pk_status_known else None),
            "aetheria_known": aetheria_known,
            "aetheria_bitfield": aetheria,
            "aetheria_slots": None if aetheria is None else {
                "blue": bool(aetheria & 1), "yellow": bool(aetheria & 2),
                "red": bool(aetheria & 4)},
            "raw_generation": raw_generation,
            "validated_generation": raw_generation if header_valid else None,
            "header_valid": header_valid,
            "validation_errors": errors,
            "returned": min(max(cap, 0), len(nodes)),
            "nodes": [{
                "iid": f"0x{node['iid']:08X}",
                "wcid": f"0x{node['fields'][1]:08X}",
                "parent_iid": f"0x{node['parent_iid']:08X}",
                "parent_kind": node["parent_kind"],
                "slot_kind": node["fields"][27],
                "ordinal": node["fields"][4],
                "depth": node["depth"],
                "item_type": f"0x{node['fields'][6]:08X}",
                "wielded": bool(node["fields"][8]),
                "valid_wield_locations": f"0x{node['fields'][9]:08X}",
                "current_wield_location": f"0x{node['fields'][10]:08X}",
                "item_capacity": node["fields"][11],
                "container_capacity": node["fields"][12],
                "stack_size": node["fields"][13],
                "max_stack_size": node["fields"][14],
                "base_burden": node["fields"][15],
                "base_value": node["fields"][16],
                  "metadata_flags": f"0x{node['fields'][24]:08X}",
                  "ui_effects": f"0x{node['fields'][25]:08X}",
                  "rare_id": node["fields"][26],
                  "rarity_known": bool(
                      node["fields"][24] & INVENTORY_META_RARITY),
                  "structure": (node["fields"][28] if node["fields"][24]
                                & INVENTORY_META_STRUCTURE else None),
                  "max_structure": (node["fields"][29] if node["fields"][24]
                                    & INVENTORY_META_STRUCTURE else None),
                  "cooldown_id": (node["fields"][30] if node["fields"][24]
                                  & INVENTORY_META_COOLDOWN else None),
                  "clothing_priority": (node["fields"][31] if node["fields"][24]
                                        & INVENTORY_META_CLOTHING_PRIORITY else None),
                "name": snapshot[node["offset"] + 128:node["offset"] + 192]
                    .split(b"\0", 1)[0].decode("utf-8", errors="replace"),
            } for node in nodes[:max(cap, 0)]],
        }

