#include "AcNativeRadar.h"

#include "AcNativeWireText.h"
#include "AcNativeWorldFrame.h"
#include "AcCore/AcShadowState.h"
#include "HAL/UnrealMemory.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static constexpr uint32 PlayerFlag = 0x8;
static constexpr uint32 AttackableFlag = 0x10;
static constexpr uint32 PlayerKillerFlag = 0x20;
static constexpr uint32 AdvocateFlag = 0x40;
static constexpr uint32 HiddenFlag = 0x80;
static constexpr uint32 VendorFlag = 0x200;
static constexpr uint32 PortalFlag = 0x40000;
static constexpr uint32 AdminFlag = 0x100000;
static constexpr uint32 FreePlayerKillerFlag = 0x200000;
static constexpr uint32 PlayerKillerLiteFlag = 0x2000000;
static constexpr uint32 RadarCreatureItemType = 0x10;
static constexpr float LandblockMeters = 192.0f;

// Palette index 0 is the default white. Indices 1 through 10 are explicit weenie colors.
static constexpr FLinearColor RadarPalette[] = {
	{1.0f, 1.0f, 1.0f}, {0.25f, 0.66f, 1.0f}, {1.0f, 0.67f, 0.0f}, {1.0f, 1.0f, 1.0f},
	{0.75f, 0.39f, 1.0f}, {1.0f, 0.25f, 0.39f}, {1.0f, 0.66f, 0.75f}, {0.0f, 0.5f, 0.25f},
	{1.0f, 1.0f, 0.5f}, {0.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f},
};

static FLinearColor ResolveRadarColor(const AcCore::FPublicWeenieDesc& Description, bool bFellow)
{
	const uint32 Flags = Description.DescriptionFlags;
	if (Description.RadarBlipColor)
	{
		return Description.RadarBlipColor < UE_ARRAY_COUNT(RadarPalette)
			? RadarPalette[Description.RadarBlipColor] : RadarPalette[0];
	}
	if (Flags & PortalFlag)
	{
		return RadarPalette[4];
	}
	if (Flags & VendorFlag)
	{
		return RadarPalette[8];
	}
	if (!(Flags & PlayerFlag))
	{
		return (Flags & AttackableFlag) && (Description.ItemType & RadarCreatureItemType)
			? RadarPalette[2] : RadarPalette[0];
	}
	if (bFellow)
	{
		return RadarPalette[10];
	}
	if ((Flags & AdminFlag) && !(Flags & AdvocateFlag))
	{
		return RadarPalette[9];
	}
	if (Flags & PlayerKillerFlag)
	{
		return RadarPalette[5];
	}
	if (Flags & PlayerKillerLiteFlag)
	{
		return RadarPalette[6];
	}
	return (Flags & FreePlayerKillerFlag) ? RadarPalette[2] : RadarPalette[0];
}

FLinearColor AcNativeRadarBlipColor(const AcCore::FPublicWeenieDesc& Description, bool bFellow)
{
	return ResolveRadarColor(Description, bFellow);
}

FAcNativeRadarProjection::FAcNativeRadarProjection(const AcObject& InPlayer,
	const AcCore::FPublicWeenieDesc& InPlayerDescription, const AcCore::FShadowFellowship& InFellowship,
	FAcNativeRadarOptions Options, AcRadarFrame& OutRadar)
	: Player(InPlayer), PlayerDescription(InPlayerDescription), Fellowship(InFellowship), Radar(OutRadar),
	  SelectedObjectId(Options.SelectedObjectId)
{
	if (!Player.cell_id)
	{
		return;
	}
	PlayerRotation = FQuat4f(Player.rotation.x, Player.rotation.y, Player.rotation.z, Player.rotation.w).GetNormalized();
	const FVector3f Forward = PlayerRotation.RotateVector(FVector3f(0.0f, 1.0f, 0.0f));
	Radar.flags = AC_RADAR_VALID;
	Radar.player_object_id = Player.object_id;
	Radar.heading_degrees = FMath::Fmod(360.0f + FMath::RadiansToDegrees(FMath::Atan2(Forward.X, Forward.Y)), 360.0f);
	const uint32 Cell = Player.cell_id & 0xFFFFu;
	Radar.range = Cell < 0x100u ? 75.0f : 25.0f;
	VisibleRangeSquared = FMath::Square(Radar.range - 1.0f);
	CompassRangeSquared = Options.CompassRange > Radar.range ? FMath::Square(Options.CompassRange) : 0.0f;
	Radar.coordinate_east_west = 0.0f;
	Radar.coordinate_north_south = 0.0f;
	if (Options.bCoordinatesEnabled)
	{
		Radar.flags |= AC_RADAR_COORDINATES_ENABLED;
		if (Cell >= 1 && Cell <= 64)
		{
			const int32 East = static_cast<int32>((Player.cell_id >> 24) * 8 + ((Cell - 1) >> 3));
			const int32 North = static_cast<int32>(((Player.cell_id >> 16) & 0xFFu) * 8 + ((Cell - 1) & 7u));
			Radar.coordinate_east_west = static_cast<float>((East - 1024) * 0.1 + 0.5);
			Radar.coordinate_north_south = static_cast<float>((North - 1024) * 0.1 + 0.5);
			Radar.flags |= AC_RADAR_COORDINATES_VALID;
		}
	}
}

void FAcNativeRadarProjection::AddContact(const AcObject& Object, const AcCore::FPublicWeenieDesc& Description) const
{
	if (!(Radar.flags & AC_RADAR_VALID) || !Object.cell_id || (Description.DescriptionFlags & HiddenFlag) ||
		Description.RadarBehavior < 2 || Description.RadarBehavior > 4)
	{
		return;
	}
	++Radar.source_count;
	const int32 BlocksEast = static_cast<int32>(Object.cell_id >> 24) - static_cast<int32>(Player.cell_id >> 24);
	const int32 BlocksNorth = static_cast<int32>((Object.cell_id >> 16) & 0xFFu) -
		static_cast<int32>((Player.cell_id >> 16) & 0xFFu);
	const FVector3f Relative = PlayerRotation.UnrotateVector({
		Object.origin.x - Player.origin.x + BlocksEast * LandblockMeters,
		Object.origin.y - Player.origin.y + BlocksNorth * LandblockMeters,
		Object.origin.z - Player.origin.z});
	if (Relative.ContainsNaN())
	{
		return;
	}
	const float DistanceSquared = Relative.SizeSquared2D();
	const bool bInRange = DistanceSquared < VisibleRangeSquared;
	if (!bInRange && DistanceSquared >= CompassRangeSquared)
	{
		return;
	}
	// #8743: in-range contacts fill from the front and the Compass's far ones from the back; a full list gives an
	// in-range contact the slot of the last far one, so a zoomed-out Compass never costs the radar a contact.
	const bool bFull = Radar.contact_count + FarCount == AC_BRIDGE_MAX_RADAR_CONTACTS;
	uint32 Slot = 0;
	if (bInRange)
	{
		if (bFull && FarCount == 0)
		{
			Radar.flags |= AC_RADAR_TRUNCATED;
			return;
		}
		FarCount -= bFull ? 1u : 0u;
		Slot = Radar.contact_count++;
	}
	else
	{
		if (bFull)
		{
			return;
		}
		Slot = AC_BRIDGE_MAX_RADAR_CONTACTS - 1u - FarCount++;
	}
	AcRadarContact& Contact = Radar.contacts[Slot];
	Contact = {};
	Contact.object_id = Object.object_id;
	Contact.radar_behavior = Description.RadarBehavior;
	Contact.flags = Object.object_id == SelectedObjectId ? AC_RADAR_CONTACT_SELECTED : AC_RADAR_CONTACT_NONE;
	Contact.relative = {Relative.X, Relative.Y, Relative.Z};
	const bool bFellow = Fellowship.HasMember(Object.object_id);
	const bool bSameAllegiance = Description.MonarchId && Description.MonarchId == PlayerDescription.MonarchId;
	const bool bThreat = (Description.DescriptionFlags & PlayerDescription.DescriptionFlags &
		(PlayerKillerFlag | PlayerKillerLiteFlag)) != 0;
	if (bFellow && Fellowship.Profile)
	{
		Contact.shape = Fellowship.Profile->LeaderId == Object.object_id
			? AC_RADAR_SHAPE_FELLOWSHIP_LEADER : AC_RADAR_SHAPE_FELLOWSHIP;
	}
	else if (bSameAllegiance)
	{
		Contact.shape = AC_RADAR_SHAPE_ALLEGIANCE;
	}
	else
	{
		Contact.shape = bThreat ? AC_RADAR_SHAPE_THREAT : AC_RADAR_SHAPE_DEFAULT;
	}
	const FLinearColor Color = ResolveRadarColor(Description, bFellow);
	Contact.color_rgba[0] = Color.R;
	Contact.color_rgba[1] = Color.G;
	Contact.color_rgba[2] = Color.B;
	Contact.color_rgba[3] = Color.A;
	AcCopyNativeWireText(Description.Name.Text, Contact.name);
}

void FAcNativeRadarProjection::Finish() const
{
	if (FarCount == 0)
	{
		return;
	}
	FMemory::Memmove(&Radar.contacts[Radar.contact_count], &Radar.contacts[AC_BRIDGE_MAX_RADAR_CONTACTS - FarCount],
		FarCount * sizeof(AcRadarContact));
	Radar.contact_count += FarCount;
	FarCount = 0;
}
