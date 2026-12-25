#include "AcWallArtAmbient.h"

#include "AcDungeonAmbientChannels.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/MeshComponent.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectIterator.h"

static TAutoConsoleVariable<bool> CVarWallArtAmbient(TEXT("ac.WallArtAmbient"), true,
	TEXT("Light the listed wall art (murals, the Lugian painting, round shop signs) like the wall it hangs on.\n")
	TEXT("0 lights it as a loose prop. Read when a model is placed, so leave the area and come back to see a change."));

static TAutoConsoleVariable<float> CVarOutdoorBannerAmbientScale(TEXT("ac.OutdoorBannerAmbientScale"), 0.6f,
	TEXT("Share of the traced ambient the crest banners (bull, stag, society, Mhoire, Sanamar) and the great standards\n")
	TEXT("(society, Creeping Blight) take outdoors: the whole model, cloth with its rod, rings and post.\n")
	TEXT("0.6 default; 1 = as native geometry; -1 lights them as loose props. Indoors they are always lit as props."));

static const FName OutdoorBannerTag(TEXT("MattekarOutdoorBanner"));

/** The banners painted with a crest, on a wall or a post, each one model with its rod, rings and post.
 *  Hides, signs and the other flags are not among them. */
static bool IsCrestBanner(uint32 ModelId)
{
	switch (ModelId)
	{
	case 0x02001259: case 0x0100367E: // bull
	case 0x0200125A: // stag
	case 0x020017B4: case 0x020017B5: case 0x020017B6: // societies, on a wall
	case 0x020017E9: case 0x020017EA: case 0x020017EB: // societies, on a post
	case 0x020017F1: case 0x020017F2: case 0x020017F3: case 0x020017F4: // Creeping Blight and societies, great standards on a pole
	case 0x020017F0: // Mhoire
	case 0x02001298: // the Sanamar town banner on its pole
		return true;
	default:
		return false;
	}
}

// The channel sets are all spoken for, so there is none for this share. The banner takes the native set, which has
// the whole ambient, and its one material's occlusion keeps the share of it, on the cloth and the
// hardware alike. Occlusion never touches direct light.
static void LightOutdoorBanner(UPrimitiveComponent& Component, float Share)
{
	if (Share > 0.0f)
	{
		Component.SetLightingChannels(true, false, false);
	}
	else
	{
		AcDungeonAmbientChannels::SelectProp(Component);
	}
	Component.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::OutdoorSkyShare, Share);
}

/** Add a model here to opt it in. Architecture is what a Remastered wall gets in a dungeon; outdoors it equals the
 *  prop share. Native is the full ambient, for art in the open that no direct light may reach. */
static AcDungeonAmbientChannels::EReceiver ListedReceiver(uint32 ModelId)
{
	switch (ModelId)
	{
	// Wall murals: the large, medium and small of each design, and the half tree.
	case 0x02000961: case 0x02000952: case 0x0200095E: // guardians
	case 0x0200095F: case 0x02000954: case 0x0200095D: // dawn
	case 0x02000960: case 0x02000951: case 0x02000962: // knot
	case 0x02001200: case 0x02001201: case 0x020011FF: // twins
	case 0x020011FD: case 0x020011FE: case 0x020011FC: case 0x0100356F: // tree
		return AcDungeonAmbientChannels::EReceiver::Architecture;
	// The Lugian painting, large and small. Some stand clear of the wall in caves open to the sky, back to the light.
	case 0x02000A22: case 0x02000A20:
	case 0x020005C5: // the round Gharu'ndim shop sign, all eleven faces
	case 0x010025E0: // the scarlet hanging over a building's door, painted on the wall in the original
	case 0x01002F25: // the smithy's two signs, painted on its walls in the original
		return AcDungeonAmbientChannels::EReceiver::Native;
	default:
		return AcDungeonAmbientChannels::EReceiver::Prop;
	}
}

void AcWallArtAmbient::Select(UPrimitiveComponent& Component, uint32 ModelId, bool bOutdoors)
{
	if (bOutdoors && IsCrestBanner(ModelId) && CVarWallArtAmbient.GetValueOnGameThread())
	{
		Component.ComponentTags.AddUnique(OutdoorBannerTag);
		LightOutdoorBanner(Component, OutdoorBannerShare());
		return;
	}
	// A banner brought in from the open gives its share back to the material.
	if (Component.ComponentTags.Remove(OutdoorBannerTag) > 0)
	{
		Component.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::OutdoorSkyShare, 0.0f);
	}
	const AcDungeonAmbientChannels::EReceiver Receiver = CVarWallArtAmbient.GetValueOnGameThread()
		? ListedReceiver(ModelId) : AcDungeonAmbientChannels::EReceiver::Prop;
	switch (Receiver)
	{
	case AcDungeonAmbientChannels::EReceiver::Architecture:
		Component.SetLightingChannels(true, true, false);
		break;
	case AcDungeonAmbientChannels::EReceiver::Native:
		Component.SetLightingChannels(true, false, false);
		break;
	default:
		AcDungeonAmbientChannels::SelectProp(Component);
		break;
	}
}

float AcWallArtAmbient::OutdoorBannerShare()
{
	// Without Lumen's indirect light nothing is shared out by channel: props take the whole sky, and so must these.
	static const IConsoleVariable* const LumenIndirect =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.DiffuseIndirect.Allow"));
	const float Share = CVarOutdoorBannerAmbientScale.GetValueOnGameThread();
	const bool bShared = FMath::IsFinite(Share) && Share >= 0.0f && (!LumenIndirect || LumenIndirect->GetInt() != 0);
	return bShared ? FMath::Clamp(Share, 0.01f, 1.0f) : 0.0f;
}

void AcWallArtAmbient::RefreshOutdoorBanners(const UWorld& World)
{
	const float Share = OutdoorBannerShare();
	for (TObjectIterator<UMeshComponent> It; It; ++It)
	{
		if (It->GetWorld() == &World && IsOutdoorBanner(**It))
		{
			LightOutdoorBanner(**It, Share);
		}
	}
}

bool AcWallArtAmbient::IsOutdoorBanner(const UPrimitiveComponent& Component)
{
	return Component.ComponentHasTag(OutdoorBannerTag);
}

void AcWallArtAmbient::SelectOccupant(UPrimitiveComponent& Component, bool bOccupant)
{
	AcDungeonAmbientChannels::SelectOccupant(Component, bOccupant && !IsOutdoorBanner(Component));
}
