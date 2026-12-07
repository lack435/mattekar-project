#include "AcOlthoiWholeRoom.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcOlthoiHive.h"
#include "AcOlthoiHiveStyle.h"
#include "AcOlthoiTunnelExtensions.h"
#include "AcOlthoiTunnelProfiles.h"
#include "AcOlthoiTunnelTransitions.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"

static const FName WholeRoomTag(TEXT("MattekarOlthoiWholeRoom"));

void AcOlthoiWholeRoom::Mark(UStaticMeshComponent& Shell)
{
	Shell.ComponentTags.AddUnique(WholeRoomTag);
}

bool AcOlthoiWholeRoom::OwnsLighting(const UMeshComponent& Shell)
{
	return Shell.ComponentHasTag(WholeRoomTag) && UAcHoltburgPresentationComponent::IsPresented(Shell);
}

FString AcOlthoiWholeRoom::Recognize(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	bool& bOutWholeRoom)
{
	// The order AcOlthoiHive::Attach and AcOlthoiTunnel::Attach try them; the whole-room answer is the one
	// each kit's Attach marks.
	bOutWholeRoom = false;
	if (const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnelTransitions::FindProfile(Cell))
	{
		return TEXT("transition:") + Profile->Name.ToString();
	}
	if (const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnelExtensions::FindProfile(Cell))
	{
		bOutWholeRoom = true;
		return TEXT("extension:") + Profile->Name.ToString();
	}
	if (const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnel::FindProfile(Cell))
	{
		bOutWholeRoom = true;
		return TEXT("tunnel:") + Profile->MeshFamily().ToString();
	}
	const FName Name = AcOlthoiHive::Select(Cell, FindCell);
	if (Name.IsNone())
	{
		return FString();
	}
	if (Name == AcOlthoiHive::FlatCrown)
	{
		return TEXT("hive:FlatCrown");
	}
	const UAcOlthoiHiveStyle* Style = AcTownDecorationAssets::Resolve<UAcOlthoiHiveStyle>(
		FString(AcOlthoiHive::AssetRoot) + TEXT("DA_HiveStyle"));
	const FAcOlthoiHiveGroup* Group = Style ? Style->FindGroup(Name) : nullptr;
	bOutWholeRoom = Group && !Group->NativeFloor;
	return TEXT("hive:") + Name.ToString();
}
