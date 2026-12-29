#pragma once

#include "AcAuthoredPropPolicy.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

/**
 * A remastered fixture's light: what UAcSetupLightService writes over a setup's own light while the
 * fixture's remastered presentation is drawn (an authored lamp shown, a kit fire burning).
 *
 * Overworld lighting is never tuned in a room (#3768). The fixture's own traits -- colour, emitter
 * position, source size -- go with it wherever it stands. Room is tuning chosen in a room or a
 * dungeon (how far and how hard the light fills that space): it reaches a light at an interior
 * placement only, and an outdoor placement keeps the outdoor setup-light policy. Resolve is the one
 * place that rule is applied, so a profile cannot carry room tuning onto a street.
 */
namespace AcFixtureLight
{
	/** Tuning chosen in a room or dungeon. Zero range or falloff keeps the policy value. */
	struct FRoomTuning
	{
		float RangeM = 0.f;
		float FalloffExponent = 0.f;
		float IntensityScale = 1.f;
		/** Tuned in dungeons only: a building's room keeps the policy. */
		bool bDungeonOnly = false;
		/** Width of this fixture's pool relative to the standard dungeon falloff floor. */
		float DungeonPoolWidthScale = 1.f;
	};

	struct FProfile
	{
		/** Unset keeps the colour the native light (or another owner) gives it. */
		TOptional<FLinearColor> Colour;
		/** Relative to the light's parent; unset keeps the native emitter. */
		TOptional<FVector> EmitterLocation;
		/** The emitter's physical size, which sets how crisp the fixture's shadows are; 0 keeps the policy. */
		float SourceRadiusCm = 0.f;
		FRoomTuning Room;
		/** The authored colour already includes the dungeon flame grade. */
		bool bFinalFlameColour = false;
	};

	/** What a light takes from the setup-light policy at its placement when no profile applies. */
	struct FShape
	{
		float RangeM = 0.f;
		float FalloffExponent = 1.f;
		float SourceRadiusCm = 0.f;
		float IntensityScale = 1.f;
	};

	/** The light's shape under Profile (null: none applies) at its placement, the player in a dungeon or not. */
	inline FShape Resolve(const FProfile* Profile, bool bOutdoor, const FShape& Policy, bool bInDungeon = false)
	{
		FShape Result = Policy;
		if (!Profile) { return Result; }
		if (Profile->SourceRadiusCm > 0.f) { Result.SourceRadiusCm = Profile->SourceRadiusCm; }
		if (bOutdoor || (Profile->Room.bDungeonOnly && !bInDungeon)) { return Result; }
		const FRoomTuning& Room = Profile->Room;
		if (Room.RangeM > 0.f) { Result.RangeM = Room.RangeM; }
		if (Room.FalloffExponent > 0.f) { Result.FalloffExponent = Room.FalloffExponent; }
		Result.IntensityScale *= Room.IntensityScale;
		return Result;
	}

	/**
	 * The slot wall torch's light (UAcPrefabLightSlotComponent) in a dungeon: a pool on its own stretch
	 * of wall, 10 m at the default dungeon radius scale. At the policy's 7.5 m and flat falloff one torch
	 * washed a whole tunnel orange (#3873). A building's room keeps the policy.
	 */
	inline const FProfile& SlotWallTorch()
	{
		static const FProfile Torch{{}, {}, 0.f, {4.f, 2.f, 1.f, /*bDungeonOnly*/ true}};
		return Torch;
	}

	/** On a fixture actor: a chandelier the light slots hang from a medium or long chain (#4281), which burns warmer. */
	inline const FName WarmChandelierTag(TEXT("MattekarWarmChandelier"));
	/** On a fixture actor: a house lantern a light slot hangs on its own ironwork (#10175), which burns warmer. */
	inline const FName FixedLanternTag(TEXT("MattekarFixedLantern"));
	inline const FName BroadChandelierTag(TEXT("MattekarBroadChandelier"));
	/** On a fixture actor: the hillside house's lamp (0x020001BC in room 0x034E0011), whose light reaches 12 m (#7845). */
	inline const FName LongReachLampTag(TEXT("MattekarLongReachLamp"));
	/** On a setup light: the server has it lit (AC_OBJ_LIGHTS_ACTIVE, or a static placement's always-on light). A
	 *  presentation that shows a light the server left dark hands it back to this state (#4586). */
	inline const FName ServerLitTag(TEXT("MattekarServerLit"));

	/** The light of an authored lamp at this placement, applied while the lamp is shown; or null. bWarmChandelier:
	 *  the placement carries WarmChandelierTag; bBroadChandelier and bFixedLantern likewise. */
	inline const FProfile* FindLamp(uint32 SetupId, bool bInDungeon, bool bWarmChandelier = false, bool bBroadChandelier = false,
		bool bFixedLantern = false)
	{
		if (bFixedLantern && AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::WallLantern)
		{
			// An oil flame: retail's near-white light left grey stone looking cold beside a wall torch.
			static const FProfile FixedLantern{FLinearColor(FColor(255, 183, 110))};
			return &FixedLantern;
		}
		// Gharu'ndim pedestal lamp (#2985): the old vertex-light fill sat metres outside the post, so the
		// emitter moves into the glass with a pale cool flame. The softer, shorter pool was chosen in the
		// bazaar.
		static const FProfile GharundimLamp{FLinearColor(.82f, .9f, 1.f), FVector(0, 0, 119), 6.f, {4.5f, 2.f, .38f}};
		// Standing lantern: the small luminous core projects the cage onto nearby surfaces.
		// Colour and emitter belong to this profile; the prop retains its interior output filter.
		static const FProfile StandingLantern{FLinearColor(1.f, .48f, .16f), FVector(0, 0, 117), 1.f, {4.f, 2.5f, 1.f}};
		static const FProfile DungeonStandingLantern = []
		{
			FProfile Result = StandingLantern;
			// The setup service applies the dungeon radius scale afterward: 2.4 m * 2.5 = 6 m.
			Result.Room = {2.4f, 2.f, 1.9f, /*bDungeonOnly*/ true};
			return Result;
		}();
		// Cooking stove (#3665): its coals glow whether or not the game lights a fire in it, so its
		// light is the coals' wherever the authored stove is drawn: the brazier's amber, broad and
		// soft, lifted from just over the loaf (where it blew the crust out) to well above the pot,
		// and pooled round the stove rather than filling the room.
		static const FProfile CookingStove{FLinearColor(1.f, .45f, .18f), FVector(0, 0, 135), 30.f, {5.f, 1.6f, .6f}};
		// Hexagonal iron chandelier in a dungeon. Retail hangs its light 1.3 m under the fixture, a weak
		// room-wide fill. Once dungeon lights pool (ac.DungeonLightFalloffExponent) the ring, its flames
		// and the ceiling sat at the edge of their own light and the fixture read dead, so the light
		// moves up among the six flames, as broad as their ring and about as strong as a standing
		// candle's. Building rooms were lit to taste with the native light and keep it.
		static const FProfile DungeonHexChandelier{{}, FVector(0, 0, 58), 40.f, {0.f, 0.f, 2.5f, /*bDungeonOnly*/ true}};
		// A slot's chandelier on a medium or long chain (#4281): the same light in an amber, sRGB (255, 185, 85).
		// Retail's (255, 222, 0) has no blue, and two of them turned the Drudge Hideout hall's plank ceiling and
		// floor lemon yellow-green; amber read as the concept does. The colour goes with the fixture; the
		// pooling stays a dungeon's.
		static const FProfile WarmHexChandelier = []
		{
			FProfile Result = DungeonHexChandelier;
			Result.Colour = FLinearColor(FColor(255, 185, 85));
			return Result;
		}();
		// Olthoi hive dripstone (#4275): its green comes out of one worm bore, so the emitter moves from
		// under the retail crystal's tip to just outside that bore's mouth (inside it, the bore walls blew out
		// into a flat green gem) and the light pools short and soft, about as far as the tunnel's lilacs,
		// rather than flooding the crossing (18.75 m under the plain policy).
		static const FProfile HiveDripstoneHanging{{}, FVector(1.3, 19.5, 88.4), 3.f, {1.8f, 2.f, .5f, /*bDungeonOnly*/ true}};
		static const FProfile HiveDripstoneStanding{{}, FVector(-3.4, 28.1, 42.3), 3.f, {1.6f, 2.f, .45f, /*bDungeonOnly*/ true}};
		if (SetupId == 0x0200071A)
		{
			return bInDungeon ? &DungeonStandingLantern : &StandingLantern;
		}
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::Chandelier)
		{
			if (bInDungeon && bBroadChandelier)
			{
				// Broad pools reach the floor between the four arms of a timber-pier hall.
				static const FProfile Broad{FLinearColor(FColor(255, 183, 110)), FVector(0, 0, 58), 40.f,
					{11.2f, 0.f, 2.5f, true}, true};
				return &Broad;
			}
			return bWarmChandelier ? &WarmHexChandelier : bInDungeon ? &DungeonHexChandelier : nullptr;
		}
		// The Viamontian street lamp: the violet blue of its leaded glass, in place of retail's cyan.
		static const FProfile ViamontianStreetLamp{FLinearColor(.36f, .42f, 1.f)};
		if (AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::ViamontianStreetLamp) { return &ViamontianStreetLamp; }
		return SetupId == 0x02000719 ? &GharundimLamp :
			SetupId == 0x02000351 ? &CookingStove :
			SetupId == 0x0200098A ? &HiveDripstoneHanging :
			SetupId == 0x02000988 ? &HiveDripstoneStanding : nullptr;
	}
}
