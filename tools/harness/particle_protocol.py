"""Pointer-free ctypes mirror of the v87 particle census, visuals, cells and event ABI.

These codecs only copy already-coherent bytes. The caller owns both seqlocks,
epoch/cursor handling, and pairing the frame's exclusive event cutoff with a ring.
All positions are raw AC metres and quaternion fields are w, x, y, z.
"""
from __future__ import annotations

import ctypes as ct
import math

from bridge.tools import shmem_read as layout


MAX_OBJECTS = layout.MAX_OBJECTS
MAX_PARTICLE_EMITTERS = layout.MAX_PARTICLE_EMITTERS
MAX_PARTICLE_EVENTS = layout.MAX_PARTICLE_EVENTS
PARTICLE_FRAME_OFFSET = layout.PARTICLE_FRAME_OFF
PARTICLE_EVENTS_OFFSET = layout.PARTICLE_EVENTS_OFF
PARTICLE_FRAME_SIZE = layout.PARTICLE_FRAME_SIZE
PARTICLE_EVENTS_SIZE = layout.PARTICLE_EVENTS_SIZE
MAX_PARTICLE_VISUALS = layout.MAX_PARTICLE_VISUALS
MAX_PARTICLE_SLOTS = layout.MAX_PARTICLE_SLOTS
PARTICLE_VISUAL_FRAME_OFFSET = layout.PARTICLE_VISUAL_FRAME_OFF
PARTICLE_VISUAL_FRAME_SIZE = layout.PARTICLE_VISUAL_FRAME_SIZE
MAX_PARTICLE_CELLS = layout.MAX_PARTICLE_CELLS
PARTICLE_CELL_FRAME_OFFSET = layout.PARTICLE_CELL_FRAME_OFF
PARTICLE_CELL_FRAME_SIZE = layout.PARTICLE_CELL_FRAME_SIZE

AC_PARTICLE_POSE_ROOT_VALID = 1 << 0
AC_PARTICLE_POSE_PART_VALID = 1 << 1
AC_PARTICLE_POSE_CELL_PRESENT = 1 << 2
AC_PARTICLE_POSE_LAST_KNOWN = 1 << 3
AC_PARTICLE_RENDER_POLICY_VALID = 1 << 0
AC_PARTICLE_RENDER_FORCE_HIGHEST = 1 << 1
AC_PARTICLE_EMITTER_VALID = 1 << 0
AC_PARTICLE_EMITTER_STOPPED = 1 << 1
AC_PARTICLE_EMITTER_PERSISTENT = 1 << 2
AC_PARTICLE_EMITTER_DEGRADED_OUT = 1 << 3
AC_PARTICLE_EMITTER_ELIGIBILITY_VALID = 1 << 4
AC_PARTICLE_EMITTER_ELIGIBLE = 1 << 5
AC_PARTICLE_OWNER_CENSUS_COMPLETE = 1 << 0
AC_PARTICLE_OWNER_CENSUS_FAULT = 1 << 1
AC_PARTICLE_OWNER_CENSUS_TRUNCATED = 1 << 2
AC_PARTICLE_FRAME_READY = 1 << 0
AC_PARTICLE_FRAME_TRUNCATED = 1 << 1
AC_PARTICLE_FRAME_CLOCK_VALID = 1 << 2
AC_PARTICLE_CREATE = 1
AC_PARTICLE_CREATE_BLOCKING = 2
AC_PARTICLE_STOP = 3
AC_PARTICLE_DESTROY = 4
AC_PARTICLE_MANAGER_RESET = 5
AC_PARTICLE_OWNER_RETIRE = 6
AC_PARTICLE_EVENT_HOOK_VALID = 1 << 0
AC_PARTICLE_EVENT_CLOCK_VALID = 1 << 1
AC_PARTICLE_EVENTS_READY = 1 << 0
AC_PARTICLE_VISUAL_NODRAW = 1 << 0
AC_PARTICLE_VISUAL_RANGE_COMPLETE = 1 << 0
AC_PARTICLE_VISUAL_RANGE_FAULT = 1 << 1
AC_PARTICLE_VISUAL_RANGE_TRUNCATED = 1 << 2
AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT = 1 << 3
AC_PARTICLE_VISUAL_FRAME_READY = 1 << 0
AC_PARTICLE_VISUAL_FRAME_FAULT = 1 << 1
AC_PARTICLE_VISUAL_FRAME_TRUNCATED = 1 << 2


class _Record(ct.LittleEndianStructure):
    _layout_ = "ms"
    _pack_ = 8


class Vec3(_Record):
    _fields_ = [("x", ct.c_float), ("y", ct.c_float), ("z", ct.c_float)]


class Quat(_Record):
    _fields_ = [("w", ct.c_float), ("x", ct.c_float),
                ("y", ct.c_float), ("z", ct.c_float)]


class ParticlePose(_Record):
    _fields_ = [
        ("flags", ct.c_uint32), ("object_id", ct.c_uint32),
        ("setup_id", ct.c_uint32), ("cell_id", ct.c_uint32),
        ("origin", Vec3), ("rotation", Quat), ("scale", ct.c_float),
        ("part_origin", Vec3), ("part_rotation", Quat),
    ]


class ParticleRenderPolicy(_Record):
    _fields_ = [
        ("flags", ct.c_uint32), ("fixed_level", ct.c_int32),
        ("distance_offset_m", ct.c_float), ("effective_bias", ct.c_float),
        ("shared_distance_squared_m2", ct.c_float),
    ]


class ParticleEmitterState(_Record):
    _fields_ = [
        ("owner_serial", ct.c_uint32), ("instance_serial", ct.c_uint32),
        ("emitter_id", ct.c_uint32), ("info_id", ct.c_uint32),
        ("part_index", ct.c_uint32), ("flags", ct.c_uint32),
        ("admitted_count", ct.c_int32), ("total_emitted", ct.c_int32),
        ("occupied_count", ct.c_uint32), ("max_particles", ct.c_uint32),
        ("creation_time", ct.c_double), ("last_update_time", ct.c_double),
        ("last_emit_time", ct.c_double), ("last_emit_origin", Vec3),
        ("max_emit_distance_m", ct.c_float), ("hook_rotation", Quat),
        ("hook_origin", Vec3), ("pose", ParticlePose),
    ]


class ParticleOwnerState(_Record):
    _fields_ = [
        ("object_id", ct.c_uint32), ("owner_serial", ct.c_uint32),
        ("first_emitter", ct.c_uint32), ("emitter_count", ct.c_uint32),
        ("flags", ct.c_uint32),
    ]


class ParticleFrame(_Record):
    _fields_ = [
        ("epoch", ct.c_uint32), ("flags", ct.c_uint32),
        ("event_sequence", ct.c_uint32), ("emitter_count", ct.c_uint32),
        ("timer_time", ct.c_double), ("physics_time", ct.c_double),
        ("render_policy", ParticleRenderPolicy),
        ("dropped", ct.c_uint32), ("faults", ct.c_uint32),
        ("registry_overflow", ct.c_uint32), ("thread_mismatch", ct.c_uint32),
        ("_pad", ct.c_uint32),
        ("owners", ParticleOwnerState * MAX_OBJECTS),
        ("emitters", ParticleEmitterState * MAX_PARTICLE_EMITTERS),
    ]


class ParticleVisualState(_Record):
    _fields_ = [
        ("slot_index", ct.c_uint32), ("flags", ct.c_uint32),
        ("cell_id", ct.c_uint32), ("base_gfx_id", ct.c_uint32),
        ("origin", Vec3), ("rotation", Quat), ("scale", Vec3),
        ("material_alpha", ct.c_float), ("root_sort_center", Vec3),
    ]


class ParticleVisualRange(_Record):
    _fields_ = [
        ("first", ct.c_uint32), ("count", ct.c_uint32),
        ("flags", ct.c_uint32), ("child_cell_id", ct.c_uint32),
        ("child_origin", Vec3),
    ]


class ParticleVisualFrame(_Record):
    _fields_ = [
        ("epoch", ct.c_uint32), ("flags", ct.c_uint32),
        ("event_sequence", ct.c_uint32), ("emitter_count", ct.c_uint32),
        ("state_count", ct.c_uint32), ("_pad", ct.c_uint32),
        ("ranges", ParticleVisualRange * MAX_PARTICLE_EMITTERS),
        ("states", ParticleVisualState * MAX_PARTICLE_VISUALS),
    ]


class ParticleCellState(_Record):
    _fields_ = [("cell_id", ct.c_uint32), ("flags", ct.c_uint32)]


class ParticleCellFrame(_Record):
    _fields_ = [
        ("epoch", ct.c_uint32), ("flags", ct.c_uint32),
        ("count", ct.c_uint32), ("_pad", ct.c_uint32),
        ("cells", ParticleCellState * MAX_PARTICLE_CELLS),
    ]


class ParticleEvent(_Record):
    _fields_ = [
        ("sequence", ct.c_uint32), ("operation", ct.c_uint32),
        ("owner_serial", ct.c_uint32), ("instance_serial", ct.c_uint32),
        ("emitter_id", ct.c_uint32), ("result", ct.c_uint32),
        ("info_id", ct.c_uint32), ("part_index", ct.c_uint32),
        ("flags", ct.c_uint32), ("script_id", ct.c_uint32),
        ("timer_time", ct.c_double), ("physics_time", ct.c_double),
        ("hook_rotation", Quat), ("hook_origin", Vec3), ("pose", ParticlePose),
    ]


class ParticleEvents(_Record):
    _fields_ = [
        ("guard", ct.c_uint32), ("epoch", ct.c_uint32),
        ("flags", ct.c_uint32), ("next_sequence", ct.c_uint32),
        ("dropped", ct.c_uint32), ("faults", ct.c_uint32),
        ("registry_overflow", ct.c_uint32), ("thread_mismatch", ct.c_uint32),
        ("events", ParticleEvent * MAX_PARTICLE_EVENTS),
    ]


def decode_frame(data: bytes, object_count: int) -> ParticleFrame:
    """Copy an exact census and reject out-of-range owner/emitter array slices.

    Readiness, owner identity matching, and completeness are not inferred here.
    Incomplete rows may contain retained partial census data.
    """
    if len(data) != PARTICLE_FRAME_SIZE:
        raise ValueError("particle frame byte count mismatch")
    if not 0 <= object_count <= MAX_OBJECTS:
        raise ValueError("particle owner count exceeds object capacity")
    frame = ParticleFrame.from_buffer_copy(data)
    if frame.emitter_count > MAX_PARTICLE_EMITTERS:
        raise ValueError("particle emitter count exceeds capacity")
    for owner in frame.owners[:object_count]:
        if (owner.first_emitter > frame.emitter_count
                or owner.emitter_count > frame.emitter_count - owner.first_emitter):
            raise ValueError("particle owner emitter slice exceeds census")
    return frame


def decode_visual_frame(data: bytes, census: ParticleFrame) -> ParticleVisualFrame:
    """Reject malformed or unpaired occupied-slot snapshots, retaining explicit faults."""
    if len(data) != PARTICLE_VISUAL_FRAME_SIZE:
        raise ValueError("particle visual frame byte count mismatch")
    frame = ParticleVisualFrame.from_buffer_copy(data)
    if (frame.emitter_count > MAX_PARTICLE_EMITTERS or frame.state_count > MAX_PARTICLE_VISUALS
            or frame.epoch != census.epoch or frame.event_sequence != census.event_sequence
            or frame.emitter_count != census.emitter_count):
        raise ValueError("particle visuals do not match the paired census")
    used = 0
    for index, row in enumerate(frame.ranges[:frame.emitter_count]):
        if row.first != used or row.count > frame.state_count - used:
            raise ValueError("particle visual range exceeds or overlaps occupied rows")
        complete = bool(row.flags & AC_PARTICLE_VISUAL_RANGE_COMPLETE)
        failed = bool(row.flags & (AC_PARTICLE_VISUAL_RANGE_FAULT | AC_PARTICLE_VISUAL_RANGE_TRUNCATED))
        if (complete and failed) or (not complete and row.count):
            raise ValueError("particle visual range completeness contradicts its payload")
        if complete:
            emitter = census.emitters[index]
            if (row.count != emitter.occupied_count or not 0 < emitter.max_particles <= MAX_PARTICLE_SLOTS
                    or not all(math.isfinite(v) for v in (row.child_origin.x, row.child_origin.y, row.child_origin.z))):
                raise ValueError("particle visual range does not match occupied native slots")
            slots = set()
            for state in frame.states[row.first:row.first + row.count]:
                q = state.rotation
                norm = sum(v * v for v in (q.w, q.x, q.y, q.z))
                finite = all(math.isfinite(v) for vector in (state.origin, state.scale, state.root_sort_center)
                             for v in (vector.x, vector.y, vector.z))
                if (state.slot_index >= emitter.max_particles or state.slot_index in slots
                        or state.base_gfx_id >> 24 != 1 or not finite or not 0.5 < norm < 1.5
                        or not 0 <= state.material_alpha <= 1):
                    raise ValueError("particle visual state is invalid or duplicates an occupied slot")
                slots.add(state.slot_index)
        used += row.count
    if used != frame.state_count:
        raise ValueError("particle visual states are not owned by census ranges")
    return frame


def decode_events(data: bytes) -> ParticleEvents:
    """Copy an exact fixed-size ring; next_sequence is a cursor, not a count."""
    if len(data) != PARTICLE_EVENTS_SIZE:
        raise ValueError("particle event ring byte count mismatch")
    return ParticleEvents.from_buffer_copy(data)
