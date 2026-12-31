#pragma once

#include "HAL/Platform.h"

namespace AcCore { class FShadowState; }
namespace AcCore { struct FPublicWeenieDesc; }
namespace AcCore { struct FBurden; }
struct AcInventoryNode;
void AcCopyCoreItemMetadata(const AcCore::FPublicWeenieDesc& Description, AcInventoryNode& Out);
struct AcInventorySnapshot;

/** The player's burden (CACQualities::InqLoad): the load the server reports against the capacity its Strength and
 *  enchantments give. Zero before the player's qualities arrive. */
AcCore::FBurden AcProjectCoreBurden(const AcCore::FShadowState& State);

/** Project the core's owned graph, and the player's burden, into the reader's inventory payload. */
ACCLIENTNATIVE_API bool AcProjectCoreInventory(const AcCore::FShadowState& State, AcInventorySnapshot& Out);
