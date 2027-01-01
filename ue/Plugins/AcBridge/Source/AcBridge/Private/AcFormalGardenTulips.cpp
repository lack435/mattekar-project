#include "AcFormalGarden.h"
#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcLightingController.h"
#include "AcObjectMirror.h"
#include "AcSeasonDomain.h"
#include "AcWorldStreamer.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "ac_bridge_protocol.h"

// The single orange petal texture is changed on six parts by the three tulip
// clothing tables. Only a consistent change of that slot can select another hue.
static uint8 FlowerForm(const AcObject& Object, const AcBridgeFrame& Frame)
{
	uint32 Petal = 0;
	const uint32 Count = FMath::Min<uint32>(Frame.header.override_count, AC_BRIDGE_MAX_OVERRIDES);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcTextureOverride& Change = Frame.overrides[Index];
		if (Change.object_id != Object.object_id) { continue; }
		if (Change.old_tex != 0x05002EE5 || (Petal && Petal != Change.new_tex) || !Change.new_tex)
		{
			return 0;
		}
		Petal = Change.new_tex;
	}
	if (!Petal)
	{
		// In frames without a texture override, only the four known item classes
		// have a known default. Explicit texture changes above always take priority.
		switch (Object.weenie_class_id)
		{
		case 42541: Petal = 0x05002EEA; break;
		case 42530: Petal = 0x05002EEB; break;
		case 42540: Petal = 0x05002EE5; break;
		case 42531: Petal = 0x05002EEC; break;
		default: return 0;
		}
	}
	const uint32 Shape = (Object.object_id ^ (Object.object_id >> 7)) % 3;
	switch (Petal)
	{
	case 0x05002EEA: return static_cast<uint8>(1 + Shape);
	case 0x05002EEB: return static_cast<uint8>(4 + Shape);
	case 0x05002EE5: return static_cast<uint8>(7 + Shape);
	case 0x05002EEC: return static_cast<uint8>(10 + Shape);
	default: return 0;
	}
}

void AcFormalGarden::ReconcileTulip(UStaticMeshComponent& Native, const AcObject& Object, const AcBridgeFrame* Frame,
	UAcAssetLibrary& Assets, UAcBridgeSubsystem& Subsystem, FAcActorMirrorState& State)
{
	const bool bDraw = IsTrialEnabled() && Object.setup_id == Tulip && Frame && !State.bStaticMeshPending &&
		UAcLightingController::IsWorldArtRemastered(*Native.GetWorld());
	uint8 Variant = bDraw ? FlowerForm(Object, *Frame) : 0;
	if (Variant && (Object.flags & AC_OBJ_STATIC_PLACEMENT) && (Object.cell_id & 0xFFFF) < 0x100)
	{
		const UAcSeasonDomain* Seasons = Subsystem.GetDomain<UAcSeasonDomain>();
		if (Seasons && Seasons->GetWinterWeight() > .5f) { Variant = 13; }
	}
	UStaticMeshComponent* Plant = State.Tulip.Get();
	if (Plant && (Variant != State.TulipVariant || Plant->GetAttachParent() != &Native))
	{
		Plant->DestroyComponent();
		Native.SetHiddenInGame(false, false);
		State.Tulip.Reset();
		Plant = nullptr;
	}
	if (!Variant) { return; }
	if (!Plant)
	{
		UStaticMesh* Asset = Assets.ResolveStreamedMesh(Tulip, TOptional<uint32>(Variant), nullptr);
		if (!Asset) { return; }
		// Keep native bounds for use and picking, including a flower on a hook.
		Plant = NewObject<UStaticMeshComponent>(Native.GetOwner());
		Plant->SetupAttachment(&Native);
		Plant->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Plant->SetCanEverAffectNavigation(false);
		Plant->SetStaticMesh(Asset);
		Plant->SetLightingChannels(true, false, true);
		Plant->bCastContactShadow = false;
		Plant->RegisterComponent();
		Native.SetHiddenInGame(true, false);
		State.Tulip = Plant;
		State.TulipVariant = Variant;
		if (UAcWorldStreamer* Streamer = Subsystem.GetDomain<UAcWorldStreamer>())
		{
			Streamer->ApplySurfaceWeatherMaterials(Plant, Object.cell_id >> 16);
		}
	}
	Plant->SetVisibility(!(Object.flags & AC_OBJ_NODRAW), false);
}
