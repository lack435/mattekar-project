#include "MattekarModernBehaviours.h"

#include "AcHudVisibility.h"
#include "MattekarPlayerSettings.h"

#include "Misc/ConfigCacheIni.h"

static const TArray<FMattekarModernBehaviour>& ShippedBehaviours()
{
	// ADR 0060: add a behaviour here once its modern mode works, with its settings catalog row. The description is
	// player-facing: one short, plain sentence saying what a ticked box does; a switch that changes the simulation says
	// plainly what it changes. The section intro already says that Original View keeps the original behaviour. For
	// example:
	// {TEXT("gameplay.modern.creature_approach"), TEXT("CreatureApproach"),
	//  NSLOCTEXT("MattekarSettings", "ModernCreatureApproach", "Creature Approach"),
	//  NSLOCTEXT("MattekarSettings", "ModernCreatureApproachDescription",
	//      "Creatures walk up to you instead of ...")},
	static const TArray<FMattekarModernBehaviour> Behaviours{
		{TEXT("gameplay.modern.local_player_smoothing"), TEXT("LocalPlayerSmoothing"),
			NSLOCTEXT("MattekarSettings", "ModernLocalPlayerSmoothing", "Smooth Own Movement"),
			NSLOCTEXT("MattekarSettings", "ModernLocalPlayerSmoothingDescription",
				"Your character's movement, jumps and falls are smoothed over a short time.")},
		{TEXT("gameplay.modern.landing_ease"), TEXT("LandingEase"),
			NSLOCTEXT("MattekarSettings", "ModernLandingEase", "Ease Landings"),
			NSLOCTEXT("MattekarSettings", "ModernLandingEaseDescription",
				"Smooths landings, especially from larger distances.")},
		{TEXT("gameplay.modern.sticky_melee_ease"), TEXT("StickyMeleeEase"),
			NSLOCTEXT("MattekarSettings", "ModernStickyMeleeEase", "Smooth Melee Turns"),
			NSLOCTEXT("MattekarSettings", "ModernStickyMeleeEaseDescription",
				"Your character turns smoothly to face a melee target.")},
		{TEXT("gameplay.modern.firm_melee_stops"), TEXT("FirmMeleeStops"),
			NSLOCTEXT("MattekarSettings", "ModernFirmMeleeStops", "Firm Melee Stops"),
			NSLOCTEXT("MattekarSettings", "ModernFirmMeleeStopsDescription",
				"Your character stops where it reaches a melee target instead of sliding past it.")},
		{TEXT("gameplay.modern.remote_motion"), TEXT("RemoteMotion"),
			NSLOCTEXT("MattekarSettings", "ModernRemoteMotion", "Smooth Creature Movement"),
			NSLOCTEXT("MattekarSettings", "ModernRemoteMotionDescription",
				"Creatures and other players move smoothly instead of jumping back into place.")},
		{TEXT("gameplay.modern.server_path"), TEXT("ServerPath"),
			NSLOCTEXT("MattekarSettings", "ModernServerPath", "Accurate Creature Paths"),
			NSLOCTEXT("MattekarSettings", "ModernServerPathDescription",
				"Creatures follow their true path instead of veering off and jumping back.")},
		{TEXT("gameplay.modern.creature_separation"), TEXT("CreatureSeparation"),
			NSLOCTEXT("MattekarSettings", "ModernCreatureSeparation", "Creatures Crowd Softly"),
			NSLOCTEXT("MattekarSettings", "ModernCreatureSeparationDescription",
				"Crowding creatures slide past each other instead of bumping.")},
		{TEXT("gameplay.modern.remote_running_jump"), TEXT("RemoteRunningJump"),
			NSLOCTEXT("MattekarSettings", "ModernRemoteRunningJump", "Smooth Other Players' Running Jumps"),
			NSLOCTEXT("MattekarSettings", "ModernRemoteRunningJumpDescription",
				"Other players keep running after a running jump.")},
	};
	return Behaviours;
}

static const TArray<FMattekarModernBehaviour>* GRegistryOverride = nullptr;

TConstArrayView<FMattekarModernBehaviour> MattekarModernBehaviours::Registered()
{
	return GRegistryOverride ? *GRegistryOverride : ShippedBehaviours();
}

const FMattekarModernBehaviour* MattekarModernBehaviours::Find(FName Id)
{
	for (const FMattekarModernBehaviour& Behaviour : Registered())
	{
		if (Behaviour.Id == Id)
		{
			return &Behaviour;
		}
	}
	return nullptr;
}

EMattekarModernMode MattekarModernBehaviours::Resolve(bool bTicked, bool bOriginalView)
{
	return bTicked && !bOriginalView ? EMattekarModernMode::Modern : EMattekarModernMode::Faithful;
}

bool MattekarModernBehaviours::IsTicked(const FMattekarModernSettings& Settings, FName Id)
{
	const bool* bTicked = Settings.Find(Id);
	return !bTicked || *bTicked;
}

EMattekarModernMode MattekarModernBehaviours::GetMode(FName Id, const UWorld* World)
{
	if (!Find(Id))
	{
		return EMattekarModernMode::Faithful;
	}
	return Resolve(IsTicked(UMattekarPlayerSettings::Get()->GetModernSettings(), Id),
		AcHudVisibility::IsOriginalViewPresented(World));
}

FSimpleMulticastDelegate& MattekarModernBehaviours::OnSettingsChanged()
{
	static FSimpleMulticastDelegate Delegate;
	return Delegate;
}

bool MattekarModernBehaviours::SettingsEqual(const FMattekarModernSettings& Left, const FMattekarModernSettings& Right)
{
	for (const FMattekarModernBehaviour& Behaviour : Registered())
	{
		if (IsTicked(Left, Behaviour.Id) != IsTicked(Right, Behaviour.Id))
		{
			return false;
		}
	}
	return true;
}

FString MattekarModernBehaviours::ConfigKey(const FMattekarModernBehaviour& Behaviour)
{
	return FString::Printf(TEXT("Modern.%s"), Behaviour.Key);
}

/** A stored value: True or False, or one of the three-way values the switches stored before they were boxes. */
static bool ParseStored(const FString& Value, bool& bOutTicked, bool& bOutCurrent)
{
	const FString Trimmed = Value.TrimStartAndEnd();
	struct FStoredValue
	{
		const TCHAR* Text;
		bool bTicked;
		bool bCurrent;
	};
	static const FStoredValue Values[] = {{TEXT("True"), true, true}, {TEXT("False"), false, true},
		{TEXT("Auto"), true, false}, {TEXT("Modern"), true, false}, {TEXT("Faithful"), false, false}};
	for (const FStoredValue& Stored : Values)
	{
		if (Trimmed.Equals(Stored.Text, ESearchCase::IgnoreCase))
		{
			bOutTicked = Stored.bTicked;
			bOutCurrent = Stored.bCurrent;
			return true;
		}
	}
	return false;
}

FMattekarModernSettings MattekarModernBehaviours::ReadFromConfig(const FConfigFile& Config, const TCHAR* Section,
	TConstArrayView<FMattekarModernBehaviour> Behaviours, bool& bOutRepaired)
{
	bOutRepaired = false;
	FMattekarModernSettings Settings;
	for (const FMattekarModernBehaviour& Behaviour : Behaviours)
	{
		bool bTicked = true;
		FString Value;
		if (Config.GetString(Section, *ConfigKey(Behaviour), Value))
		{
			bool bCurrent = false;
			if (!ParseStored(Value, bTicked, bCurrent))
			{
				bTicked = true;
			}
			bOutRepaired |= !bCurrent;
		}
		Settings.Add(Behaviour.Id, bTicked);
	}
	return Settings;
}

void MattekarModernBehaviours::WriteToConfig(FConfigFile& Config, const TCHAR* Section,
	TConstArrayView<FMattekarModernBehaviour> Behaviours, const FMattekarModernSettings& Settings)
{
	for (const FMattekarModernBehaviour& Behaviour : Behaviours)
	{
		Config.SetString(Section, *ConfigKey(Behaviour), IsTicked(Settings, Behaviour.Id) ? TEXT("True") : TEXT("False"));
	}
}

#if WITH_DEV_AUTOMATION_TESTS
MattekarModernBehaviours::FScopedRegistryForTest::FScopedRegistryForTest(TArray<FMattekarModernBehaviour> InBehaviours)
	: Behaviours(MoveTemp(InBehaviours))
	, Previous(GRegistryOverride)
{
	GRegistryOverride = &Behaviours;
}

MattekarModernBehaviours::FScopedRegistryForTest::~FScopedRegistryForTest()
{
	GRegistryOverride = Previous;
}
#endif
