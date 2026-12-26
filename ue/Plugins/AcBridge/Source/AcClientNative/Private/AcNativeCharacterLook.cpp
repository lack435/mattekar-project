#include "AcNativeCharacterLook.h"

#include "AcNativeAppearance.h"
#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"
#include "AcCore/AcShadowState.h"
#include "Misc/ScopeLock.h"

static constexpr uint32 GAcLevelProperty = 25;
static constexpr uint32 GAcGenderProperty = 113;
static constexpr uint32 GAcHeritageProperty = 188;
/** An arrow in the hand comes and goes with each shot. */
static constexpr uint32 GAcMissileAmmoLocation = 0x00800000u;

static bool IsSame(const AcCore::FSubpalette& Left, const AcCore::FSubpalette& Right)
{
	return Left.PaletteId == Right.PaletteId && Left.Offset == Right.Offset && Left.ColorCount == Right.ColorCount;
}

static bool IsSame(const AcCore::FTextureMapChange& Left, const AcCore::FTextureMapChange& Right)
{
	return Left.PartIndex == Right.PartIndex && Left.OldTextureId == Right.OldTextureId &&
		Left.NewTextureId == Right.NewTextureId;
}

static bool IsSame(const AcCore::FAnimationPartChange& Left, const AcCore::FAnimationPartChange& Right)
{
	return Left.PartIndex == Right.PartIndex && Left.PartId == Right.PartId;
}

template <typename ElementType>
static bool AreSame(const TArray<ElementType>& Left, const TArray<ElementType>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Left.Num(); ++Index)
	{
		if (!IsSame(Left[Index], Right[Index]))
		{
			return false;
		}
	}
	return true;
}

bool FAcNativeObjectLook::operator==(const FAcNativeObjectLook& Other) const
{
	return SetupId == Other.SetupId && WeenieClassId == Other.WeenieClassId && Scale == Other.Scale &&
		PaletteId == Other.PaletteId && AreSame(Subpalettes, Other.Subpalettes) &&
		AreSame(TextureChanges, Other.TextureChanges) && AreSame(PartChanges, Other.PartChanges);
}

bool FAcNativeHeldLook::operator==(const FAcNativeHeldLook& Other) const
{
	return LocationId == Other.LocationId && PlacementId == Other.PlacementId && Object == Other.Object;
}

bool FAcNativeCharacterLook::operator==(const FAcNativeCharacterLook& Other) const
{
	return CharacterId == Other.CharacterId && Level == Other.Level && Heritage == Other.Heritage &&
		Gender == Other.Gender && Body == Other.Body && Held == Other.Held;
}

static FAcNativeObjectLook ReadObjectLook(const AcCore::FCreateObject& Object)
{
	const AcCore::FObjDesc& Appearance = Object.Appearance;
	FAcNativeObjectLook Look;
	Look.SetupId = Object.Physics.SetupId;
	Look.WeenieClassId = Object.Weenie.WeenieClassId;
	Look.Scale = Object.Physics.Scale;
	Look.PaletteId = Appearance.PaletteId;
	Look.Subpalettes.Append(Appearance.Subpalettes.data(), static_cast<int32>(Appearance.Subpalettes.size()));
	Look.TextureChanges.Append(Appearance.TextureChanges.data(), static_cast<int32>(Appearance.TextureChanges.size()));
	Look.PartChanges.Append(Appearance.AnimationPartChanges.data(),
		static_cast<int32>(Appearance.AnimationPartChanges.size()));
	return Look;
}

static AcCore::FCreateObject MakeObject(const FAcNativeObjectLook& Look)
{
	AcCore::FCreateObject Object;
	Object.Physics.SetupId = Look.SetupId;
	Object.Physics.Scale = Look.Scale;
	Object.Weenie.WeenieClassId = Look.WeenieClassId;
	Object.Appearance.PaletteId = Look.PaletteId;
	Object.Appearance.Subpalettes.assign(Look.Subpalettes.begin(), Look.Subpalettes.end());
	Object.Appearance.TextureChanges.assign(Look.TextureChanges.begin(), Look.TextureChanges.end());
	Object.Appearance.AnimationPartChanges.assign(Look.PartChanges.begin(), Look.PartChanges.end());
	return Object;
}

bool AcReadCharacterLook(const AcCore::FShadowState& World, FAcNativeCharacterLook& Out)
{
	const uint32 PlayerId = World.GetPlayerId();
	const auto& Objects = World.GetObjects();
	const auto Player = PlayerId ? Objects.find(PlayerId) : Objects.end();
	const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = World.GetQualities();
	if (Player == Objects.end() || !Player->second.Description.Physics.SetupId || !Qualities)
	{
		return false;
	}
	const auto& Integers = Qualities->Properties.Integers.Entries;
	const auto FindInteger = [&Integers](uint32 Property)
	{
		const auto Found = Integers.find(Property);
		return Found != Integers.end() ? static_cast<int32>(Found->second) : 0;
	};
	Out = FAcNativeCharacterLook();
	Out.CharacterId = PlayerId;
	Out.Level = FindInteger(GAcLevelProperty);
	Out.Heritage = FindInteger(GAcHeritageProperty);
	Out.Gender = FindInteger(GAcGenderProperty);
	Out.Body = ReadObjectLook(Player->second.Description);
	for (const auto& [Id, Item] : World.GetItems())
	{
		const auto Object = Item.bWielded && Item.ParentId == PlayerId ? Objects.find(Id) : Objects.end();
		if (Object == Objects.end() || (Item.WieldLocation & GAcMissileAmmoLocation) != 0u)
		{
			continue;
		}
		const AcCore::FPhysicsDesc& Physics = Object->second.Description.Physics;
		if (Physics.Parent.ObjectId == PlayerId && Physics.SetupId)
		{
			Out.Held.Add({ReadObjectLook(Object->second.Description), Physics.Parent.LocationId, Physics.AnimationFrameId});
		}
	}
	// By where it hangs, not by the item's id: drawing the same weapon again is no change.
	Out.Held.StableSort([](const FAcNativeHeldLook& Left, const FAcNativeHeldLook& Right)
	{
		return Left.LocationId < Right.LocationId;
	});
	return true;
}

bool FAcNativeAppearance::ComposeCharacterLook(const FAcNativeCharacterLook& Look, const FString& DatDirectory,
	FAcNativeCharacterAppearance& Out)
{
	Out = FAcNativeCharacterAppearance();
	std::vector<uint8> Bytes;
	AcCore::FDatSetup Setup;
	// A body these DATs do not have (a record made with another server's): no figure rather than a wrong one.
	if (!EnsurePortal(DatDirectory) || !Portal->ReadBytes(Look.Body.SetupId, Bytes) ||
		!AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup) || Setup.Parts.empty())
	{
		return false;
	}
	const AcCore::FCreateObject Body = MakeObject(Look.Body);
	if (!ComposeObject(Body, DatDirectory, Out.Body))
	{
		return false;
	}
	// The changes the parts really draw, as the world frame gives them to the player's figure.
	const std::vector<AcCore::FTextureMapChange> Applied = AppliedTextureChanges(Body, DatDirectory);
	Out.Body.PartTextureChanges.Reset();
	Out.Body.PartTextureChanges.Append(Applied.data(), static_cast<int32>(Applied.size()));
	Out.Scale = Look.Body.Scale;
	for (const FAcNativeHeldLook& Item : Look.Held)
	{
		const auto Holding = Setup.HoldingLocations.find(Item.LocationId);
		FAcNativeHeldAppearance Held;
		AcCore::FDatSetup Model;
		if (Holding == Setup.HoldingLocations.end() || !Portal->ReadBytes(Item.Object.SetupId, Bytes) ||
			!AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Model) ||
			!ComposeObject(MakeObject(Item.Object), DatDirectory, Held.Appearance))
		{
			continue;
		}
		Held.Scale = Item.Object.Scale;
		Held.LocationId = Item.LocationId;
		// A model without a frame for its place is held by its first, as in the world (AcRemoteAttachments).
		Held.PlacementId = Model.Placements.count(Item.PlacementId) ? Item.PlacementId : 0;
		Held.ParentPart = Holding->second.PartId;
		Held.PartRelative = Holding->second.Frame;
		Out.Held.Add(MoveTemp(Held));
	}
	return true;
}

bool AcComposeCharacterLook(
	const FAcNativeCharacterLook& Look, const FString& DatDirectory, FAcNativeCharacterAppearance& Out)
{
	FAcNativeAppearance Appearance;
	return Appearance.ComposeCharacterLook(Look, DatDirectory, Out);
}

bool FAcNativeSession::CopyCharacterLook(FAcNativeCharacterLook& Out) const
{
	return Worker && Worker->CopyCharacterLook(Out);
}

bool FAcNativeSessionWorker::CopyCharacterLook(FAcNativeCharacterLook& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && AcReadCharacterLook(WorldState, Out);
}

bool FAcNativeSession::ComposeCharacterLook(const FAcNativeCharacterLook& Look, FAcNativeCharacterAppearance& Out) const
{
	return Worker && Worker->ComposeCharacterLook(Look, Out);
}

bool FAcNativeSessionWorker::ComposeCharacterLook(const FAcNativeCharacterLook& Look,
	FAcNativeCharacterAppearance& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	// WorldAppearance's caches are UpdateMutex's, as CopyWorldFrame uses them.
	return WorldAppearance.ComposeCharacterLook(Look, DatDirectory, Out);
}
