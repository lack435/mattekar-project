#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

struct AcEquippedMaterialSource
{
    uint32_t iid;
    uint32_t coverage;
    uint32_t material;
};

static inline uint32_t AcPartCoverageBit(uint32_t partIndex, bool outerwear)
{
    switch (partIndex)
    {
    case 0: return outerwear ? 0x00000800u : 0x00000010u;
    case 1: case 5: return outerwear ? 0x00000100u : 0x00000002u;
    case 2: case 6: return outerwear ? 0x00000200u : 0x00000004u;
    case 3: case 4: case 7: case 8: return outerwear ? 0x00010000u : 0;
    case 9: return outerwear ? 0x00000400u : 0x00000008u;
    case 10: case 13: return outerwear ? 0x00001000u : 0x00000020u;
    case 11: case 14: return outerwear ? 0x00002000u : 0x00000040u;
    case 12: case 15: return outerwear ? 0x00008000u : 0;
    case 16: return outerwear ? 0x00004000u : 0;
    default: return 0;
    }
}

static inline bool AcResolvePartMaterialSource(
    const AcEquippedMaterialSource* sources, uint32_t sourceCount, uint32_t partIndex,
    uint32_t* outIid, uint32_t* outMaterial, uint32_t* outFlags)
{
    *outIid = 0;
    *outMaterial = 0;
    *outFlags = AC_PART_SOURCE_NONE;
    for (int pass = 0; pass < 2; ++pass)
    {
        const bool outerwear = pass == 0;
        const uint32_t bit = AcPartCoverageBit(partIndex, outerwear);
        if (!bit) continue;
        uint32_t match = 0;
        for (uint32_t i = 0; i < sourceCount; ++i)
        {
            if (sources[i].iid == 0) continue;
            if ((sources[i].coverage & bit) == 0) continue;
            if (match != 0) return false;
            match = i + 1;
        }
        if (match != 0)
        {
            const AcEquippedMaterialSource& source = sources[match - 1];
            *outIid = source.iid;
            *outFlags = AC_PART_SOURCE_ITEM_VALID;
            if (source.material > 0 && source.material <= 0x4Du)
            {
                *outMaterial = source.material;
                *outFlags |= AC_PART_SOURCE_MATERIAL_VALID;
            }
            return true;
        }
    }
    return false;
}

static inline bool AcShouldPublishPartSource(
    uint32_t liveGfxDid, uint32_t defaultGfxDid, uint32_t sourceFlags)
{
    return liveGfxDid != defaultGfxDid || (sourceFlags & AC_PART_SOURCE_ITEM_VALID) != 0;
}
