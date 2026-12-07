// object_walk_map_player.cpp -- the retail map's player marker (ADR 0026).
// Split from object_walk.cpp; the client layout and read helpers it uses are in
// object_walk_internal.h, and AcBridge_PublishFrame (object_walk.cpp) drives it.

#include <windows.h>
#include <string.h>
#include <cmath>
#include "object_walk_internal.h"

namespace ObjectWalkPrivate {
	    // P0's live ABI probe reads both retail returns as 32-bit integers. Keep the
	    // injected caller identical; do not narrow an undocumented EAX value to AL.
	    typedef int (__thiscall* MapIsOutsideFn)(void*);
	    typedef int (__thiscall* MapInqPlayerCoordsFn)(void*, double*, double*);

    void GatherMapPlayer(AcBridgeShared* shared, uintptr_t base, uint32_t playerIid,
                         uint32_t playerEpoch, uint64_t observedFrame,
                         AcMapPlayerSnapshot* out) {
        *out = AcMapPlayerSnapshot{};
        out->schema = AC_MAP_PLAYER_SCHEMA;
        out->byte_size = sizeof(AcMapPlayerSnapshot);
        out->bridge_epoch = shared->inventory_extension.header.bridge_epoch;
        out->player_epoch = playerEpoch;
        out->player_iid = playerIid;
        out->observed_frame = observedFrame;
        if (!playerIid || !out->bridge_epoch) return;

        __try {
            void* playerSystem = *reinterpret_cast<void**>(base + CPLAYERSYSTEM_RVA);
            if (!playerSystem) return;

            MapIsOutsideFn isOutside = reinterpret_cast<MapIsOutsideFn>(
                base + IS_OUTSIDE_RVA);
            MapInqPlayerCoordsFn inqPlayerCoords =
                reinterpret_cast<MapInqPlayerCoordsFn>(base + INQ_PLAYER_COORDS_RVA);
            out->flags = AC_MAP_PLAYER_SNAPSHOT_VALID;
	            if (isOutside(playerSystem) == 0) return;

            // Retail keeps the marker valid when the coordinate query returns false:
            // its zero-initialized outputs then remain (0, 0).
            out->flags |= AC_MAP_PLAYER_MARKER_VALID;
            double eastWest = 0.0;
            double northSouth = 0.0;
	            if (inqPlayerCoords(playerSystem, &eastWest, &northSouth) != 0 &&
                std::isfinite(eastWest) && std::isfinite(northSouth)) {
                out->coordinate_east_west = eastWest;
                out->coordinate_north_south = northSouth;
                out->flags |= AC_MAP_PLAYER_COORDINATE_QUERY_VALID;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // A fault is an explicit invalid optional snapshot. Never retain a
            // potentially stale outdoor marker through a bad native read.
            out->flags = 0u;
            out->coordinate_east_west = 0.0;
            out->coordinate_north_south = 0.0;
        }
    }

    void PublishMapPlayer(AcBridgeShared* shared, const AcMapPlayerSnapshot* snapshot) {
        AcMapPlayerSnapshot* out = &shared->map_player;
        _InterlockedIncrement(reinterpret_cast<long volatile*>(&out->seq));
        _ReadWriteBarrier();
        memcpy(reinterpret_cast<uint8_t*>(out) + sizeof(out->seq),
               reinterpret_cast<const uint8_t*>(snapshot) + sizeof(snapshot->seq),
               sizeof(*out) - sizeof(out->seq));
        _ReadWriteBarrier();
        _InterlockedIncrement(reinterpret_cast<long volatile*>(&out->seq));
    }
}
