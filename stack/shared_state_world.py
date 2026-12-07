"""World/scene, audio, and HUD channel readers for the AC bridge MCP server.

A mixin composed into SharedState (shared_state.py); the methods read
through the same `self` lifecycle/frame helpers as before. Split out of
ac_mcp_server.py; no behavior change.
"""
from protocol_layout import *
import math
import struct
from audio_decode import (
    _audio_mode_name, _decode_audio_control_flags, _AUDIO_FAULT_NAMES)


def _nameplate_relation(flags):
    if not flags & AC_NAMEPLATE_RELATION_VALID:
        return "unknown"
    if flags & AC_NAMEPLATE_ATTACKABLE:
        return "hostile"
    return "player" if flags & AC_NAMEPLATE_PLAYER else "npc"


def _decode_nameplate_entry(blob, off):
    oid, flags, distance, _reserved, raw = NAMEPLATE_ENTRY_STRUCT.unpack_from(blob, off)
    return {"object_id": f"0x{oid:08X}", "object_int": oid, "flags": flags,
            "relation_valid": bool(flags & AC_NAMEPLATE_RELATION_VALID),
            "attackable": bool(flags & AC_NAMEPLATE_ATTACKABLE),
            "player": bool(flags & AC_NAMEPLATE_PLAYER),
            "relation": _nameplate_relation(flags),
            "distance": round(distance, 2),
            "name": raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")
            if flags & AC_NAMEPLATE_NAME_VALID else ""}


def _decode_action_bar_spell(blob, off, index):
    """One AcActionBarSpell at off in blob (a favorite, or v146 the endowment's spell)."""
    (spell_id, icon_id, icon_power_level, spell_flags, school, category, bitfield,
     target_type, base_mana, power, display_order, recovery,
     cooldown_duration, cooldown_remaining) = struct.unpack_from("<8I3i3f", blob, off)
    name = blob[off + 56:off + 120].split(b"\0", 1)[0].decode("utf-8", errors="replace")
    description = blob[off + 120:off + 120 + ACTION_BAR_SPELL_DESC_MAX].split(b"\0", 1)[0].decode(
        "utf-8", errors="replace")
    return {
        "index": index,
        "spell_id": f"0x{spell_id:08X}", "spell_id_int": spell_id,
        "icon_id": f"0x{icon_id:08X}", "icon_id_int": icon_id,
        "icon_power_level": icon_power_level,
        "flags": spell_flags,
        "metadata_valid": bool(spell_flags & 1),
        "cooldown_active": bool(spell_flags & 2),
        "school": school, "category": category, "bitfield": bitfield,
        "target_type": target_type, "base_mana": base_mana,
        "power": power, "display_order": display_order,
        "recovery_interval": round(recovery, 4),
        "cooldown_duration": round(cooldown_duration, 4),
        "cooldown_remaining": round(cooldown_remaining, 4),
        "name": name, "description": description,
    }


def _book_text(blob):
    return blob.split(b"\0", 1)[0].decode("cp1252", errors="replace")  # the client's Windows-1252 text


def _decode_book(seq, header, pages_blob, page_count, all_text):
    """One consistent v159 book session (its 256-byte header and page_count pages) as a dict."""
    (_seq, schema, flags, bridge_epoch, book_iid, generation, max_pages, max_chars, source_page_count,
     raw_page_count, current_page, scribe_id, last_request_seq, last_result,
     last_refusal, _reserved) = BOOK_SESSION_STRUCT.unpack_from(header, 0)
    if schema != AC_BOOK_SCHEMA:
        return {"error": "unsupported book contract"}
    if raw_page_count > AC_BOOK_MAX_PAGES:
        return {"error": "book page count exceeds protocol capacity"}
    pages = []
    for index in range(page_count):
        off = index * BOOK_PAGE_SIZE
        page_flags, author_id, text_length, _page_reserved = BOOK_PAGE_STRUCT.unpack_from(pages_blob, off)
        page = {
            "index": index, "flags": [name for bit, name in BOOK_PAGE_FLAGS.items() if page_flags & bit],
            "author_id": f"0x{author_id:08X}",
            "author": _book_text(pages_blob[off + 16:off + 16 + AC_BOOK_AUTHOR_MAX]),
            "text_length": text_length,
        }
        if all_text or index == current_page:
            text_off = off + 16 + AC_BOOK_AUTHOR_MAX
            page["text"] = _book_text(pages_blob[text_off:text_off + AC_BOOK_PAGE_TEXT_MAX])
        pages.append(page)
    return {
        "seq": seq, "schema": schema, "flags": [name for bit, name in BOOK_FLAGS.items() if flags & bit],
        "valid": bool(flags & AC_BOOK_VALID), "open": bool(flags & AC_BOOK_OPEN),
        "shown": bool(flags & AC_BOOK_SHOWN), "bridge_epoch": bridge_epoch,
        "book_iid": f"0x{book_iid:08X}", "book_generation": generation,
        "title": _book_text(header[64:64 + AC_BOOK_TITLE_MAX]),
        "scribe_id": f"0x{scribe_id:08X}",
        "scribe_name": _book_text(header[64 + AC_BOOK_TITLE_MAX:64 + AC_BOOK_TITLE_MAX + AC_BOOK_AUTHOR_MAX]),
        "max_pages": max_pages, "max_chars_per_page": max_chars, "source_page_count": source_page_count,
        "page_count": raw_page_count, "current_page": current_page, "pages": pages,
        "last_request_seq": last_request_seq, "last_result": BOOK_RESULTS.get(last_result, last_result),
        "last_refusal": BOOK_REFUSALS.get(last_refusal, last_refusal),
    }


class _WorldReaders:
    def snapshot(self, cap=MAX_OBJECTS):
        """Return (header, objects) copied from the active frame under the
        seqlock (retry if the writer flips/updates mid-read). objects is a list
        of dicts, up to `cap`."""
        mm = self._open()
        blob, n = None, 0
        for _ in range(16):
            active = struct.unpack_from("<I", mm, 8)[0] & 1
            base = CONTROL + active * FRAME
            seq0 = struct.unpack_from("<I", mm, base)[0]
            if seq0 & 1:
                continue  # writer mid-update on this buffer
            count = struct.unpack_from("<I", mm, base + 4)[0]
            n = min(count, cap, MAX_OBJECTS)
            blob = mm[base: base + FRAME_HDR + n * OBJ]  # copy header + n objects
            seq1 = struct.unpack_from("<I", mm, base)[0]  # LIVE re-read (not from blob!)
            if seq1 == seq0:
                return self._parse(blob, n)
            # else: writer lapped us mid-copy -> retry
        hdr, objs = self._parse(blob if blob is not None else mm[CONTROL:CONTROL + FRAME_HDR], n)
        hdr["stale"] = True  # could not obtain a consistent read
        return hdr, objs

    def overrides(self, cap=MAX_OVERRIDES):
        """Return the active frame's texture overrides as a list of dicts. Read
        under the seqlock with retry. Overrides live after the objects[] array, so
        they aren't in snapshot()'s header+objects blob -- read them separately."""
        mm = self._open()
        for _ in range(16):
            active = struct.unpack_from("<I", mm, 8)[0] & 1
            base = CONTROL + active * FRAME
            seq0 = struct.unpack_from("<I", mm, base)[0]
            if seq0 & 1:
                continue
            oc = min(struct.unpack_from("<I", mm, base + 64)[0], cap, MAX_OVERRIDES)
            blob = mm[base + OVR_OFF: base + OVR_OFF + oc * OVR]
            if struct.unpack_from("<I", mm, base)[0] == seq0:
                out = []
                for i in range(oc):
                    obj, old, new = struct.unpack_from("<3I", blob, i * OVR)
                    out.append({"object_id": obj, "object_hex": f"0x{obj:08X}",
                                "old_tex": f"0x{old:08X}", "new_tex": f"0x{new:08X}"})
                return out
        return []

    def part_swaps(self, cap=MAX_PART_SWAPS):
        """Return the active frame's part swaps (applied ObjDesc AnimPartChanges:
        armor/clothing/chargen mesh swaps) as a list of dicts. Read under the
        seqlock with retry, like overrides()."""
        mm = self._open()
        for _ in range(16):
            active = struct.unpack_from("<I", mm, 8)[0] & 1
            base = CONTROL + active * FRAME
            seq0 = struct.unpack_from("<I", mm, base)[0]
            if seq0 & 1:
                continue
            sc = min(struct.unpack_from("<I", mm, base + 68)[0], cap, MAX_PART_SWAPS)
            blob = mm[base + SWAP_OFF: base + SWAP_OFF + sc * SWAP]
            if struct.unpack_from("<I", mm, base)[0] == seq0:
                out = []
                for i in range(sc):
                    obj, part, did, source_item, source_material, source_flags = (
                        struct.unpack_from("<6I", blob, i * SWAP)
                    )
                    out.append({"object_id": obj, "object_hex": f"0x{obj:08X}",
                                "part_index": part, "gfx_did": f"0x{did:08X}",
                                "source_item_id": source_item,
                                "source_item_hex": f"0x{source_item:08X}",
                                "source_material_type": source_material,
                                "source_flags": source_flags,
                                "source_item_valid": bool(source_flags & 1),
                                "source_material_valid": bool(source_flags & 2)})
                return out
        return []

    def palette_shifts(self, cap=MAX_PAL_SHIFTS):
        """Return the active frame's palette shifts (applied ObjDesc SubPalettes:
        skin/hair/dye recolors) as a list of dicts, each carrying its composed
        palette's base DID + color count (not the full 2048-color array). Read
        under the seqlock with retry, like part_swaps()."""
        mm = self._open()
        for _ in range(16):
            active = struct.unpack_from("<I", mm, 8)[0] & 1
            base = CONTROL + active * FRAME
            seq0 = struct.unpack_from("<I", mm, base)[0]
            if seq0 & 1:
                continue
            n = min(struct.unpack_from("<I", mm, base + 72)[0], cap, MAX_PAL_SHIFTS)
            blob = mm[base + SHIFT_OFF: base + SHIFT_OFF + n * SHIFT]
            # Palette headers (base_did + num_colors) for the referenced entries.
            pc = min(struct.unpack_from("<I", mm, base + 76)[0], MAX_PALETTES)
            palhdr = [struct.unpack_from("<2I", mm, base + PAL_OFF + p * PAL) for p in range(pc)]
            if struct.unpack_from("<I", mm, base)[0] == seq0:
                out = []
                for i in range(n):
                    obj, part, pidx = struct.unpack_from("<3I", blob, i * SHIFT)
                    bd, nc = palhdr[pidx] if pidx < len(palhdr) else (0, 0)
                    out.append({"object_id": obj, "object_hex": f"0x{obj:08X}",
                                "part_index": part, "palette_index": pidx,
                                "base_did": f"0x{bd:08X}", "num_colors": nc})
                return out
        return []

    def attachments(self, cap=ATTACHMENT_MAX_RECORDS):
        """Return the active frame's v95 child attachments (issue #1504): one dict
        per child of a world-placed parent, from the client's own CHILDLIST --
        parent/child ids, the parent PART the child rides, the wield location id
        and the child's part-relative frame (quat w,x,y,z + origin, meters). The
        frame is appended after the translucency frames and paired to the world
        buffer by frame_index under the same seqlock; a mismatch is a torn read."""
        mm = self._open()
        for _ in range(16):
            active = struct.unpack_from("<I", mm, 8)[0] & 1
            base = CONTROL + active * FRAME
            seq0 = struct.unpack_from("<I", mm, base)[0]
            if seq0 & 1:
                continue
            (frame_index,) = struct.unpack_from("<Q", mm, base + 16)
            aoff = ATTACHMENTS_OFF + active * ATTACHMENT_FRAME_SIZE
            paired, count, flags = struct.unpack_from("<QII", mm, aoff)
            n = min(count, cap, ATTACHMENT_MAX_RECORDS)
            blob = mm[aoff + 16: aoff + 16 + n * ATTACHMENT_RECORD_SIZE]
            if struct.unpack_from("<I", mm, base)[0] != seq0:
                continue
            if paired != frame_index:
                continue  # writer flipped between the world and attachment copies
            out = []
            for i in range(n):
                obj, parent, part, location, qw, qx, qy, qz, ox, oy, oz = struct.unpack_from(
                    "<4I7f", blob, i * ATTACHMENT_RECORD_SIZE)
                out.append({"object_id": obj, "object_hex": f"0x{obj:08X}",
                            "parent_id": parent, "parent_hex": f"0x{parent:08X}",
                            "parent_part": part, "location_id": location,
                            "rotation": [round(qw, 4), round(qx, 4), round(qy, 4), round(qz, 4)],
                            "origin": [round(ox, 4), round(oy, 4), round(oz, 4)]})
            return {"frame_index": frame_index, "count": count,
                    "truncated": bool(flags & 1), "records": out}
        return {"frame_index": 0, "count": 0, "truncated": False, "records": [], "stale": True}

    def nameplates(self, cap=NAMEPLATE_MAX_ENTRIES):
        """Return the active frame's v128 nameplate roster (#2340): the radar-showable
        creatures nearest the player within max_range, nearest first, with the client's
        relation. Paired to the world buffer by frame_index under the same seqlock (like
        attachments); a mismatch is a torn read and retries. relation is hostile
        (attackable), player (player bit, not attackable), npc (neither) or unknown (no
        RELATION_VALID)."""
        mm = self._open()
        for _ in range(16):
            active = struct.unpack_from("<I", mm, 8)[0] & 1
            base = CONTROL + active * FRAME
            seq0 = struct.unpack_from("<I", mm, base)[0]
            if seq0 & 1:
                continue
            (frame_index,) = struct.unpack_from("<Q", mm, base + 16)
            noff = NAMEPLATES_OFF + active * NAMEPLATE_FRAME_SIZE
            paired, count, flags, candidates, max_range, _r0, _r1 = (
                NAMEPLATE_FRAME_HEADER_STRUCT.unpack_from(mm, noff))
            n = min(count, cap, NAMEPLATE_MAX_ENTRIES)
            blob = mm[noff + NAMEPLATE_FRAME_HEADER_SIZE:
                      noff + NAMEPLATE_FRAME_HEADER_SIZE + n * NAMEPLATE_ENTRY_SIZE]
            if struct.unpack_from("<I", mm, base)[0] != seq0:
                continue
            if paired != frame_index:
                continue  # writer flipped between the world and nameplate copies
            return {"frame_index": frame_index, "valid": bool(flags & AC_NAMEPLATE_FRAME_VALID),
                    "truncated": bool(flags & AC_NAMEPLATE_FRAME_TRUNCATED),
                    "count": count, "candidate_count": candidates,
                    "max_range": round(max_range, 3),
                    "entries": [_decode_nameplate_entry(blob, i * NAMEPLATE_ENTRY_SIZE)
                                for i in range(n)]}
        return {"frame_index": 0, "valid": False, "count": 0, "entries": [], "stale": True}

    def script_types(self, cap=32):
        """Return the newest (up to cap) v134 play-script-type events (#2345 S2), oldest first: the
        object, the PScriptType, the speed (a landed spell's level) and the client's GetTickCount.
        The ring is store-then-bump; seq is re-read after the copy and any slot the writer may have
        overwritten meanwhile is dropped, never returned torn."""
        mm = self._open()
        seq = struct.unpack_from("<I", mm, SCRIPT_TYPE_EVENTS_OFF)[0]
        count = min(seq, max(0, min(cap, MAX_SCRIPT_TYPE_EVENTS)))
        first = seq - count
        rows = []
        for ordinal in range(first, seq):
            slot = SCRIPT_TYPE_EVENTS_OFF + 16 + (ordinal % MAX_SCRIPT_TYPE_EVENTS) * SCRIPT_TYPE_EVENT_SIZE
            oid, script_type, speed, client_ms = SCRIPT_TYPE_EVENT_STRUCT.unpack_from(mm, slot)
            rows.append({"ordinal": ordinal, "object_id": f"0x{oid:08X}", "script_type": script_type,
                         "speed": round(speed, 3), "client_ms": client_ms})
        after = struct.unpack_from("<I", mm, SCRIPT_TYPE_EVENTS_OFF)[0]
        # A slot is safe while the writer has not come round to it again (after - ordinal < MAX).
        rows = [row for row in rows if (after - row["ordinal"]) & 0xFFFFFFFF < MAX_SCRIPT_TYPE_EVENTS]
        return {"seq": after, "events": rows}

    def radar(self, cap=MAX_RADAR_CONTACTS):
        """Return the active frame's retail radar semantic contacts. The header
        and bounded contact array are copied under the parent frame seqlock."""
        mm = self._open()
        for _ in range(16):
            active = struct.unpack_from("<I", mm, 8)[0] & 1
            base = CONTROL + active * FRAME
            seq0 = struct.unpack_from("<I", mm, base)[0]
            if seq0 & 1:
                continue
            roff = base + RADAR_OFF
            flags, player, count, source = struct.unpack_from("<4I", mm, roff)
            range_m, heading = struct.unpack_from("<2f", mm, roff + 16)
            east_west, north_south = struct.unpack_from("<2f", mm, roff + 24)
            n = min(count, cap, MAX_RADAR_CONTACTS)
            blob = mm[roff + 32: roff + 32 + n * RADAR_CONTACT]
            if struct.unpack_from("<I", mm, base)[0] != seq0:
                continue
            contacts = []
            for i in range(n):
                off = i * RADAR_CONTACT
                oid, shape, behavior, cflags = struct.unpack_from("<4I", blob, off)
                x, y, z = struct.unpack_from("<3f", blob, off + 16)
                rgba = struct.unpack_from("<4f", blob, off + 28)
                raw = blob[off + 44: off + 44 + RADAR_NAME_MAX]
                name = raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")
                contacts.append({
                    "object_id": f"0x{oid:08X}", "object_int": oid,
                    "shape": shape, "radar_behavior": behavior,
                    "flags": cflags, "selected": bool(cflags & 1),
                    "relative": [round(x, 4), round(y, 4), round(z, 4)],
                    "color_rgba": [round(v, 4) for v in rgba], "name": name,
                })
            return {
                "flags": flags, "valid": bool(flags & 1),
                "truncated": bool(flags & 2),
                "player_object_id": f"0x{player:08X}",
                "contact_count": count, "source_count": source,
                "range": round(range_m, 4),
                "heading_degrees": round(heading, 4),
                "coordinates_enabled": bool(flags & 8),
                "coordinates_valid": bool(flags & 4),
                "coordinate_east_west": round(east_west, 4),
                "coordinate_north_south": round(north_south, 4),
                "returned": len(contacts), "contacts": contacts,
            }
        return {"error": "could not obtain a consistent radar frame"}

    def weather(self):
        """Return the active frame's v40 client-authored weather snapshot."""
        mm = self._open()
        for _ in range(16):
            active = struct.unpack_from("<I", mm, 8)[0] & 1
            base = CONTROL + active * FRAME
            seq0 = struct.unpack_from("<I", mm, base)[0]
            if seq0 & 1:
                continue
            values = struct.unpack_from("<4I6f2I", mm, base + WEATHER_OFF)
            if struct.unpack_from("<I", mm, base)[0] != seq0:
                continue
            flags, profile, kind, epoch = values[:4]
            return {
                "flags": flags,
                "valid": bool(flags & 1),
                "enabled": bool(flags & 2),
                "storm_capable": bool(flags & 4),
                "day_group_index": profile,
                "kind": ("clear", "cloudy", "rain")[kind] if kind < 3 else "unknown",
                "kind_id": kind,
                "weather_epoch": epoch,
                "rain_intensity": round(values[4], 4),
                "cloud_coverage": round(values[5], 4),
                "wind": [round(values[6], 4), round(values[7], 4)],
                "fog_near": round(values[8], 4),
                "fog_far": round(values[9], 4),
                "fog_color": f"0x{values[10]:08X}",
            }
        return {"error": "could not obtain a consistent weather frame"}

    def audio(self, events_limit=16):
        """ADR 0025 P2 (v61) audio: the sound-event ring (epoch-guarded), the
        bridge-written AcAudioControl (write_seq seqlock), and the AcAudioRequest.
        Read-only diagnostic view for the P2 handshake driver."""
        mm = self._open()
        events_limit = max(0, min(int(events_limit), MAX_SOUND_EVENTS))
        # --- sound-event ring: acquire epoch (nonzero), read, re-read epoch (protocol reload rule).
        ring = {"error": "sound ring not stable"}
        for _ in range(16):
            epoch0 = struct.unpack_from("<I", mm, SOUND_EVENTS_OFF)[0]
            if epoch0 == 0:
                continue  # reset in progress
            seq, dropped, backstop, nested = struct.unpack_from(
                "<4I", mm, SOUND_EVENTS_OFF + 4)
            n = min(seq, events_limit)
            events = []
            for i in range(n):
                idx = (seq - n + i) % MAX_SOUND_EVENTS
                off = SOUND_EVENTS_OFF + 24 + idx * SOUND_EVENT_SIZE
                (frame,) = struct.unpack_from("<Q", mm, off)
                obj, sid, stype = struct.unpack_from("<3I", mm, off + 8)
                vol, pri, rpri = struct.unpack_from("<3f", mm, off + 20)
                (rslot,) = struct.unpack_from("<I", mm, off + 32)
                cpan, cgain = struct.unpack_from("<2i", mm, off + 36)
                flags, corr = struct.unpack_from("<2I", mm, off + 44)
                events.append({
                    "frame_index": frame, "object_id": f"0x{obj:08X}",
                    "sound_id": f"0x{sid:08X}", "sound_type": stype,
                    "volume": round(vol, 4), "priority": round(pri, 4),
                    "ring_priority": round(rpri, 4), "ring_slot": rslot,
                    "client_pan": cpan, "client_gain": cgain,
                    "flags": flags, "correlation": corr,
                })
            if struct.unpack_from("<I", mm, SOUND_EVENTS_OFF)[0] == epoch0:
                ring = {"epoch": epoch0, "seq": seq, "dropped": dropped,
                        "backstop_count": backstop, "nested_count": nested,
                        "events": events}
                break
        # --- AcAudioControl: write_seq seqlock (bridge sole writer).
        control = {"error": "audio control not stable"}
        for _ in range(16):
            s0 = struct.unpack_from("<I", mm, AUDIO_CONTROL_OFF)[0]
            if s0 & 1:
                continue
            epoch, gen, agen, amode, flags, fault, cutover = struct.unpack_from(
                "<7I", mm, AUDIO_CONTROL_OFF + 4)  # v62: +suppress_cutover_seq (offset +28)
            if struct.unpack_from("<I", mm, AUDIO_CONTROL_OFF)[0] != s0:
                continue
            control = {
                "write_seq": s0, "epoch": epoch, "generation": gen,
                "acked_mode_gen": agen, "acked_mode": amode,
                "acked_mode_name": _audio_mode_name(amode),
                "flags": flags, "flag_bits": _decode_audio_control_flags(flags),
                "fault_code": fault,
                "fault_name": _AUDIO_FAULT_NAMES.get(fault, f"unknown({fault})"),
                "suppress_cutover_seq": cutover,  # v62: arm-time ring-seq boundary, 0 when no REPLAY armed
                "replay_ready": (flags & AC_AUDIO_READY_REPLAY) == AC_AUDIO_READY_REPLAY,
            }
            break
        # --- AcAudioRequest (UE-written): read directly (diagnostic).
        rseq, mode_gen, desired = struct.unpack_from("<3I", mm, AUDIO_REQUEST_OFF)
        request = {"write_seq": rseq, "mode_gen": mode_gen,
                   "desired_mode": desired, "desired_mode_name": _audio_mode_name(desired)}
        return {"sound_events": ring, "control": control, "request": request}

    # ---- appended semantic channels (absolute offsets, not double-buffered) ----
    # Each channel is a single struct the bridge updates in place with its own seq
    # counter; unlike the frame region there is no active-buffer flip, so we read at
    # the fixed offset. These are low-rate diagnostic channels -- we read directly
    # (matching shmem_read.py) rather than seqlock-retrying; a torn read is rare and
    # harmless for introspection.
    def vitals(self):
        mm = self._open()
        seq, flags, player, _res = struct.unpack_from("<4I", mm, VITALS_OFF)
        hc, hm, sc, sm, mc, mmax = struct.unpack_from("<6I", mm, VITALS_OFF + 16)
        return {"seq": seq, "flags": flags, "valid": bool(flags & 1),
                "player_object_id": f"0x{player:08X}",
                "health": {"current": hc, "max": hm},
                "stamina": {"current": sc, "max": sm},
                "mana": {"current": mc, "max": mmax}}

    def selection(self):
        mm = self._open()
        # The selection and its v186 mana share one seqlock: copy both between two equal, even
        # reads of seq, so the mana never comes from a different publish than the selection.
        for _ in range(16):
            seq, flags, iid = struct.unpack_from("<3I", mm, SELECTION_OFF)
            (health,) = struct.unpack_from("<f", mm, SELECTION_OFF + 12)
            raw = bytes(mm[SELECTION_OFF + 16: SELECTION_OFF + 16 + SELECTION_NAME_MAX])
            mana_flags, mana_iid, mana = struct.unpack_from("<2If", mm, SELECTION_MANA_OFF)
            if not seq & 1 and struct.unpack_from("<I", mm, SELECTION_OFF)[0] == seq:
                break
        else:
            return {"seq": seq, "flags": 0, "valid": False}  # no stable copy: unknown, not a mixed one
        name = raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")
        mana_valid = bool(mana_flags & AC_SEL_MANA_VALID) and mana_iid == iid != 0
        return {"seq": seq, "flags": flags, "valid": bool(flags & 1),
                "has_target": bool(flags & 2), "health_valid": bool(flags & 4),
                "selected_id": f"0x{iid:08X}", "selected_int": iid,
                "target_health": round(health, 4), "name": name,
                "item_mana_valid": mana_valid,
                "item_mana": round(mana, 4) if mana_valid else None}

    def selection_indicator(self):
        mm = self._open()
        for _ in range(16):
            (seq, flags, iid, r, g, b, a, cx, cy, cz, radius,
             _reserved) = SELECTION_INDICATOR_STRUCT.unpack_from(mm, SELECTION_INDICATOR_OFF)
            if not seq & 1 and struct.unpack_from("<I", mm, SELECTION_INDICATOR_OFF)[0] == seq:
                break
        else:
            return {"seq": seq, "valid": False}  # no stable copy: unknown, not a mixed snapshot
        return {"seq": seq, "valid": bool(flags & AC_SELECTION_INDICATOR_VALID),
                "display_on": bool(flags & AC_SELECTION_INDICATOR_DISPLAY_ON),
                "has_target": bool(flags & AC_SELECTION_INDICATOR_HAS_TARGET),
                "target_id": f"0x{iid:08X}",
                "color_rgba": [round(v, 4) for v in (r, g, b, a)],
                "sphere_center": [round(v, 4) for v in (cx, cy, cz)],
                "sphere_radius": round(radius, 4)}

    def background_appraisal(self):
        """The v98 background-appraisal channel (ADR 0046 P3-14b): the UE-written request and
        the bridge's seqlocked ack. The ack is omitted (unknown) when no stable copy arrives."""
        mm = self._open()
        iid, seq, _r0, _r1 = APPRAISAL_REQUEST_STRUCT.unpack_from(mm, APPRAISAL_REQUEST_OFF)
        out = {"request_seq": seq, "request_iid": f"0x{iid:08X}"}
        for _ in range(16):
            (aseq, epoch, request_seq, ack_iid, result,
             _a0, _a1, _a2) = APPRAISAL_ACK_STRUCT.unpack_from(mm, APPRAISAL_ACK_OFF)
            if not aseq & 1 and struct.unpack_from("<I", mm, APPRAISAL_ACK_OFF)[0] == aseq:
                break
        else:
            return out
        out["ack"] = {"seq": aseq, "bridge_epoch": epoch, "request_seq": request_seq,
                      "iid": f"0x{ack_iid:08X}",
                      "result": APPRAISAL_ACK_RESULTS.get(result, f"unknown({result})")}
        return out

    def ui_events(self, cap=20):
        mm = self._open()
        (seq,) = struct.unpack_from("<I", mm, UI_EVENTS_OFF)
        count = min(seq, cap, MAX_UI_EVENTS)
        first = (seq - count) & 0xFFFFFFFF  # ring: show the last `count` records
        out = []
        for i in range(count):
            cursor = (first + i) & 0xFFFFFFFF
            off = UI_EVENTS_OFF + 16 + (cursor % MAX_UI_EVENTS) * UI_EVENT_SIZE
            etype, eflags = struct.unpack_from("<2I", mm, off)
            if etype == 1:  # AC_UI_EVENT_COMBAT
                oid, dtype, amount = struct.unpack_from("<3I", mm, off + 8)
                (frac,) = struct.unpack_from("<f", mm, off + 20)
                (part, conditions) = struct.unpack_from("<iI", mm, off + 24)
                nm = bytes(mm[off + 32: off + 32 + UI_NAME_MAX]).split(b"\0", 1)[0]
                combat_text = bytes(
                    mm[off + 72: off + 72 + UI_COMBAT_TEXT_MAX]
                ).split(b"\0", 1)[0]
                record = {"seq": cursor, "type": "combat_text" if (eflags & 8) else "combat",
                          "flags": eflags,
                          "direction": "you->them" if (eflags & 1) else "them->you"}
                if eflags & 8:
                    record["text"] = combat_text.decode("utf-8", errors="replace")
                    # v129 (#2409): the killer's line names the creature a spell's projectile struck.
                    if oid:
                        record["other_id"] = f"0x{oid:08X}"
                else:
                    record.update({"other_id": f"0x{oid:08X}",
                                   "damage_type": f"0x{dtype:X}",
                                   "amount": amount if amount < 0x80000000 else amount - (1 << 32),
                                   "target_health_frac": round(frac, 4), "part": part,
                                   # v110 AcUiCombatConditions: 1 crit protection, 2 recklessness,
                                   # 4 sneak attack, 8 overpower
                                   "attack_conditions": conditions,
                                   "name": nm.decode("utf-8", errors="replace")})
                    # v126 (#2376): a magic drain says which vital it came out of.
                    record["vital"] = ("stamina" if eflags & 0x10 else
                                       "mana" if eflags & 0x20 else "health")
                out.append(record)
            elif etype == 2:  # AC_UI_EVENT_APPRAISAL
                values = struct.unpack_from("<3I4i2I2i4f6I", mm, off + 8)
                (aiid, aflags, item_type, value, encumbrance, workmanship,
                 armor_level, damage_type, weapon_skill, weapon_damage,
                 weapon_time, damage_variance, damage_mod, weapon_offense,
                 weapon_defense, creature_health, creature_health_max,
                 creature_stamina, creature_stamina_max, creature_mana,
                 creature_mana_max) = values
                attributes = struct.unpack_from("<6I", mm, off + 192)
                (creature_level,) = struct.unpack_from("<i", mm, off + 216)
                # v156 (#3804): the examine panel's words.
                examine_count, examine_bytes = struct.unpack_from("<2I", mm, off + 220)
                examine_blob = bytes(mm[off + 228: off + 228 + min(examine_bytes, UI_EXAMINE_TEXT_MAX)])
                armor_mods = struct.unpack_from("<8f", mm, off + 92)
                name = bytes(
                    mm[off + 124: off + 124 + UI_APPRAISAL_NAME_MAX]
                ).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                out.append({
                    "seq": cursor,
                    "type": "appraisal",
                    "flags": eflags,
                    "target_id": f"0x{aiid:08X}",
                    "appraisal_flags": aflags,
                    "success": bool(aflags & AC_APPRAISAL_SUCCESS),
                    "has_name": bool(aflags & AC_APPRAISAL_HAS_NAME),
                    "has_item_type": bool(aflags & AC_APPRAISAL_HAS_ITEM_TYPE),
                    "has_value": bool(aflags & AC_APPRAISAL_HAS_VALUE),
                    "has_encumbrance": bool(aflags & AC_APPRAISAL_HAS_ENCUMBRANCE),
                    "has_workmanship": bool(aflags & AC_APPRAISAL_HAS_WORKMANSHIP),
                    "has_armor_level": bool(aflags & AC_APPRAISAL_HAS_ARMOR_LEVEL),
                    "has_armor": bool(aflags & AC_APPRAISAL_HAS_ARMOR),
                    "has_weapon": bool(aflags & AC_APPRAISAL_HAS_WEAPON),
                    "has_creature": bool(aflags & AC_APPRAISAL_HAS_CREATURE),
                    "has_creature_attributes": bool(aflags & AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES),
                    "has_level": bool(aflags & AC_APPRAISAL_HAS_LEVEL),
                    "has_examine_text": bool(aflags & AC_APPRAISAL_HAS_EXAMINE_TEXT),
                    "examine_truncated": bool(aflags & AC_APPRAISAL_EXAMINE_TRUNCATED),
                    "has_weapon_defense": bool(
                        aflags & AC_APPRAISAL_HAS_WEAPON_DEFENSE
                    ),
                    "item_type": f"0x{item_type:08X}",
                    "value": value,
                    "encumbrance": encumbrance,
                    "workmanship": workmanship,
                    "armor_level": armor_level,
                    "damage_type": f"0x{damage_type:08X}",
                    "weapon_skill": f"0x{weapon_skill:08X}",
                    "weapon_damage": weapon_damage,
                    "weapon_time": weapon_time,
                    "damage_variance": round(damage_variance, 6),
                    "damage_mod": round(damage_mod, 6),
                    "weapon_offense": round(weapon_offense, 6),
                    "weapon_defense": round(weapon_defense, 6),
                    "creature_health": creature_health,
                    "creature_health_max": creature_health_max,
                    "creature_stamina": creature_stamina,
                    "creature_stamina_max": creature_stamina_max,
                    "creature_mana": creature_mana,
                    "creature_mana_max": creature_mana_max,
                    "creature_strength": attributes[0],
                    "creature_endurance": attributes[1],
                    "creature_coordination": attributes[2],
                    "creature_quickness": attributes[3],
                    "creature_focus": attributes[4],
                    "creature_self": attributes[5],
                    "creature_level": creature_level,
                    "examine": (decode_examine_text(examine_blob, examine_count)
                                if aflags & AC_APPRAISAL_HAS_EXAMINE_TEXT else []),
                    "armor_mods": [round(mod, 6) for mod in armor_mods],
                    "name": name,
                })
            elif etype == 3:  # AC_UI_EVENT_CHAT
                sender, target, chat_type, secret_flags = struct.unpack_from("<4I", mm, off + 8)
                name = bytes(mm[off + 24:off + 64]).split(b"\0", 1)[0].decode(
                    "utf-8", errors="replace")
                text = bytes(mm[off + 64:off + 64 + UI_CHAT_TEXT_MAX]).split(b"\0", 1)[0].decode(
                    "utf-8", errors="replace")
                out.append({
                    "seq": cursor,
                    "type": "chat",
                    "flags": eflags,
                    "direct": bool(eflags & 1),
                    "secret": bool(eflags & 2),
                    "sender_id": f"0x{sender:08X}",
                    "target_id": f"0x{target:08X}",
                    "chat_type": chat_type,
                    "secret_flags": secret_flags,
                    "sender_name": name,
                    "text": text,
                })
            elif etype == 4:  # AC_UI_EVENT_SYSTEM_TEXT (v105): the game's own line, display only
                chat_type = struct.unpack_from("<I", mm, off + 8)[0]
                raw_text = bytes(mm[off + 16:off + 16 + UI_SYSTEM_TEXT_MAX]).split(b"\0", 1)[0]
                text = raw_text.decode("utf-8", errors="replace")
                event = {
                    "seq": cursor,
                    "type": "system_text",
                    "flags": eflags,
                    "screen": bool(eflags & 1),
                    "chat_type": chat_type,
                    "text": text,
                }
                if eflags & 2:  # AC_UI_SYSTEM_TEXT_SPEAKER (v118): the room line's speaker link
                    iid, span_off, span_len = struct.unpack_from(
                        "<IHH", mm, off + UI_SYSTEM_TEXT_SPEAKER_OFF)
                    name_off = off + UI_SYSTEM_TEXT_SPEAKER_NAME_OFF
                    name = bytes(mm[name_off:name_off + UI_CHAT_NAME_MAX]).split(b"\0", 1)[0].decode(
                        "utf-8", errors="replace")
                    event["speaker"] = {
                        "iid": f"0x{iid:08X}",
                        "name": name,
                        "offset": span_off,
                        "length": span_len,
                        "shown": raw_text[span_off:span_off + span_len].decode("utf-8", errors="replace"),
                    }
                out.append(event)
            elif etype == 5:  # AC_UI_EVENT_VITAL_CHANGE (v126): a heal or tick ACE sends only as text
                vital, amount = struct.unpack_from("<Ii", mm, off + 8)
                name = bytes(mm[off + 16:off + 16 + UI_NAME_MAX]).split(b"\0", 1)[0].decode(
                    "utf-8", errors="replace")
                out.append({
                    "seq": cursor,
                    "type": "vital_change",
                    "flags": eflags,
                    "direction": "you->them" if (eflags & 1) else "them->you",
                    "restore": bool(eflags & 2),
                    "periodic": bool(eflags & 4),
                    "critical": bool(eflags & 8),
                    "vital": VITAL_NAMES.get(vital, f"unknown({vital})"),
                    "amount": amount,
                    "name": name,
                })
            else:
                out.append({"seq": cursor, "type": f"unknown({etype})", "flags": eflags})
        return {"seq": seq, "returned": count, "events": out}

    def action_bar(self, cap=ACTION_BAR_MAX_SPELLS):
        """Return the v35 client-authored mutually exclusive action bar under
        its independent seqlock. `cap` limits returned spells, never validation."""
        mm = self._open()
        for _ in range(16):
            header = struct.unpack_from("<8I", mm, ACTION_BAR_OFF)
            (seq0, flags, combat_mode, presentation, active_tab, tab_count,
             spell_count, source_count) = header
            if seq0 & 1:
                continue
            if tab_count > ACTION_BAR_TAB_COUNT or spell_count > ACTION_BAR_MAX_SPELLS:
                return {"error": "action-bar count exceeds protocol capacity"}
            combat_values = struct.unpack_from("<4I4f", mm, ACTION_BAR_OFF + 32)
            (combat_flags, attack_height, power_bar_mode, combat_reserved,
             desired_power, charge_power, requested_power, queued_power) = combat_values
            tabs_blob = bytes(
                mm[ACTION_BAR_OFF + 64:
                   ACTION_BAR_OFF + 64 + tab_count * ACTION_BAR_TAB_SIZE]
            )
            spells_base = ACTION_BAR_OFF + 64 + ACTION_BAR_TAB_COUNT * ACTION_BAR_TAB_SIZE
            spells_blob = bytes(
                mm[spells_base:spells_base + spell_count * ACTION_BAR_SPELL_SIZE]
            )
            if struct.unpack_from("<I", mm, ACTION_BAR_OFF)[0] != seq0:
                continue
            tabs = []
            for index in range(tab_count):
                first, copied, source, selected = struct.unpack_from(
                    "<4I", tabs_blob, index * ACTION_BAR_TAB_SIZE)
                tabs.append({
                    "index": index, "first_spell": first, "copied_count": copied,
                    "source_count": source, "selected_spell": f"0x{selected:08X}",
                    "selected_spell_int": selected,
                })
            spells = [_decode_action_bar_spell(spells_blob, index * ACTION_BAR_SPELL_SIZE, index)
                      for index in range(min(spell_count, max(0, cap)))]
            return {
                "seq": seq0, "flags": flags, "valid": bool(flags & 1),
                "truncated": bool(flags & 2), "spells_valid": bool(flags & 4),
                "combat_valid": bool(flags & 8),
                "combat_mode": combat_mode, "presentation": presentation,
                "combat": {
                    "flags": combat_flags,
                    "building": bool(combat_flags & (1 << 0)),
                    "attack_in_progress": bool(combat_flags & (1 << 1)),
                    "server_pending": bool(combat_flags & (1 << 2)),
                    "request_held": bool(combat_flags & (1 << 3)),
                    "repeating": bool(combat_flags & (1 << 4)),
                    "automatic": bool(combat_flags & (1 << 5)),
                    "queued": bool(combat_flags & (1 << 6)),
                    "auto_repeat_option": bool(combat_flags & (1 << 7)),
                    "use_charge_option": bool(combat_flags & (1 << 8)),
                    "attack_height": attack_height,
                    "power_bar_mode": power_bar_mode,
                    "reserved": combat_reserved,
                    "desired_power": round(desired_power, 4),
                    "charge_power": round(charge_power, 4),
                    "requested_power": round(requested_power, 4),
                    "queued_power": round(queued_power, 4),
                },
                "active_tab": active_tab, "tab_count": tab_count,
                "spell_count": spell_count, "source_spell_count": source_count,
                "returned": len(spells), "tabs": tabs, "spells": spells,
            }
        return {"error": "could not obtain a consistent action-bar snapshot"}

    def spell_endowment(self):
        """Return the v146 spell-bar endowment (#3209): a wielded caster's built-in spell, the tabs whose selection
        it is, and the bridge's answer to the last request."""
        mm = self._open()
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, SPELL_ENDOWMENT_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            blob = bytes(mm[SPELL_ENDOWMENT_OFF:SPELL_ENDOWMENT_OFF + SPELL_ENDOWMENT_STATE_SIZE])
            if struct.unpack_from("<I", mm, SPELL_ENDOWMENT_OFF)[0] != seq0:
                continue
            (_seq, schema, flags, bridge_epoch, item_iid, selected_tabs, last_request_seq, last_result,
             last_refusal) = SPELL_ENDOWMENT_STATE_STRUCT.unpack_from(blob, 0)[:9]
            present = bool(flags & AC_SPELL_ENDOWMENT_PRESENT)
            return {
                "seq": seq0, "schema": schema, "valid": bool(flags & AC_SPELL_ENDOWMENT_VALID), "present": present,
                "bridge_epoch": bridge_epoch, "item_iid": f"0x{item_iid:08X}",
                "selected_tabs": [tab for tab in range(ACTION_BAR_TAB_COUNT) if selected_tabs & (1 << tab)],
                "spell": _decode_action_bar_spell(blob, 48, 0) if present else None,
                "last_request_seq": last_request_seq,
                "last_result": SPELL_ENDOWMENT_RESULTS.get(last_result, last_result),
                "last_refusal": SPELL_ENDOWMENT_REFUSALS.get(last_refusal, last_refusal),
            }
        return {"error": "could not obtain a consistent spell-endowment snapshot"}

    def player_move_to(self):
        """Return the v151 player move-to (#3449): the move-to in flight and how the last one ended. The bridge
        cancels one that makes no progress for 3 s, which ends it as "blocked"."""
        mm = self._open()
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, PLAYER_MOVE_TO_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            blob = bytes(mm[PLAYER_MOVE_TO_OFF:PLAYER_MOVE_TO_OFF + PLAYER_MOVE_TO_SIZE])
            values = PLAYER_MOVE_TO_STRUCT.unpack_from(blob)
            if struct.unpack_from("<I", mm, PLAYER_MOVE_TO_OFF)[0] != seq0:
                continue
            (_seq, schema, flags, bridge_epoch, movement_type, object_id, stalled_ms, fail_progress_count,
             end_generation, end_reason, end_object_id, end_movement_type, still_ms) = values[:13]
            if schema != AC_PLAYER_MOVE_TO_SCHEMA:
                return {"error": "unsupported player move-to contract"}
            return {
                "seq": seq0, "valid": bool(flags & AC_PLAYER_MOVE_TO_VALID),
                "active": bool(flags & AC_PLAYER_MOVE_TO_ACTIVE), "bridge_epoch": bridge_epoch,
                "movement_type": movement_type, "object_id": f"0x{object_id:08X}", "stalled_ms": stalled_ms,
                "still_ms": still_ms, "fail_progress_count": fail_progress_count, "end_generation": end_generation,
                "end_reason": PLAYER_MOVE_TO_ENDS.get(end_reason, end_reason),
                "end_object_id": f"0x{end_object_id:08X}", "end_movement_type": end_movement_type,
            }
        return {"error": "could not obtain a consistent player move-to snapshot"}

    def book(self, all_text=False):
        """Return the v159 book being read (#3987): retail's book window's book, its title, flags and pages, and
        the bridge's answer to the last request. Each page carries its author, flags and text length; the text is
        returned for the page retail's window shows, or for every page with all_text."""
        mm = self._open()
        for _ in range(16):
            seq0 = struct.unpack_from("<I", mm, BOOK_OFF)[0]
            if not seq0 or seq0 & 1:
                continue
            header = bytes(mm[BOOK_OFF:BOOK_OFF + BOOK_SESSION_HEADER_SIZE])
            page_count = min(struct.unpack_from("<I", header, 36)[0], AC_BOOK_MAX_PAGES)
            pages_off = BOOK_OFF + BOOK_SESSION_HEADER_SIZE
            pages_blob = bytes(mm[pages_off:pages_off + page_count * BOOK_PAGE_SIZE])
            if struct.unpack_from("<I", mm, BOOK_OFF)[0] != seq0:
                continue
            return _decode_book(seq0, header, pages_blob, page_count, all_text)
        return {"error": "could not obtain a consistent book snapshot"}

    def item_shortcuts(self):
        """Return the v52 client-authored 18-slot item shortcut snapshot."""
        mm = self._open()
        for _ in range(16):
            header = struct.unpack_from(
                "<16I", mm, ITEM_SHORTCUT_SNAPSHOT_OFF)
            seq0 = header[0]
            if not seq0 or seq0 & 1:
                continue
            if header[1] != 1 or header[2] != ITEM_SHORTCUT_SNAPSHOT_SIZE:
                return {"error": "unsupported item shortcut snapshot contract"}
            if header[9] != ITEM_SHORTCUT_SLOT_COUNT:
                return {"error": "item shortcut slot count is not the required 18"}
            if header[3] & ~ITEM_SHORTCUT_SNAPSHOT_KNOWN_FLAGS:
                return {"error": "item shortcut snapshot has unknown flags"}
            if any(header[13:16]):
                return {"error": "item shortcut snapshot reserved words are nonzero"}
            slots_blob = bytes(
                mm[
                    ITEM_SHORTCUT_SNAPSHOT_OFF + 64:
                    ITEM_SHORTCUT_SNAPSHOT_OFF + ITEM_SHORTCUT_SNAPSHOT_SIZE
                ])
            if struct.unpack_from(
                    "<I", mm, ITEM_SHORTCUT_SNAPSHOT_OFF)[0] != seq0:
                continue
            slots = []
            kinds = ("empty", "inventory", "item", "unsupported_spell")
            for index in range(header[9]):
                values = struct.unpack_from(
                    "<6I2f", slots_blob,
                    index * ITEM_SHORTCUT_SLOT_SIZE)
                if values[0] != index:
                    return {"error": "item shortcut slot indices are not contiguous"}
                if values[1] >= len(kinds):
                    return {"error": "item shortcut slot has an unknown kind"}
                if values[4] & ~ITEM_SHORTCUT_KNOWN_FLAGS:
                    return {"error": "item shortcut slot has unknown flags"}
                kind = kinds[values[1]]
                slots.append({
                    "index": values[0],
                    "kind": kind,
                    "kind_id": values[1],
                    "object_iid": f"0x{values[2]:08X}",
                    "object_iid_int": values[2],
                    "spell_id": f"0x{values[3]:08X}",
                    "spell_id_int": values[3],
                    "flags": values[4],
                    "occupied": bool(values[4] & 1),
                    "client_ghosted": bool(values[4] & 2),
                    "available": bool(values[4] & 4),
                    "cooldown_active": bool(values[4] & 8),
                    "cooldown_id": values[5],
                    "cooldown_duration": round(values[6], 4),
                    "cooldown_remaining": round(values[7], 4),
                })
            if sum(1 for slot in slots if slot["occupied"]) != header[10]:
                return {"error": "item shortcut occupied count is inconsistent"}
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
                "slot_count": header[9],
                "occupied_count": header[10],
                "observed_frame": header[11] | header[12] << 32,
                "slots": slots,
                # v135 (#2679): the running item cooldown groups every item tile reads.
                "item_cooldowns": self.item_cooldowns(),
            }
        return {"error": "could not obtain a consistent item shortcut snapshot"}

    def item_cooldowns(self):
        """Return the v135 active item cooldowns: each running group with its length and time left."""
        mm = self._open()
        for _ in range(16):
            seq0, flags, player, count = struct.unpack_from("<4I", mm, ITEM_COOLDOWNS_OFF)
            if seq0 & 1:
                continue
            blob = bytes(mm[ITEM_COOLDOWNS_OFF + 16:ITEM_COOLDOWNS_OFF + ITEM_COOLDOWNS_SIZE])
            if struct.unpack_from("<I", mm, ITEM_COOLDOWNS_OFF)[0] != seq0:
                continue
            if count > ITEM_COOLDOWN_MAX:
                return {"error": "item cooldown count exceeds the channel"}
            cooldowns = []
            for index in range(count):
                cooldown_id, duration, remaining, _reserved = ITEM_COOLDOWN_STRUCT.unpack_from(
                    blob, index * ITEM_COOLDOWN_SIZE)
                cooldowns.append({"cooldown_id": cooldown_id, "duration": round(duration, 4),
                                  "remaining": round(remaining, 4)})
            return {"seq": seq0, "valid": bool(flags & AC_ITEM_COOLDOWNS_VALID),
                    "truncated": bool(flags & AC_ITEM_COOLDOWNS_TRUNCATED),
                    "player_iid": f"0x{player:08X}", "cooldowns": cooldowns}
        return {"error": "could not obtain a consistent item cooldown snapshot"}

    def inventory(self, cap=50):
        mm = self._open()
        seq, count, player, flags = struct.unpack_from("<4I", mm, INVENTORY_OFF)
        n = min(count, cap, MAX_INVENTORY)
        items = []
        for i in range(n):
            off = INVENTORY_OFF + 16 + i * INV_ITEM_SIZE
            iid, loc, itype, container = struct.unpack_from("<4I", mm, off)
            items.append({"iid": f"0x{iid:08X}", "wield_loc": f"0x{loc:08X}",
                          "item_type": f"0x{itype:08X}", "container": f"0x{container:08X}"})
        return {"seq": seq, "flags": flags, "valid": bool(flags & 1),
                "truncated": bool(flags & 2), "player_object_id": f"0x{player:08X}",
                "item_count": count, "returned": n, "items": items}

    def legacy_view(self):
        """Read the ADR 0022 v55 control/descriptor under both seqlocks."""
        mm = self._open()
        control = None
        for _ in range(8):
            seq0 = struct.unpack_from("<I", mm, LEGACY_VIEW_OFF)[0]
            if seq0 & 1:
                continue
            values = struct.unpack_from("<4I", mm, LEGACY_VIEW_OFF)
            if struct.unpack_from("<I", mm, LEGACY_VIEW_OFF)[0] == seq0:
                control = values
                break
        descriptor = None
        descriptor_off = LEGACY_VIEW_OFF + LEGACY_VIEW_CONTROL_SIZE
        for _ in range(8):
            seq0 = struct.unpack_from("<I", mm, descriptor_off)[0]
            if seq0 & 1:
                continue
            values = struct.unpack_from("<16I", mm, descriptor_off)
            if struct.unpack_from("<I", mm, descriptor_off)[0] == seq0:
                descriptor = values
                break
        if control is None or descriptor is None:
            return {"error": "could not obtain a consistent legacy-view channel"}
        flags = descriptor[2]
        return {
            "control_seq": control[0],
            "consumer_ready": bool(control[1] & 1),
            "requested": bool(control[1] & 2),
            "hide_client_ui": bool(control[1] & 4),  # v155: the client's frame without its own UI
            "control_flags": control[1],
            "request_seq": control[2],
            "heartbeat_ms": control[3],
            "descriptor_seq": descriptor[0],
            "frame_version": descriptor[1],
            "flags": flags,
            "producer_ready": bool(flags & 1),
            "present": bool(flags & 2),
            "prewarming": bool(flags & 4),
            "resetting": bool(flags & 8),
            "failed": bool(flags & 16),
            "client_ui_hidden": bool(flags & 32),  # v155: the bridge holds the client's UI off
            "published_request_seq": descriptor[3],
            "bridge_epoch": descriptor[4],
            "frame_sequence": descriptor[5],
            "width": descriptor[6],
            "height": descriptor[7],
            "pitch": descriptor[8],
            "format": descriptor[9],
            "color_space": descriptor[10],
            "slot_index": descriptor[11],
            "capture_tick_ms": descriptor[12],
            "failure": descriptor[13],
            "prewarm_count": descriptor[14],
            "dropped_frames": descriptor[15],
        }

