#include "part_identity.h"
#include <cassert>
#include <cstring>
#include <limits>
#include <map>

// A fake slice of client memory: 32-bit addresses to 32-bit values; unmapped reads are 0.
struct FakeMemory {
    std::map<uint32_t, uint32_t> Words;
    uint32_t operator()(uint32_t Address) const {
        const auto Found = Words.find(Address);
        return Found == Words.end() ? 0u : Found->second;
    }
};

// A CGfxObj at Address with the given DID and degrade table (0: none, as a LOD mesh has).
static void AddGfxObj(FakeMemory& Memory, uint32_t Address, uint32_t Did, uint32_t DegradeDid) {
    Memory.Words[Address + AcPartIdentity::DBOBJ_DID] = Did;
    Memory.Words[Address + AcPartIdentity::GFXOBJ_DID_DEGRADE] = DegradeDid;
}

struct FBand {
    uint32_t Gfx;     // CGfxObj address in the part's array, 0 for an empty band
    float MaxDist;    // the band's far edge
};

// A CPhysicsPart at Address loaded from the degrade table DegradeDid (0: no table, a one-slot array).
static void AddPart(FakeMemory& Memory, uint32_t Address, const FBand* Bands, uint32_t BandCount,
    uint32_t DegradeDid) {
    const uint32_t GfxArray = Address + 0x100, Degrades = Address + 0x200, BandArray = Address + 0x300;
    Memory.Words[Address + AcPartIdentity::PART_GFXOBJ] = GfxArray;
    Memory.Words[Address + AcPartIdentity::PART_DEGRADES] = DegradeDid ? Degrades : 0u;
    for (uint32_t Slot = 0; Slot < BandCount; ++Slot) {
        Memory.Words[GfxArray + Slot * 4u] = Bands[Slot].Gfx;
        uint32_t Bits = 0;
        std::memcpy(&Bits, &Bands[Slot].MaxDist, sizeof(Bits));
        Memory.Words[BandArray + Slot * AcPartIdentity::BAND_SIZE + AcPartIdentity::BAND_MAX_DIST] = Bits;
    }
    if (DegradeDid) {
        Memory.Words[Degrades + AcPartIdentity::DBOBJ_DID] = DegradeDid;
        Memory.Words[Degrades + AcPartIdentity::DEGRADE_INFO_NUM_DEGRADES] = BandCount;
        Memory.Words[Degrades + AcPartIdentity::DEGRADE_INFO_BANDS] = BandArray;
    }
}

static uint32_t Did(const FakeMemory& Memory, uint32_t Gfx) {
    return Gfx ? Memory(Gfx + AcPartIdentity::DBOBJ_DID) : 0u;
}

int main() {
    FakeMemory Memory;

    // The common chest's body (#4601): the applied GfxObj leads its chain and a LOD follows. Whatever band the
    // client draws at its distance, the part is 0x0100058F; it draws 0x0100058F up close; its surfaces came
    // from slot 0.
    AddGfxObj(Memory, 0x1000, 0x0100058F, 0x1100029E);
    AddGfxObj(Memory, 0x1100, 0x01000590, 0);
    const FBand Chest[] = {{0x1000, 6.0f}, {0x1100, 50.0f}};
    AddPart(Memory, 0x10000, Chest, 2, 0x1100029E);
    assert(Did(Memory, AcPartIdentity::AppliedGfxObj(0x10000, Memory)) == 0x0100058F);
    assert(Did(Memory, AcPartIdentity::DrawnGfxObj(0x10000, Memory)) == 0x0100058F);
    assert(AcPartIdentity::SurfaceGfxObj(0x10000, Memory) == 0x1000);

    // A humanoid part whose table puts a close-up mesh ahead of the applied GfxObj: the part is 0x01000477 (so
    // it is the Setup's default, no swap), and the client draws the close-up 0x01001786 near the camera.
    AddGfxObj(Memory, 0x2000, 0x01001786, 0);
    AddGfxObj(Memory, 0x2100, 0x01000477, 0x11000797);
    AddGfxObj(Memory, 0x2200, 0x01000B28, 0);
    const FBand Body[] = {{0x2000, 4.0f}, {0x2100, 20.0f}, {0x2200, 60.0f}};
    AddPart(Memory, 0x20000, Body, 3, 0x11000797);
    assert(Did(Memory, AcPartIdentity::AppliedGfxObj(0x20000, Memory)) == 0x01000477);
    assert(Did(Memory, AcPartIdentity::DrawnGfxObj(0x20000, Memory)) == 0x01001786);
    assert(AcPartIdentity::SurfaceGfxObj(0x20000, Memory) == 0x2000);

    // A table whose first band covers no distance (far edge 0) draws its next band, as datpipe bakes it (#4485:
    // a girth's table pelvis draws another GfxObj).
    AddGfxObj(Memory, 0x3000, 0x0100123C, 0x11000123);
    AddGfxObj(Memory, 0x3100, 0x01001808, 0);
    const FBand Girth[] = {{0x3000, 0.0f}, {0x3100, 25.0f}};
    AddPart(Memory, 0x30000, Girth, 2, 0x11000123);
    assert(Did(Memory, AcPartIdentity::AppliedGfxObj(0x30000, Memory)) == 0x0100123C);
    assert(Did(Memory, AcPartIdentity::DrawnGfxObj(0x30000, Memory)) == 0x01001808);

    // The null-part placeholder draws nothing beyond distance 0 (#3262): it is the applied GfxObj, and its drawn
    // band is empty, so the caller publishes the applied one.
    AddGfxObj(Memory, 0x4000, 0x010001EC, 0x11000001);
    const FBand Placeholder[] = {{0x4000, 0.0f}, {0, 100.0f}};
    AddPart(Memory, 0x40000, Placeholder, 2, 0x11000001);
    assert(Did(Memory, AcPartIdentity::AppliedGfxObj(0x40000, Memory)) == 0x010001EC);
    assert(AcPartIdentity::DrawnGfxObj(0x40000, Memory) == 0u);

    // A NaN far edge is never selected; with no band selectable the last band is drawn.
    const float NaN = std::numeric_limits<float>::quiet_NaN();
    const FBand Unselectable[] = {{0x2000, NaN}, {0x2100, 0.0f}, {0x2200, -1.0f}};
    AddPart(Memory, 0x50000, Unselectable, 3, 0x11000797);
    assert(Did(Memory, AcPartIdentity::DrawnGfxObj(0x50000, Memory)) == 0x01000B28);

    // No degrade table: a one-slot array, and slot 0 is the part and what it draws.
    AddGfxObj(Memory, 0x6000, 0x01002C77, 0);
    const FBand Lone[] = {{0x6000, 0.0f}};
    AddPart(Memory, 0x60000, Lone, 1, 0);
    assert(Did(Memory, AcPartIdentity::AppliedGfxObj(0x60000, Memory)) == 0x01002C77);
    assert(Did(Memory, AcPartIdentity::DrawnGfxObj(0x60000, Memory)) == 0x01002C77);

    // A chain no slot claims falls back to slot 0; a garbage band count stays within the bound.
    const FBand Unclaimed[] = {{0x2000, 4.0f}, {0x2200, 60.0f}};
    AddPart(Memory, 0x70000, Unclaimed, 2, 0x11000797);
    assert(Did(Memory, AcPartIdentity::AppliedGfxObj(0x70000, Memory)) == 0x01001786);
    Memory.Words[0x70000 + 0x200 + AcPartIdentity::DEGRADE_INFO_NUM_DEGRADES] = 0xFFFFFFFFu;
    assert(Did(Memory, AcPartIdentity::AppliedGfxObj(0x70000, Memory)) == 0x01001786);
    assert(Did(Memory, AcPartIdentity::DrawnGfxObj(0x70000, Memory)) == 0x01001786);

    // What a part record publishes: an unswapped part names its Setup default whatever its chain draws (the
    // chest, the humanoid body); a swap names its drawn GfxObj; the placeholder names itself.
    assert(AcPartIdentity::PublishedDid(0x10000, 0x0100058F, 0x0100058F, Memory) == 0x0100058F);
    assert(AcPartIdentity::PublishedDid(0x20000, 0x01000477, 0x01000477, Memory) == 0x01000477);
    assert(AcPartIdentity::PublishedDid(0x30000, 0x0100123C, 0x01000050, Memory) == 0x01001808);
    assert(AcPartIdentity::PublishedDid(0x40000, 0x010001EC, 0x01000050, Memory) == 0x010001EC);

    // A part with no array is nothing.
    assert(AcPartIdentity::AppliedGfxObj(0x80000, Memory) == 0u);
    assert(AcPartIdentity::DrawnGfxObj(0x80000, Memory) == 0u);
    assert(AcPartIdentity::SurfaceGfxObj(0x80000, Memory) == 0u);
    return 0;
}
