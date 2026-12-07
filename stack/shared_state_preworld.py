"""Character, pre-world, external-container, and vendor readers for the AC bridge MCP server.

A mixin composed into SharedState (shared_state.py); the methods read
through the same `self` lifecycle/frame helpers as before. Split out of
ac_mcp_server.py; no behavior change.
"""
from protocol_layout import *
import ctypes
import math
import struct


class _PreworldReaders:
    def character_status(self, cap=64):
        """Copy and structurally validate the ADR 0018 character snapshot."""
        mm = self._open()
        snapshot = None
        stable = False
        for _ in range(8):
            seq0 = struct.unpack_from("<I", mm, CHARACTER_SNAPSHOT_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            snapshot = bytes(
                mm[
                    CHARACTER_SNAPSHOT_OFF:
                    CHARACTER_SNAPSHOT_OFF + CHARACTER_SNAPSHOT_SIZE
                ]
            )
            if (struct.unpack_from("<I", mm, CHARACTER_SNAPSHOT_OFF)[0] == seq0 and
                    struct.unpack_from("<I", snapshot, 0)[0] == seq0):
                stable = True
                break
        if snapshot is None:
            return {"error": "character snapshot remained unpublished or write-locked"}

        header = struct.unpack_from("<24I", snapshot, 0)
        (seq, schema, flags, player_iid, bridge_epoch, player_epoch,
         generation_lo, generation_hi, total_xp_lo, total_xp_hi,
         available_xp_lo, available_xp_hi, level, available_credits,
         primary_count, vital_count, skill_count, augmentation_count,
         invalid_reason, ordering_flags) = header[:20]
        # v148 (#3311): the vitae multiplier, its XP pool and the pool that returns the next 1%.
        vitae = struct.unpack_from("<f", snapshot, 80)[0]
        vitae_cp_pool, vitae_cp_threshold = header[21:23]
        has_vitae = bool(flags & (1 << 5))
        errors = []
        known_snapshot_flags = (1 << 6) - 1
        known_record_flags = (1 << 6) - 1
        required = 1 | 2
        if not stable:
            errors.append("torn_snapshot")
        if schema != 1:
            errors.append("schema")
        if flags & ~known_snapshot_flags:
            errors.append("flags")
        if (primary_count > CHARACTER_PRIMARY_COUNT or
                vital_count > CHARACTER_VITAL_COUNT or
                skill_count > CHARACTER_MAX_SKILLS or
                augmentation_count > CHARACTER_MAX_AUGMENTATIONS):
            errors.append("counts")
        if flags & required:
            if flags & required != required:
                errors.append("incomplete")
            if (primary_count, vital_count, skill_count) != (
                    CHARACTER_PRIMARY_COUNT, CHARACTER_VITAL_COUNT, 54):
                errors.append("core_counts")
            if invalid_reason != 0:
                errors.append("invalid_reason")
        if header[23]:
            errors.append("reserved")
        if not has_vitae and any(header[20:23]):
            errors.append("vitae_without_flag")
        if has_vitae and not (0.0 < vitae < 1.0):
            errors.append("vitae")

        primary_off = CHARACTER_SNAPSHOT_HEADER_SIZE
        vital_off = primary_off + CHARACTER_PRIMARY_COUNT * CHARACTER_STAT_RECORD_SIZE
        skill_off = vital_off + CHARACTER_VITAL_COUNT * CHARACTER_STAT_RECORD_SIZE
        augmentation_off = (
            skill_off + CHARACTER_MAX_SKILLS * CHARACTER_SKILL_RECORD_SIZE
        )

        def stat_record(offset):
            values = struct.unpack_from("<12I", snapshot, offset)
            if values[2] & ~known_record_flags:
                errors.append(f"stat_{values[0]}_flags")
            return {
                "id": values[0],
                "kind": values[1],
                "flags": values[2],
                "base": values[3],
                "effective": values[4],
                "current": values[5],
                "invested_xp": (values[7] << 32) | values[6],
                "cost_1": (values[9] << 32) | values[8],
                "cost_10": (values[11] << 32) | values[10],
            }

        primaries = [
            stat_record(primary_off + index * CHARACTER_STAT_RECORD_SIZE)
            for index in range(min(primary_count, CHARACTER_PRIMARY_COUNT))
        ]
        vitals = [
            stat_record(vital_off + index * CHARACTER_STAT_RECORD_SIZE)
            for index in range(min(vital_count, CHARACTER_VITAL_COUNT))
        ]
        skills = []
        for index in range(min(skill_count, CHARACTER_MAX_SKILLS, max(0, cap))):
            values = struct.unpack_from(
                "<14I", snapshot, skill_off + index * CHARACTER_SKILL_RECORD_SIZE
            )
            if values[1] & ~known_record_flags:
                errors.append(f"skill_{values[0]}_flags")
            if values[2] not in (0, 1, 2, 3):
                errors.append(f"skill_{values[0]}_class")
            if values[7] != 0:
                errors.append(f"skill_{values[0]}_reserved")
            skills.append({
                "id": values[0],
                "flags": values[1],
                "advancement_class": values[2],
                "display_order": values[3],
                "base": values[4],
                "effective": values[5],
                "train_credit_cost": values[6],
                "invested_xp": (values[9] << 32) | values[8],
                "cost_1": (values[11] << 32) | values[10],
                "cost_10": (values[13] << 32) | values[12],
            })
        augmentations = []
        for index in range(min(augmentation_count, CHARACTER_MAX_AUGMENTATIONS)):
            values = struct.unpack_from(
                "<3I", snapshot,
                augmentation_off + index * CHARACTER_AUGMENTATION_RECORD_SIZE,
            )
            if values[2] & ~3:
                errors.append(f"augmentation_{values[0]}_flags")
            augmentations.append({
                "catalog_id": values[0],
                "rank": values[1],
                "flags": values[2],
            })

        if len({record["id"] for record in primaries}) != len(primaries):
            errors.append("duplicate_primary")
        if len({record["id"] for record in vitals}) != len(vitals):
            errors.append("duplicate_vital")
        if skill_count <= max(0, cap):
            if len({record["id"] for record in skills}) != len(skills):
                errors.append("duplicate_skill")
        if len({record["catalog_id"] for record in augmentations}) != len(augmentations):
            errors.append("duplicate_augmentation")

        generation = (generation_hi << 32) | generation_lo
        buff_split = self._character_buff_split(player_iid, generation)
        return {
            "seq": seq,
            "schema": schema,
            "flags": flags,
            "valid": (flags & required) == required and not errors,
            "validation_errors": errors,
            "buff_split": buff_split,
            "player_iid": f"0x{player_iid:08X}",
            "bridge_epoch": bridge_epoch,
            "player_epoch": player_epoch,
            "generation": (generation_hi << 32) | generation_lo,
            "total_xp": (total_xp_hi << 32) | total_xp_lo,
            "available_xp": (available_xp_hi << 32) | available_xp_lo,
            "level": level,
            "available_skill_credits": available_credits,
            "invalid_reason": invalid_reason,
            "ordering_flags": ordering_flags,
            "vitae": {
                "present": has_vitae,
                "multiplier": round(vitae, 4) if has_vitae else 1.0,
                "percent_lost": 100 - int(vitae * 100.0 + 0.5) if has_vitae else 0,
                "cp_pool": vitae_cp_pool,
                "cp_threshold": vitae_cp_threshold,
                "xp_to_next_percent": max(0, vitae_cp_threshold - vitae_cp_pool) if has_vitae else 0,
            },
            "primary_count": primary_count,
            "vital_count": vital_count,
            "skill_count": skill_count,
            "augmentation_count": augmentation_count,
            "returned_skills": len(skills),
            "primaries": primaries,
            "vitals": vitals,
            "skills": skills,
            "augmentations": augmentations,
        }

    def _character_buff_split(self, player_iid, generation):
        """The v107 AcCharacterBuffSplit tail (#1926): each stat's neutral value and its helpful /
        harmful deltas. `matches_snapshot` is the reader rule: use it only when the player and the
        generation match the character snapshot just read. Records with no split are omitted."""
        mm = self._open()
        if len(mm) < BUFF_SPLIT_OFF + BUFF_SPLIT_SIZE:
            return {"error": "mapping predates the v107 buff split"}
        blob = None
        for _ in range(8):
            seq0 = struct.unpack_from("<I", mm, BUFF_SPLIT_OFF)[0]
            if seq0 & 1:
                continue
            blob = bytes(mm[BUFF_SPLIT_OFF:BUFF_SPLIT_OFF + BUFF_SPLIT_SIZE])
            if struct.unpack_from("<I", mm, BUFF_SPLIT_OFF)[0] == seq0:
                break
            blob = None
        if blob is None:
            return {"error": "buff split remained write-locked"}
        header = BUFF_SPLIT_HEADER_STRUCT.unpack_from(blob, 0)
        (seq, schema, flags, split_iid, player_epoch, gen_lo, gen_hi, primary_count,
         vital_count, skill_count, enchantment_count, sweep_us) = header[:12]
        split_generation = (gen_hi << 32) | gen_lo

        def records(offset, count, limit):
            out = []
            for index in range(min(count, limit)):
                rid, rflags, neutral, helpful, harmful = BUFF_SPLIT_RECORD_STRUCT.unpack_from(
                    blob, offset + index * BUFF_SPLIT_RECORD_STRUCT.size)
                if not rflags & AC_CHARACTER_BUFF_SPLIT_RECORD_VALID:
                    continue
                exact = bool(rflags & AC_CHARACTER_BUFF_SPLIT_RECORD_EXACT)
                if helpful == 0 and harmful == 0 and exact:
                    continue
                out.append({"id": rid, "neutral": neutral, "helpful": helpful,
                            "harmful": harmful, "exact": exact})
            return out

        return {
            "seq": seq,
            "schema": schema,
            "flags": flags,
            "valid": bool(flags & AC_CHARACTER_BUFF_SPLIT_VALID),
            "disabled": bool(flags & AC_CHARACTER_BUFF_SPLIT_DISABLED),
            "matches_snapshot": split_iid == player_iid and split_generation == generation,
            "player_epoch": player_epoch,
            "enchantment_count": enchantment_count,
            "sweep_microseconds": sweep_us,
            "primaries": records(BUFF_SPLIT_PRIMARIES_OFF, primary_count, 6),
            "vitals": records(BUFF_SPLIT_VITALS_OFF, vital_count, 3),
            "skills": records(BUFF_SPLIT_SKILLS_OFF, skill_count, 64),
        }

    def character_result_status(self):
        """Copy and structurally validate the retained ADR 0018 terminal."""
        mm = self._open()
        for _ in range(8):
            control = struct.unpack_from(
                "<8I", mm, CHARACTER_RESULT_CONTROL_OFF
            )
            seq0, schema, flags, bridge_epoch, published_seq = control[:5]
            if seq0 == 0:
                return {"published": False}
            if seq0 & 1:
                continue
            result = struct.unpack_from("<24I", mm, CHARACTER_RESULT_OFF)
            if struct.unpack_from(
                "<I", mm, CHARACTER_RESULT_CONTROL_OFF
            )[0] != seq0:
                continue
            errors = []
            if schema != 1:
                errors.append("schema")
            if flags & ~7:
                errors.append("flags")
            if (flags & 1) == 0:
                errors.append("not_terminal")
            if any(control[5:8]):
                errors.append("reserved")
            if published_seq == 0 or result[0] != published_seq:
                errors.append("published_seq")
            if result[1] == 0 or (result[2] == 0 and result[3] == 0):
                errors.append("request_identity")
            if result[11] < 1 or result[11] > 6:
                errors.append("terminal_state")
            return {
                "published": True,
                "valid": not errors,
                "validation_errors": errors,
                "control_seq": seq0,
                "flags": flags,
                "bridge_epoch": bridge_epoch,
                "published_seq": result[0],
                "request_seq": result[1],
                "request_id": (result[3] << 32) | result[2],
                "submitted_bridge_epoch": result[4],
                "submitted_player_epoch": result[5],
                "observed_generation": (result[7] << 32) | result[6],
                "player_iid": f"0x{result[8]:08X}",
                "operation": result[9],
                "target_id": result[10],
                "terminal_state": result[11],
                "error_code": result[12],
                "native_result": result[13],
                "before_value": result[14],
                "after_value": result[15],
                "before_advancement_class": result[16],
                "after_advancement_class": result[17],
                "before_available_xp": (result[19] << 32) | result[18],
                "after_available_xp": (result[21] << 32) | result[20],
                "before_available_skill_credits": result[22],
                "after_available_skill_credits": result[23],
            }
        return {"error": "character result remained write-locked"}

    def preworld_status(self, cap=32):
      """Copy and structurally validate the ADR 0020 pre-world roster."""
      mm = self._open()
      directory = struct.unpack_from("<12I", mm, PREWORLD_EXTENSION_OFF)
      directory_valid = (
          directory[0] == PREWORLD_EXTENSION_MAGIC and
          directory[1] == PREWORLD_EXTENSION_SCHEMA and
          directory[2] == PREWORLD_EXTENSION_SIZE and
          directory[3] != 0 and
          directory[4] == PREWORLD_EXTENSION_HEADER_SIZE and
          directory[5] == PREWORLD_SNAPSHOT_SIZE and
          directory[6] == PREWORLD_MAILBOX_OFF - PREWORLD_EXTENSION_OFF and
          directory[7] == PREWORLD_MAILBOX_SIZE and
          directory[8] == PREWORLD_RESULT_CONTROL_OFF - PREWORLD_EXTENSION_OFF and
          directory[9] == PREWORLD_RESULT_CONTROL_SIZE and
          directory[10] == PREWORLD_RESULT_OFF - PREWORLD_EXTENSION_OFF and
          directory[11] == PREWORLD_RESULT_SIZE
      )
      snapshot = None
      stable = False
      for _ in range(8):
          seq0 = struct.unpack_from("<I", mm, PREWORLD_SNAPSHOT_OFF)[0]
          if not seq0 or seq0 & 1:
              continue
          snapshot = bytes(mm[PREWORLD_SNAPSHOT_OFF:
                              PREWORLD_SNAPSHOT_OFF + PREWORLD_SNAPSHOT_SIZE])
          if (struct.unpack_from("<I", mm, PREWORLD_SNAPSHOT_OFF)[0] == seq0 and
                  struct.unpack_from("<I", snapshot, 0)[0] == seq0):
              stable = True
              break
      if snapshot is None:
          return {"directory_valid": directory_valid,
                  "error": "pre-world snapshot remained unpublished or write-locked"}
      header = struct.unpack_from("<24I", snapshot, 0)
      (seq, schema, flags, bridge_epoch, generation_lo, generation_hi,
       hash_lo, hash_hi, mode, availability, selected_gid, allowed,
       active_count, deleted_count, identity_count, invalid_reason,
       stale_ticks, native_status) = header[:18]
      errors = []
      required = 1 | 2
      if not stable:
          errors.append("torn_snapshot")
      if not directory_valid or bridge_epoch != directory[3]:
          errors.append("directory")
      if schema != 1:
          errors.append("schema")
      if flags & ~0x1F:
          errors.append("flags")
      if mode > 4 or availability & ~0x1F:
          errors.append("mode_or_availability")
      if (identity_count > PREWORLD_MAX_IDENTITIES or
              active_count + deleted_count != identity_count):
          errors.append("counts")
      if flags & required:
          if flags & required != required:
              errors.append("incomplete")
          if flags & ((1 << 3) | (1 << 4)):
              errors.append("invalid_complete")
          if invalid_reason != 0 and not flags & (1 << 2):
              errors.append("invalid_reason")
      if any(header[18:24]):
          errors.append("reserved")

      identities = []
      seen = set()
      for index in range(min(identity_count, PREWORLD_MAX_IDENTITIES)):
          off = 96 + index * PREWORLD_IDENTITY_SIZE
          fields = struct.unpack_from("<8I", snapshot, off)
          raw_bytes = snapshot[off + 32:off + 96]
          display_bytes = snapshot[off + 96:off + 160]
          raw_terminated = b"\0" in raw_bytes
          display_terminated = b"\0" in display_bytes
          gid, identity_flags, order, native_slot, greyed = fields[:5]
          if (not gid or gid in seen or order != index or
                  identity_flags & ~0x3F or
                  not identity_flags & 1 or not raw_terminated):
              errors.append(f"identity_{index}")
          if identity_flags & (1 << 1) and not display_terminated:
              errors.append(f"display_{index}")
          if identity_flags & (1 << 5):
              if native_slot != 0xFFFFFFFF:
                  errors.append(f"deleted_slot_{index}")
          elif native_slot >= active_count:
              errors.append(f"active_slot_{index}")
          if bool(identity_flags & (1 << 4)) != bool(
                  greyed or identity_flags & (1 << 5)):
              errors.append(f"deleted_state_{index}")
          seen.add(gid)
          identities.append({
              "gid": f"0x{gid:08X}",
              "flags": identity_flags,
              "roster_order": order,
              "native_slot": native_slot,
              "greyed_seconds": greyed,
              "raw_name": raw_bytes.split(b"\0", 1)[0]
                  .decode("utf-8", errors="replace"),
              "display_name": display_bytes.split(b"\0", 1)[0]
                  .decode("utf-8", errors="replace"),
              "enter_eligible": bool(identity_flags & (1 << 2)),
              "delete_eligible": bool(identity_flags & (1 << 3)),
              "soft_deleted": bool(identity_flags & (1 << 4)),
              "deleted_set": bool(identity_flags & (1 << 5)),
          })
      errors = sorted(set(errors))
      structurally_valid = (
          (flags & required) == required and not errors
      )
      stale = bool(flags & (1 << 2))
      overflow = bool(flags & (1 << 3))
      malformed = bool(flags & (1 << 4))
      mode_names = {0: "unavailable", 1: "character_list",
                    2: "creating", 3: "entering", 4: "in_world"}
      return {
          "directory_valid": directory_valid,
          "stable": stable,
          "seq": seq,
          "schema": schema,
          "flags": flags,
          "valid": structurally_valid,
          "actionable": (
              structurally_valid and not stale and
              mode == 1 and availability != 0
          ),
          "stale": stale,
          "overflow": overflow,
          "malformed": malformed,
          "validation_errors": errors,
          "bridge_epoch": bridge_epoch,
          "generation": (generation_hi << 32) | generation_lo,
          "content_hash": f"0x{((hash_hi << 32) | hash_lo):016X}",
          "mode": mode_names.get(mode, f"unknown_{mode}"),
          "availability": availability,
          "selected_gid": f"0x{selected_gid:08X}",
          "allowed_characters": allowed,
          "active_count": active_count,
          "deleted_count": deleted_count,
          "identity_count": identity_count,
          "invalid_reason": invalid_reason,
          "stale_ticks": stale_ticks,
          "native_set_status": native_status,
          "returned": min(max(cap, 0), len(identities)),
            "identities": identities[:max(cap, 0)],
        }

    @staticmethod
    def _preworld_creation_proposal(data, off):
        integers = struct.unpack_from("<22I", data, off)
        floats = struct.unpack_from("<6f", data, off + 88)
        attributes = struct.unpack_from("<6I", data, off + 112)
        skill_count = struct.unpack_from("<I", data, off + 136)[0]
        skill_levels = struct.unpack_from("<128I", data, off + 140)
        name_bytes = data[off + 652:off + 716]
        signed = lambda value: value if value < 0x80000000 else value - 0x100000000
        return {
            "schema": integers[0],
            "flags": integers[1],
            "catalog_generation": (integers[3] << 32) | integers[2],
            "heritage_key": integers[4],
            "gender_key": integers[5],
            "template_index": signed(integers[6]),
            "start_area": integers[7],
            "eyes_index": signed(integers[8]),
            "nose_index": signed(integers[9]),
            "mouth_index": signed(integers[10]),
            "hair_color_index": signed(integers[11]),
            "eye_color_index": signed(integers[12]),
            "hair_style_index": signed(integers[13]),
            "headgear_style_index": signed(integers[14]),
            "headgear_color_index": signed(integers[15]),
            "shirt_style_index": signed(integers[16]),
            "shirt_color_index": signed(integers[17]),
            "trousers_style_index": signed(integers[18]),
            "trousers_color_index": signed(integers[19]),
            "footwear_style_index": signed(integers[20]),
            "footwear_color_index": signed(integers[21]),
            "skin_shade": floats[0],
            "hair_shade": floats[1],
            "headgear_shade": floats[2],
            "shirt_shade": floats[3],
            "trousers_shade": floats[4],
            "footwear_shade": floats[5],
            "attributes": list(attributes),
            "skill_count": skill_count,
            "skill_levels": list(skill_levels[:min(skill_count, 128)]),
            "requested_name": name_bytes.split(b"\0", 1)[0].decode(
                "utf-8", errors="replace"),
        }

    def preworld_creation_status(self, cap=128):
        """Copy and validate the v50 dynamic character-creation catalog/state."""
        mm = self._open()
        directory = struct.unpack_from("<16I", mm, PREWORLD_CREATION_OFF)
        expected_state_offset = (
            PREWORLD_CREATION_STATE_OFF - PREWORLD_CREATION_OFF)
        expected_request_offset = (
            PREWORLD_CREATION_REQUEST_OFF - PREWORLD_CREATION_OFF)
        expected_result_offset = (
            PREWORLD_CREATION_RESULT_OFF - PREWORLD_CREATION_OFF)
        directory_valid = (
            directory[0] == PREWORLD_CREATION_EXTENSION_MAGIC and
            directory[1] == PREWORLD_CREATION_EXTENSION_SCHEMA and
            directory[2] == PREWORLD_CREATION_EXTENSION_SIZE and
            directory[3] != 0 and
            directory[4] == PREWORLD_CREATION_EXTENSION_HEADER_SIZE and
            directory[5] == PREWORLD_CREATION_CATALOG_SIZE and
            directory[6] == expected_state_offset and
            directory[7] == PREWORLD_CREATION_STATE_SIZE and
            directory[8] == expected_request_offset and
            directory[9] == PREWORLD_CREATION_REQUEST_SIZE and
            directory[10] == expected_result_offset and
            directory[11] == PREWORLD_CREATION_RESULT_SIZE and
            not any(directory[12:16])
        )

        def stable_copy(off, size):
            candidate = None
            for _ in range(8):
                seq0 = struct.unpack_from("<I", mm, off)[0]
                if not seq0 or seq0 & 1:
                    continue
                candidate = bytes(mm[off:off + size])
                if (struct.unpack_from("<I", mm, off)[0] == seq0 and
                        struct.unpack_from("<I", candidate, 0)[0] == seq0):
                    return candidate, True
            return candidate, False

        catalog, catalog_stable = stable_copy(
            PREWORLD_CREATION_CATALOG_OFF,
            PREWORLD_CREATION_CATALOG_SIZE)
        state, state_stable = stable_copy(
            PREWORLD_CREATION_STATE_OFF,
            PREWORLD_CREATION_STATE_SIZE)
        if catalog is None or state is None:
            return {
                "directory_valid": directory_valid,
                "error": "creation catalog/state remained unpublished or write-locked",
            }

        catalog_header = struct.unpack_from("<32I", catalog, 0)
        state_header = struct.unpack_from("<32I", state, 0)
        catalog_errors = []
        state_errors = []
        option_count = catalog_header[8]
        if not catalog_stable:
            catalog_errors.append("torn")
        if not directory_valid or catalog_header[3] != directory[3]:
            catalog_errors.append("directory")
        if catalog_header[1] != 1:
            catalog_errors.append("schema")
        # v139: bit 4 is AC_PREWORLD_CREATION_CATALOG_BARBER (retail's barber page, in world; #2903).
        if catalog_header[2] & ~0x1F:
            catalog_errors.append("flags")
        if option_count > PREWORLD_CREATION_MAX_OPTIONS:
            catalog_errors.append("option_count")
        if any(catalog_header[14:32]):
            catalog_errors.append("reserved")

        options = []
        option_cap = min(max(cap, 0), option_count,
                         PREWORLD_CREATION_MAX_OPTIONS)
        for index in range(option_cap):
            off = (PREWORLD_CREATION_CATALOG_HEADER_SIZE +
                   index * PREWORLD_CREATION_OPTION_SIZE)
            fields = struct.unpack_from("<7I2i3I64s", catalog, off)
            label_bytes = fields[12]
            if fields[0] < 1 or fields[0] > 16 or fields[4] & ~0x3F:
                catalog_errors.append(f"option_{index}")
            options.append({
                "kind": fields[0],
                "native_index": fields[1],
                "heritage_key": fields[2],
                "gender_key": fields[3],
                "flags": fields[4],
                "data_id0": f"0x{fields[5]:08X}",
                "data_id1": f"0x{fields[6]:08X}",
                "value0": fields[7],
                "value1": fields[8],
                "label": label_bytes.split(b"\0", 1)[0].decode(
                    "utf-8", errors="replace"),
            })

        if not state_stable:
            state_errors.append("torn")
        if not directory_valid or state_header[3] != directory[3]:
            state_errors.append("directory")
        if state_header[1] != 1:
            state_errors.append("schema")
        # v139: bit 5 is AC_PREWORLD_CREATION_STATE_BARBER.
        if state_header[2] & ~0x3F:
            state_errors.append("flags")
        if any(state_header[23:32]):
            state_errors.append("reserved")
        echo = self._preworld_creation_proposal(
            state, PREWORLD_CREATION_STATE_HEADER_SIZE)
        if echo["schema"] != 1 or echo["flags"] != 0:
            state_errors.append("echo")
        if echo["skill_count"] > 128:
            state_errors.append("skill_count")

        return {
            "directory_valid": directory_valid,
            "bridge_epoch": directory[3],
            "catalog": {
                "stable": catalog_stable,
                "valid": (
                    (catalog_header[2] & 0x3) == 0x3 and
                    not catalog_errors),
                "validation_errors": sorted(set(catalog_errors)),
                "seq": catalog_header[0],
                "flags": catalog_header[2],
                "generation": (
                    (catalog_header[5] << 32) | catalog_header[4]),
                "content_hash": (
                    f"0x{((catalog_header[7] << 32) | catalog_header[6]):016X}"),
                "option_count": option_count,
                "start_area_count": catalog_header[9],
                "heritage_count": catalog_header[10],
                "gender_count": catalog_header[11],
                "skill_count": catalog_header[12],
                "invalid_reason": catalog_header[13],
                "returned": len(options),
                "options": options,
            },
            "state": {
                "stable": state_stable,
                "valid": (
                    (state_header[2] & 0x7) == 0x7 and
                    not state_errors),
                "validation_errors": sorted(set(state_errors)),
                "seq": state_header[0],
                "flags": state_header[2],
                "catalog_generation": (
                    (state_header[5] << 32) | state_header[4]),
                "generation": (
                    (state_header[7] << 32) | state_header[6]),
                "content_hash": (
                    f"0x{((state_header[9] << 32) | state_header[8]):016X}"),
                "total_attribute_credits": state_header[10],
                "remaining_attribute_credits": state_header[11],
                "total_skill_credits": state_header[12],
                "remaining_skill_credits": state_header[13],
                "verification_state": state_header[14],
                "name_entered": state_header[15],
                "preview_setup_id": f"0x{state_header[16]:08X}",
                "preview_part_count": state_header[17],
                "part_swap_count": state_header[18],
                "texture_override_count": state_header[19],
                "palette_shift_count": state_header[20],
                "palette_count": state_header[21],
                "invalid_reason": state_header[22],
                "echo": echo,
            },
        }

    def preworld_mailbox_words(self):
      """The 16 raw AcPreWorldOperationMailbox words, read passively (no mutex).
      A single unlocked copy can be mid-update; diagnostics only, never a gate."""
      return struct.unpack_from("<16I", self._open(), PREWORLD_MAILBOX_OFF)

    def preworld_result_status(self):
      """Copy and structurally validate the retained ADR 0020 terminal."""
      mm = self._open()
      for _ in range(8):
          control = struct.unpack_from(
              "<8I", mm, PREWORLD_RESULT_CONTROL_OFF)
          seq0, schema, flags, bridge_epoch, published_seq = control[:5]
          if seq0 == 0:
              return {"published": False}
          if seq0 & 1:
              continue
          result = struct.unpack_from("<16I", mm, PREWORLD_RESULT_OFF)
          creation_detail = bytes(
              mm[PREWORLD_CREATION_RESULT_OFF:
                 PREWORLD_CREATION_RESULT_OFF +
                 PREWORLD_CREATION_RESULT_SIZE])
          if struct.unpack_from(
                  "<I", mm, PREWORLD_RESULT_CONTROL_OFF)[0] != seq0:
              continue
          errors = []
          if schema != 1:
              errors.append("schema")
          if flags & ~0x3 or not flags & 0x1:
              errors.append("flags")
          if any(control[5:8]):
              errors.append("reserved")
          if published_seq == 0 or result[0] != published_seq:
              errors.append("published_seq")
          if result[1] == 0 or (result[2] == 0 and result[3] == 0):
              errors.append("request_identity")
          if result[9] < 1 or result[9] > 6:
              errors.append("terminal_state")
          if result[7] < 1 or result[7] > 10:
              errors.append("operation")
          if any(result[14:16]):
              errors.append("reserved_result")
          detail = None
          if 4 <= result[7] <= 9:
              detail_fields = struct.unpack_from(
                  "<8I64s", creation_detail, 0)
              detail_errors = []
              if detail_fields[0] != 1:
                  detail_errors.append("schema")
              if detail_fields[1] & ~0x7 or not detail_fields[1] & 0x1:
                  detail_errors.append("flags")
              if (detail_fields[2] != result[2] or
                      detail_fields[3] != result[3]):
                  detail_errors.append("request_identity")
              if any(detail_fields[6:8]):
                  detail_errors.append("reserved")
              returned_name_flagged = bool(detail_fields[1] & 0x2)
              automatic_entry = bool(detail_fields[1] & 0x4)
              raw_returned_name = detail_fields[8]
              returned_name = None
              if returned_name_flagged:
                  terminated_name = raw_returned_name.split(b"\0", 1)
                  encoded_name = terminated_name[0]
                  if (len(terminated_name) != 2 or not encoded_name or
                          any(value < 0x20 or value > 0x7E
                              for value in encoded_name) or
                          result[9] != 1 or result[7] not in (7, 8) or
                          detail_fields[5] == 0):
                      detail_errors.append("returned_name")
                  else:
                      returned_name = encoded_name.decode("ascii")
              elif any(raw_returned_name):
                  detail_errors.append("returned_name")
              if automatic_entry and not returned_name_flagged:
                  detail_errors.append("automatic_entry")
              detail = {
                  "valid": not detail_errors,
                  "validation_errors": detail_errors,
                  "flags": detail_fields[1],
                  "request_id": (
                      (detail_fields[3] << 32) | detail_fields[2]),
                  "verification_response": detail_fields[4],
                  "result_gid": f"0x{detail_fields[5]:08X}",
                  "returned_name": returned_name,
                  "automatic_entry": automatic_entry,
              }
              if detail_errors:
                  errors.append("creation_detail")
          return {
            "published": True,
            "valid": not errors,
            "validation_errors": errors,
            "control_seq": seq0,
            "flags": flags,
            "reconciled": bool(flags & 0x2),
            "bridge_epoch": bridge_epoch,
            "published_seq": result[0],
            "request_seq": result[1],
            "request_id": (result[3] << 32) | result[2],
            "submitted_bridge_epoch": result[4],
            "observed_generation": (result[6] << 32) | result[5],
            "operation": result[7],
            "target_gid": f"0x{result[8]:08X}",
            "terminal_state": result[9],
            "error_code": result[10],
            "native_result": result[11],
            "observed_mode": result[12],
              "observed_selected_gid": f"0x{result[13]:08X}",
              "creation_detail": detail,
          }
      return {"error": "pre-world result remained write-locked"}

    def external_container_v43_status(self, cap=50):
        """Stable, fail-closed ADR 0017 external-container session snapshot."""
        mm = self._open()
        directory = struct.unpack_from("<16I", mm, INVENTORY_EXTENSION_OFF)
        directory_valid = (
            directory[0] == INVENTORY_EXTENSION_MAGIC and
            directory[1] == INVENTORY_EXTENSION_SCHEMA and
            directory[2] == INVENTORY_EXTENSION_SIZE and directory[3] != 0 and
            directory[6] == EXTERNAL_SNAPSHOT_OFF - INVENTORY_EXTENSION_OFF and
            directory[7] == EXTERNAL_SNAPSHOT_SIZE
        )
        snapshot = None
        stable = False
        for _ in range(8):
            seq0 = struct.unpack_from("<I", mm, EXTERNAL_SNAPSHOT_OFF)[0]
            if seq0 & 1:
                continue
            snapshot = bytes(mm[EXTERNAL_SNAPSHOT_OFF:
                                EXTERNAL_SNAPSHOT_OFF + EXTERNAL_SNAPSHOT_SIZE])
            if (struct.unpack_from("<I", mm, EXTERNAL_SNAPSHOT_OFF)[0] == seq0 and
                    struct.unpack_from("<I", snapshot, 0)[0] == seq0):
                stable = True
                break
        if snapshot is None:
            return {"directory_valid": directory_valid,
                    "error": "external snapshot remained write-locked"}

        header = struct.unpack_from("<32I", snapshot, 0)
        flags = header[6]
        node_count = header[8]
        declared = header[7]
        direct = header[9]
        recursive = header[10]
        external_flags = header[27]
        valid = bool(flags & 1)
        complete = bool(flags & 2)
        active = bool(external_flags & 1)
        opening = bool(external_flags & 2)
        close_reason = header[19]
        raw_generation = (header[5] << 32) | header[4]
        errors = []
        if not stable:
            errors.append("torn_snapshot")
        if not directory_valid:
            errors.append("directory")
        if header[1] != 2 or header[2] != EXTERNAL_SNAPSHOT_SIZE:
            errors.append("schema")
        if flags & ~0x1F or external_flags & ~0xF:
            errors.append("flags")
        if (active and opening) or active != valid:
            errors.append("state")
        if (node_count > EXTERNAL_MAX_NODES or declared < node_count or
                direct > EXTERNAL_MAX_DIRECT or direct > node_count or
                recursive != node_count - direct):
            errors.append("counts")
        incomplete_flags = (1 << 2) | (1 << 3) | (1 << 4)
        if ((not valid and (node_count or complete)) or
                (complete and (flags & incomplete_flags or declared != node_count)) or
                ((active or opening) and (not header[15] or not header[3])) or
                (active and (not header[16] or close_reason)) or
                (opening and (not header[17] or header[16] != header[17] or close_reason)) or
                (close_reason and not header[16]) or close_reason > 4 or
                ((active or opening or close_reason) and not header[18])):
            errors.append("state")
        if active and b"\0" not in snapshot[128:192]:
            errors.append("root_name")

        nodes = []
        by_iid = {}
        ordinal_namespaces = {}
        observed_direct = 0
        if node_count <= EXTERNAL_MAX_NODES:
            for index in range(node_count):
                off = EXTERNAL_SNAPSHOT_HEADER_SIZE + index * INVENTORY_NODE_SIZE
                fields = struct.unpack_from("<32I", snapshot, off)
                node = {"iid": fields[0], "parent_iid": fields[2],
                        "parent_kind": fields[3], "ordinal": fields[4],
                        "depth": fields[5],
                        "fields": fields, "offset": off}
                if (not node["iid"] or node["iid"] == header[16] or
                        node["iid"] in by_iid or fields[8] or
                        node["depth"] > 16 or node["parent_kind"] not in (2, 4) or
                        fields[27] not in (1, 2)):
                    errors.append("node")
                if fields[24] & 1 and b"\0" not in snapshot[off + 128:off + 192]:
                    errors.append("name")
                observed_direct += node["parent_kind"] == 4
                namespace = (node["parent_iid"], node["parent_kind"],
                             fields[27])
                ordinal_namespaces.setdefault(namespace, []).append(fields[4])
                by_iid[node["iid"]] = node
                nodes.append(node)
            if observed_direct != direct:
                errors.append("direct_count")
            if any(sorted(values) != list(range(len(values)))
                   for values in ordinal_namespaces.values()):
                errors.append("ordinal")
            for node in nodes:
                if node["parent_kind"] == 4:
                    if node["parent_iid"] != header[16] or node["depth"] != 0:
                        errors.append("external_parent")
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
        close_names = {0: "none", 1: "user", 2: "range", 3: "server",
                       4: "player_epoch"}
        return {
            "directory_valid": directory_valid,
            "bridge_epoch": directory[3],
            "seq": header[0], "stable": stable,
            "flags": flags, "external_flags": external_flags,
            "valid": valid, "complete": complete,
            "active": active, "opening": opening,
            "house_storage": bool(external_flags & 4),
            "house_hook": bool(external_flags & 8),
            "player_epoch": header[3],
            "player_object_id": f"0x{header[15]:08X}",
            "root_iid": f"0x{header[16]:08X}",
            "requested_iid": f"0x{header[17]:08X}",
            "session_generation": header[18],
            "close_reason": close_names.get(close_reason, f"unknown_{close_reason}"),
            "raw_generation": raw_generation,
            "validated_generation": raw_generation if not errors else None,
            "header_valid": not errors,
            "validation_errors": errors,
            "name": snapshot[128:192].split(b"\0", 1)[0]
                .decode("utf-8", errors="replace"),
            "wcid": f"0x{header[20]:08X}",
            "item_type": f"0x{header[21]:08X}",
            "base_icon_did": f"0x{header[22]:08X}",
            "underlay_icon_did": f"0x{header[23]:08X}",
            "overlay_icon_did": f"0x{header[24]:08X}",
            "ui_effects": f"0x{header[28]:08X}",
            "item_capacity": header[11],
            "container_capacity": header[12],
            "declared_node_count": declared,
            "node_count": node_count,
            "direct_count": direct,
            "recursive_count": recursive,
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
                "item_capacity": node["fields"][11],
                "container_capacity": node["fields"][12],
                "stack_size": node["fields"][13],
                  "max_stack_size": node["fields"][14],
                  "metadata_flags": f"0x{node['fields'][24]:08X}",
                  "rarity_known": bool(
                      node["fields"][24] & INVENTORY_META_RARITY),
                  "rare_id": node["fields"][26],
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

    def vendor_v44_status(self, cap=100):
        """Stable, fail-closed ADR 0017 read-only vendor session snapshot."""
        mm = self._open()
        directory = struct.unpack_from("<16I", mm, INVENTORY_EXTENSION_OFF)
        directory_valid = (
            directory[0] == INVENTORY_EXTENSION_MAGIC and
            directory[1] == INVENTORY_EXTENSION_SCHEMA and
            directory[2] == INVENTORY_EXTENSION_SIZE and directory[3] != 0 and
            directory[8] == VENDOR_SNAPSHOT_OFF - INVENTORY_EXTENSION_OFF and
            directory[9] == VENDOR_SNAPSHOT_SIZE
        )
        snapshot = None
        stable = False
        for _ in range(8):
            seq0 = struct.unpack_from("<I", mm, VENDOR_SNAPSHOT_OFF)[0]
            if seq0 & 1:
                continue
            snapshot = bytes(mm[VENDOR_SNAPSHOT_OFF:
                                VENDOR_SNAPSHOT_OFF + VENDOR_SNAPSHOT_SIZE])
            if (struct.unpack_from("<I", mm, VENDOR_SNAPSHOT_OFF)[0] == seq0 and
                    struct.unpack_from("<I", snapshot, 0)[0] == seq0):
                stable = True
                break
        if snapshot is None:
            return {"directory_valid": directory_valid,
                    "error": "vendor snapshot remained write-locked"}

        header = struct.unpack_from("<27I2f3I", snapshot, 0)
        flags = header[6]
        item_count = header[8]
        declared = header[7]
        stock_count = header[9]
        recent_count = header[10]
        candidate_count = header[11]
        active = bool(flags & (1 << 2))
        valid = bool(flags & 1)
        complete = bool(flags & 2)
        alternate = bool(flags & (1 << 3))
        close_reason = header[15]
        raw_generation = (header[5] << 32) | header[4]
        errors = []
        if not stable:
            errors.append("torn_snapshot")
        if not directory_valid:
            errors.append("directory")
        if header[1] != 2 or header[2] != VENDOR_SNAPSHOT_SIZE:
            errors.append("schema")
        if flags & ~0x7F:
            errors.append("flags")
        if (item_count > VENDOR_MAX_ITEMS or declared < item_count or
                stock_count + recent_count + candidate_count != item_count):
            errors.append("counts")
        if (header[26] > 1 or not math.isfinite(header[27]) or
                not math.isfinite(header[28])):
            errors.append("profile")
        if alternate and recent_count:
            errors.append("alternate_recent")
        failure_flags = (1 << 4) | (1 << 5) | (1 << 6)
        if ((flags & failure_flags) or
                (complete and (not valid or declared != item_count)) or
                (not valid and (item_count or complete or active)) or
                (active and (not valid or not header[12] or not header[14] or
                             close_reason or not header[13] or
                             not header[29])) or
                (not active and item_count) or close_reason > 4):
            errors.append("state")
        if b"\0" not in snapshot[128:192]:
            errors.append("currency_name")
        if active and b"\0" not in snapshot[192:256]:
            errors.append("vendor_name")

        items = []
        seen = set()
        observed = [0, 0, 0]
        rejection_flags = 0xFC0
        known_item_flags = 0xFFF
        for index in range(min(item_count, VENDOR_MAX_ITEMS)):
            off = VENDOR_SNAPSHOT_HEADER_SIZE + index * VENDOR_ITEM_SIZE
            fields = struct.unpack_from("<16I", snapshot, off)
            category = fields[3] & 0x7
            category_index = {1: 0, 2: 1, 4: 2}.get(category)
            if (not fields[0] or fields[0] in seen or
                    fields[3] & ~known_item_flags or category_index is None or
                    fields[8] != header[13]):
                errors.append("item")
            else:
                observed[category_index] += 1
            if fields[3] & (1 << 4):
                if category != 1 or fields[4] != 0xFFFFFFFF or fields[5] != 0xFFFFFFFF:
                    errors.append("unlimited")
            elif fields[4] > fields[5]:
                errors.append("quantity")
            if category == 4:
                accepted = bool(fields[3] & (1 << 3))
                rejected = bool(fields[3] & rejection_flags)
                if accepted == rejected:
                    errors.append("acceptance")
                if (not header[26] and fields[15] & 1 and
                        not fields[3] & (1 << 11)):
                    errors.append("magic_policy")
            elif fields[3] & ((1 << 3) | (1 << 5) | rejection_flags):
                errors.append("item_flags")
            if fields[13] & 1 and b"\0" not in snapshot[off + 64:off + 128]:
                errors.append("name")
            seen.add(fields[0])
            items.append((fields, off))
        if observed != [stock_count, recent_count, candidate_count]:
            errors.append("observed_counts")
        errors = sorted(set(errors))
        close_names = {0: "none", 1: "user", 2: "range", 3: "server",
                       4: "player_epoch"}
        return {
            "directory_valid": directory_valid,
            "bridge_epoch": directory[3],
            "seq": header[0], "stable": stable,
            "flags": flags, "valid": valid, "complete": complete,
            "active": active, "alternate_currency": alternate,
            "player_epoch": header[3],
            "vendor_iid": f"0x{header[12]:08X}",
            "currency_wcid": f"0x{header[13]:08X}",
            "session_generation": header[14],
            "response_generation": header[29],
            "close_reason": close_names.get(close_reason, f"unknown_{close_reason}"),
            "available_currency": header[16],
            "raw_generation": raw_generation,
            "validated_generation": raw_generation if not errors else None,
            "header_valid": not errors,
            "validation_errors": errors,
            "declared_item_count": declared,
            "item_count": item_count,
            "stock_count": stock_count,
            "recently_sold_count": recent_count,
            "player_sell_candidate_count": candidate_count,
            "accepted_item_types": f"0x{header[23]:08X}",
            "minimum_value": ctypes.c_int32(header[24]).value,
            "maximum_value": ctypes.c_int32(header[25]).value,
            "accepts_magic": bool(header[26]),
            "buy_price_multiplier": header[27],
            "sell_price_multiplier": header[28],
            "currency_name": snapshot[128:192].split(b"\0", 1)[0]
                .decode("utf-8", errors="replace"),
            "vendor_name": snapshot[192:256].split(b"\0", 1)[0]
                .decode("utf-8", errors="replace"),
            "returned": min(max(cap, 0), len(items)),
            "items": [{
                "iid": f"0x{fields[0]:08X}",
                "wcid": f"0x{fields[1]:08X}",
                "ordinal": fields[2],
                "flags": f"0x{fields[3]:08X}",
                "quantity": fields[4],
                "maximum_quantity": fields[5],
                "unit_price": fields[6],
                "total_price": fields[7],
                "unit_value": struct.unpack_from("<I", snapshot, off + 128)[0],
                "currency_wcid": f"0x{fields[8]:08X}",
                "base_icon_did": f"0x{fields[9]:08X}",
                "underlay_icon_did": f"0x{fields[10]:08X}",
                "overlay_icon_did": f"0x{fields[11]:08X}",
                "item_type": f"0x{fields[12]:08X}",
                "metadata_flags": f"0x{fields[13]:08X}",
                "client_flags": f"0x{fields[14]:08X}",
                "ui_effects": f"0x{fields[15]:08X}",
                "name": snapshot[off + 64:off + 128].split(b"\0", 1)[0]
                    .decode("utf-8", errors="replace"),
            } for fields, off in items[:max(cap, 0)]],
        }

