// part_identity.h -- which GfxObj a CPhysicsPart is, independent of the client's distance LOD (#4601).
//
// CPhysicsPart::SetPart(id) loads GfxObj `id`'s degrade table (CPhysicsPart::LoadGfxObjArray) and fills the
// part's gfxobj array with one CGfxObj per degrade band. The client draws the slot for its current deg_level,
// which is a distance LOD: a chest body 0x0100058F draws 0x01000590 far away, and a sim-only client never
// refreshes the level. Reading that slot published a part's own LOD as a part swap. Two questions, each
// answered without the current level:
//
//   - Is the part swapped? Compare the APPLIED GfxObj with the Setup's default part. The applied GfxObj is
//     the slot that owns the chain: its m_didDegrade names the table the array was loaded from, and a LOD mesh
//     in the chain has no table of its own. Slot 0 is not it in general: a humanoid part 0x01000477 has the
//     chain [0x01001786, 0x01000477, ...]. Slot 0 is the fallback for a part with no table (a one-slot array)
//     and for a chain no slot claims.
//   - Which GfxObj does a swap publish? The one the client draws at close range: the first band whose far
//     edge is beyond 0, else the last band -- datpipe's DegradeVisibility.ClosestDrawnGfxObj, by which the
//     mesh corpus bakes a part and remastered pieces are keyed (#3413, #4485: the Celdon girth's table pelvis
//     0x0100123C draws 0x01001808). When that band is empty (the null-part placeholder 0x010001EC, #3262) the
//     applied GfxObj stands in, which the corpus records as drawing nothing.
//
// Layouts (acclient.pdb types: sizeof DBObj 48, SerializeUsingPackDBObj 56,
// GfxObjDegradeInfo 64, GfxObjInfo 20, CGfxObj 184):
//   CPhysicsPart+16 degrades (GfxObjDegradeInfo*), +32 gfxobj (CGfxObj**, one per band)
//   DBObj+40 m_DID; GfxObjDegradeInfo+56 num_degrades, +60 degrades (GfxObjInfo*)
//   GfxObjInfo+0 gfxobj_id, +16 max_dist (float); CGfxObj+0xB0 m_didDegrade
//
// Addresses are 32-bit client addresses. ReadType is any callable uint32_t(uint32_t address): the bridge
// passes its raw reader (call inside a __try), a test passes a fake memory map.
#pragma once
#include <stdint.h>
#include <string.h>

namespace AcPartIdentity {
    const uint32_t PART_DEGRADES = 16, PART_GFXOBJ = 32;
    const uint32_t DBOBJ_DID = 40, GFXOBJ_DID_DEGRADE = 0xB0;
    const uint32_t DEGRADE_INFO_NUM_DEGRADES = 56, DEGRADE_INFO_BANDS = 60;
    const uint32_t BAND_SIZE = 20, BAND_MAX_DIST = 16;
    const uint32_t MAX_DEGRADES = 16; // sanity bound; retail tables hold 2-5 bands

    // The part's degrade table and its band count (0 bands when it has none).
    template <typename ReadType>
    uint32_t Bands(uint32_t Part, ReadType Read, uint32_t& OutDegrades) {
        OutDegrades = Read(Part + PART_DEGRADES);
        if (!OutDegrades) return 0u;
        const uint32_t Count = Read(OutDegrades + DEGRADE_INFO_NUM_DEGRADES);
        return Count > MAX_DEGRADES ? MAX_DEGRADES : Count;
    }

    // The CGfxObj the part's surfaces were copied from (CPhysicsPart.surfaces is sized from gfxobj[0]),
    // so a surface diff compares like with like. 0 when the part has no array.
    template <typename ReadType>
    uint32_t SurfaceGfxObj(uint32_t Part, ReadType Read) {
        const uint32_t GfxArray = Read(Part + PART_GFXOBJ);
        return GfxArray ? Read(GfxArray) : 0u;
    }

    // The CGfxObj applied to the part (see above). 0 when the part has no array.
    template <typename ReadType>
    uint32_t AppliedGfxObj(uint32_t Part, ReadType Read) {
        const uint32_t GfxArray = Read(Part + PART_GFXOBJ);
        if (!GfxArray) return 0u;
        uint32_t Degrades = 0u;
        const uint32_t BandCount = Bands(Part, Read, Degrades);
        const uint32_t ChainDid = Degrades ? Read(Degrades + DBOBJ_DID) : 0u;
        for (uint32_t Slot = 0; ChainDid && Slot < BandCount; ++Slot) {
            const uint32_t Gfx = Read(GfxArray + Slot * 4u);
            if (Gfx && Read(Gfx + GFXOBJ_DID_DEGRADE) == ChainDid) return Gfx;
        }
        return Read(GfxArray);
    }

    // The CGfxObj the client draws for the part at close range (see above); 0 when that band is empty.
    // Slot 0 for a part with no table.
    template <typename ReadType>
    uint32_t DrawnGfxObj(uint32_t Part, ReadType Read) {
        const uint32_t GfxArray = Read(Part + PART_GFXOBJ);
        if (!GfxArray) return 0u;
        uint32_t Degrades = 0u;
        const uint32_t BandCount = Bands(Part, Read, Degrades);
        const uint32_t BandArray = Degrades ? Read(Degrades + DEGRADE_INFO_BANDS) : 0u;
        if (!BandCount || !BandArray) return Read(GfxArray);
        for (uint32_t Slot = 0; Slot < BandCount; ++Slot) {
            const uint32_t Bits = Read(BandArray + Slot * BAND_SIZE + BAND_MAX_DIST);
            float MaxDist = 0.0f;
            memcpy(&MaxDist, &Bits, sizeof(MaxDist));
            // Strict, as the client's degrade selection compares: a zero or NaN far edge is never selected.
            if (0.0f < MaxDist) return Read(GfxArray + Slot * 4u);
        }
        return Read(GfxArray + (BandCount - 1u) * 4u);
    }

    // The DID a part record publishes, given its applied DID and the Setup's default: the default for an
    // unswapped part (a provenance-only record), else the GfxObj drawn at close range, or the applied one
    // when that band is empty (#3262).
    template <typename ReadType>
    uint32_t PublishedDid(uint32_t Part, uint32_t AppliedDid, uint32_t DefaultDid, ReadType Read) {
        if (AppliedDid == DefaultDid) return DefaultDid;
        const uint32_t Drawn = DrawnGfxObj(Part, Read);
        return Drawn ? Read(Drawn + DBOBJ_DID) : AppliedDid;
    }
}
