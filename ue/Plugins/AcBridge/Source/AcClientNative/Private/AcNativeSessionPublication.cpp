#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"

#include "AcNativeNearby.h"
#include "AcCore/AcCastingGameplay.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatDownloadMessages.h"
#include "AcCore/AcItemNames.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcRetailRenderPreferences.h"
#include "AcCore/AcSphereTransition.h"
#include "AcCore/AcVendorTradeGameplay.h"
#include "AcCoreInventoryProjection.h"
#include "AcNativeObjectAppearance.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcNativeSpellbook.h"
#include "AcNativeSelectionIndicator.h"
#include "AcNativeWireText.h"
#include "AcNativeWorldFrame.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include <algorithm>

#include <atomic>

#if !UE_BUILD_SHIPPING
#include "HAL/IConsoleManager.h"
#endif

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
#include "inventory_player_traits_policy.h"
THIRD_PARTY_INCLUDES_END

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarNativeCaptureDayGroup(
	TEXT("ac.Native.CaptureDayGroup"), -1,
	TEXT("Hold native Dereth presentation at a day group from 0 to 19. -1 follows the server calendar."));

static TAutoConsoleVariable<float> CVarNativeCaptureDayPhase(
	TEXT("ac.Native.CaptureDayPhase"), -1.0f,
	TEXT("Hold native Dereth presentation at a day fraction in [0, 1). -1 follows the server clock."));
#endif

void FAcNativeSessionWorker::ConfigureOriginalViewTextureDetail(uint32 ProductId)
{
	// Retail opens HiFi during DAT interrogation only if the server offers its product bit.
	AcCore::FDatContainer HiFi;
	const bool bHiFiAvailable = (ProductId & AcCore::DddHiFiProductFlag) != 0
		&& HiFi.Open(*FPaths::Combine(DatDirectory, TEXT("client_highres.dat")));
	const FString PreferencesPath = FPaths::Combine(FPlatformProcess::UserDir(), TEXT("Asheron's Call"),
		TEXT("UserPreferences.ini"));
	const bool bStandard = AcCore::PreferStandardObjectTextures(*PreferencesPath, bHiFiAvailable);
	FScopeLock Lock(&UpdateMutex);
	bPreferStandardObjectTextures = bStandard;
}

bool FAcNativeSessionWorker::Poll(FAcNativeSessionUpdate& InOutUpdate) const
{
	FScopeLock Lock(&UpdateMutex);
	// WorldInfo can arrive after a roster mutation is queued against the current revision.
	if (Update.Revision == InOutUpdate.Revision && Update.WorldName == InOutUpdate.WorldName)
	{
		return false;
	}
	InOutUpdate = Update;
	return true;
}

bool FAcNativeSessionWorker::CopyNearby(uint32& InOutSerial, TArray<FAcNativeNearbyObject>& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	// Serial 0 or !bNearbyValid: this session has no current list for this place (never hand out a pre-portal snapshot).
	if (!bNearbyValid || NearbySerial == 0 || NearbySerial == InOutSerial)
	{
		return false;
	}
	InOutSerial = NearbySerial;
	Out = NearbySnapshot;
	return true;
}

bool FAcNativeSessionWorker::IsCurrentWorldEntry(uint64 WorldEntrySequence) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && Update.WorldEntrySequence == WorldEntrySequence;
}

bool FAcNativeSessionWorker::CopyWorldFrame(uint64 WorldEntrySequence, AcBridgeFrame& Out, uint16& OutTeleportStamp,
	AcNameplateFrame* OutNameplates, FAcNativeOriginalViewFrame* OutOriginalView, AcTranslucencyFrame* OutTranslucency,
	AcAttachmentFrame* OutAttachments, AcAnimationPartFrame* OutParts, uint32* OutSoundSequence) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AcNativeFrame_Copy);
	TOptional<FScopeLock> Lock;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcNativeFrame_WaitLock);
		Lock.Emplace(&UpdateMutex);
	}
	if (OutSoundSequence)
	{
		// The sounds this copy of the session's state holds: those observed before it, under the same lock (#5819).
		*OutSoundSequence = SoundEvents.seq;
	}
	EAcNativeFrameGate Gate = EAcNativeFrameGate::SessionPhase;
	const bool bTrackingEntry = Startup.IsTrackingEntry();
	if (OutTranslucency)
	{
		OutTranslucency->count = 0;
		OutTranslucency->flags = 0;
	}
	if (OutParts)
	{
		OutParts->object_count = 0;
		OutParts->pose_count = 0;
	}
	const bool bReady = Update.Phase == EAcNativeSessionPhase::InWorld &&
		Update.WorldEntrySequence == WorldEntrySequence &&
		AcBuildNativeWorldFrame(WorldState, Update.ActiveCharacterId, Out, OutTeleportStamp, &MovementSnapshot,
			&RemoteMovementSnapshot, {SelectedObjectId, IsPlayerOptionEnabled(AC_PLAYER_OPTION_COORDINATES_ON_RADAR),
				CompassRadarRange.load()},
			bTrackingEntry ? &Gate : nullptr, OutTranslucency, &AttachmentSnapshot, OutAttachments, OutParts);
	if (!bReady && OutAttachments)
	{
		*OutAttachments = {};
	}
	if (bReady)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcNativeFrame_Appearance);
		WorldAppearance.Apply(WorldState, DatDirectory, Out, OutOriginalView ? &OutOriginalView->Palettes : nullptr);
	}

	bCaptureOriginalViewRooms = OutOriginalView && OutOriginalView->bIncludeOriginalView;
	if (OutOriginalView)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcNativeFrame_ViewObjects);
		OutOriginalView->Fog = {};
		OutOriginalView->Environment.Reset();
		OutOriginalView->Appearance.Reset();
		OutOriginalView->ShadowRooms.Reset();
		OutOriginalView->ParticleSequence = ParticleEvents.GetSequence();
		OutOriginalView->TeleportParticleSequence = TeleportParticleSequence;
		OutOriginalView->PlayerPhysicsSeconds = bReady ? MovementSnapshotSeconds : 0.0;
		OutOriginalView->PlayerStickyTargetId = bReady ? MovementSnapshot.StickyTargetId : 0;
		OutOriginalView->Viewer = bReady ? PublishedViewer : TOptional<FAcNativeViewerPose>();
		OutOriginalView->ObjectInstances.Reset();
		OutOriginalView->RemoteLandings.Reset();
		OutOriginalView->DyingCreatures.Reset();
		OutOriginalView->HiddenCorpses.Reset();
		const auto& Objects = WorldState.GetObjects();
		for (uint32 Index = 0; bReady && Index < Out.header.object_count; ++Index)
		{
			const uint32 ObjectId = Out.objects[Index].object_id;
			const AcCore::FShadowObject& Known = Objects.at(ObjectId);
			const AcCore::FCreateObject& Object = Known.Description;
			OutOriginalView->ObjectInstances.Add(ObjectId, Object.Physics.Timestamps[8]);
			// Other players by their weenie's PLAYER description flag (AC_OBJ_IS_PLAYER marks only the local player).
			constexpr uint32 PlayerDescriptionFlag = 0x08u;
			if (ObjectId != Update.ActiveCharacterId && (Object.Weenie.DescriptionFlags & PlayerDescriptionFlag) != 0)
			{
				const AcCore::FRemoteMovementSnapshot* Remote =
					AcFindNativeRemotePrediction(&RemoteMovementSnapshot, ObjectId, Object.Physics.Timestamps[8]);
				if (Remote && Remote->Movement && !Remote->bPlacementParked)
				{
					// AC world metres to UE centimetres, C = (x, -y, z) x 100.
					FAcNativeRemoteLandingSample& Landing = OutOriginalView->RemoteLandings.Add(ObjectId,
						{Remote->Instance, Remote->TeleportStamp, Remote->GroundPositionStamp, Remote->MotionStamp,
							Remote->Movement->Style, Remote->Movement->Forward.Command, Remote->bGrounded,
							FVector(100.0 * Remote->Velocity.X, -100.0 * Remote->Velocity.Y,
								100.0 * Remote->VerticalVelocity)});
					// The retail ground speeds of RunForward and WalkForward at rate 1, in centimetres per second.
					const AcCore::FMotionCommandRate& Forward = Remote->Movement->Forward;
					Landing.ForwardSpeed = Forward.Command == AcCore::MotionCommand::RunForward ? 400.0 * Forward.Rate
						: Forward.Command == AcCore::MotionCommand::WalkForward ? 312.0 * Forward.Rate : 0.0;
					if (const std::optional<AcCore::FVector3>& ToServer = Remote->GroundServerOffset)
					{
						Landing.GroundServerOffset = FVector(100.0 * ToServer->X, -100.0 * ToServer->Y, 100.0 * ToServer->Z);
					}
				}
			}
			const AcCore::FObjDesc& Appearance = Object.Appearance;
			if (const FOriginalViewRoomRegistration* Registration = bCaptureOriginalViewRooms
					? OriginalViewRoomRegistrations.Find(ObjectId) : nullptr;
				Registration && Registration->PoseCell == Out.objects[Index].cell_id &&
				Registration->Instance == Object.Physics.Timestamps[8])
			{
				OutOriginalView->ShadowRooms.Add(ObjectId, Registration->Rooms);
			}
			const bool bOtherAppearance = OutOriginalView->bIncludeOriginalView &&
				(Appearance.PaletteId || !Appearance.Subpalettes.empty() ||
					!Appearance.AnimationPartChanges.empty() || Object.Physics.Translucency != 0.0f);
			if (!Appearance.TextureChanges.empty() || bOtherAppearance)
			{
				FAcNativeOriginalViewAppearance& Published = OutOriginalView->Appearance.Add(ObjectId);
				Published.Textures = WorldAppearance.AppliedTextureChanges(Known, DatDirectory);
				if (bOtherAppearance)
				{
					Published.Palette = Appearance.PaletteId;
					Published.Translucency = Object.Physics.Translucency;
					Published.Subpalettes = Appearance.Subpalettes;
					Published.Parts = Appearance.AnimationPartChanges;
				}
			}
		}
		if (bReady)
		{
			// Both renderers use the animation hook's per-part draw values. Keep them paired
			// with the object instance regardless of the active view.
			for (const AcCore::FRemoteMovementSnapshot& Remote : RemoteMovementSnapshot)
			{
				if (Remote.Translucency.DrawOverrides.empty())
				{
					continue;
				}
				const uint16* Instance = OutOriginalView->ObjectInstances.Find(Remote.ObjectId);
				if (Instance && *Instance == Remote.Instance)
				{
					OutOriginalView->Appearance.FindOrAdd(Remote.ObjectId).PartTranslucency =
						Remote.Translucency.DrawOverrides;
				}
			}
			CreatureDeath.Publish(WorldState, RemoteMovementSnapshot, FPlatformTime::Seconds(), *OutOriginalView);
		}
	}
	if (bReady && ServerClockOffset)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcNativeFrame_Lighting);
		const double GameTime = FPlatformTime::Seconds() + *ServerClockOffset;
		// The server pose can publish before movement resolves the cell's SeenOutside flag.
		// Treat that EnvCell as enclosed until it is confirmed open to the landscape.
		const bool bEnclosed = MovementSnapshot.ObjectId == Out.header.player_object_id
			? MovementSnapshot.bInEnclosedCell : (Out.objects[0].cell_id & 0xFFFFu) >= 0x100u;
		std::optional<AcCore::FRegionDayPhase> DayPhase = RegionLighting.FindDayPhase(GameTime);
#if !UE_BUILD_SHIPPING
		if (DayPhase && RegionLighting.GetDayGroupCount() == AcDerethWeatherDayGroupCount)
		{
			const int32 HeldGroup = CVarNativeCaptureDayGroup.GetValueOnAnyThread();
			const float HeldPhase = CVarNativeCaptureDayPhase.GetValueOnAnyThread();
			if (HeldGroup >= 0 && static_cast<uint32>(HeldGroup) < AcDerethWeatherDayGroupCount)
			{
				DayPhase->DayGroup = static_cast<uint32>(HeldGroup);
			}
			if (HeldPhase >= 0.0f && HeldPhase < 1.0f)
			{
				DayPhase->Phase = HeldPhase;
			}
		}
#endif
		// Retail's /day samples the current group's noon lighting. The sky and weather keep their live phase.
		const bool bPersistentAtDay = IsPlayerOptionEnabled(AcCore::PersistentAtDayOptionId);
		if (const std::optional<AcCore::FRegionLightingSample> Sample = DayPhase
			? RegionLighting.Sample({DayPhase->DayGroup, bPersistentAtDay ? 0.5f : DayPhase->Phase}, bEnclosed)
			: std::nullopt)
		{
			AcLighting& Lighting = Out.header.lighting;
			Lighting.game_time = GameTime;
			Lighting.sun_direction = {Sample->SunDirection[0], Sample->SunDirection[1], Sample->SunDirection[2]};
			Lighting.sun_color = Sample->SunColor;
			Lighting.ambient_color = Sample->AmbientColor;
			Lighting.ambient_level = Sample->AmbientLevel;
			Lighting.ambient_source_color = Sample->AmbientSourceColor;
			Lighting.flags = AC_LIGHTING_STATE_VALID | AC_LIGHTING_AMBIENT_VALID;
			AcCore::FRegionLightingSample EnvironmentLight = *Sample;
			if (!bEnclosed)
			{
				// Retail refreshes the landscape's light and fog only while the landscape is loaded.
				EnvironmentOverride.Advance(FPlatformTime::Seconds(), RegionLighting.GetSkyPeriodSeconds(),
					RegionLighting.GetLightPeriodSeconds(), RegionLighting.SampleFog(*DayPhase).has_value());
				EnvironmentOverride.ApplyAmbient(EnvironmentLight);
			}
			const AcCore::FRegionFogSample DeviceFog = RegionLighting.SampleDeviceFog(*DayPhase, bEnclosed,
				&EnvironmentOverride);
			if (OutOriginalView)
			{
				OutOriginalView->Fog = {DeviceFog.NearMeters, DeviceFog.FarMeters, DeviceFog.Color,
					AC_ORIGINAL_VIEW_ENTITY_FOG_VALID | AC_ORIGINAL_VIEW_ENTITY_FOG_ENABLED};
				if (EnvironmentOverride.HasEffect())
				{
					OutOriginalView->Environment = FAcNativeEnvironment{EnvironmentLight.AmbientColor,
						EnvironmentLight.AmbientSourceColor, EnvironmentLight.AmbientLevel, DeviceFog.NearMeters,
						DeviceFog.FarMeters, DeviceFog.Color, EnvironmentOverride.IsActive()};
				}
			}
			Out.sky.day_fraction = DayPhase->Phase;
			Out.sky.flags = AC_SKY_DAY_FRACTION_VALID;
			if (RegionLighting.SampleSkyRows(*DayPhase, SkyRows))
			{
				std::array<AcCore::FCelestialBody, AC_BRIDGE_MAX_CELESTIAL_BODIES> Bodies{};
				const size_t Count = AcCore::SelectCelestialBodies(SkyRows, Bodies.data(), Bodies.size());
				for (size_t Index = 0; Index < Count; ++Index)
				{
					const AcCore::FCelestialBody& Body = Bodies[Index];
					Out.sky.bodies[Index] = {Body.GfxId, Body.Heading, Body.Arc, Body.Transparency};
				}
				Out.sky.body_count = static_cast<uint32_t>(Count);
				Out.sky.flags |= AC_SKY_VALID;
				const uint32 Signature = AcCore::CelestialVisibleSignature(Bodies.data(), Count);
				if (Signature != SkySignature)
				{
					SkySignature = Signature;
					SkyEpoch = SkyEpoch == MAX_uint32 ? 1u : SkyEpoch + 1u;
				}
			}

			if (RegionLighting.GetDayGroupCount() == AcDerethWeatherDayGroupCount)
			{
				const bool bEnabled = !IsPlayerOptionEnabled(AC_PLAYER_OPTION_DISABLE_MOST_WEATHER_EFFECTS);
				const bool bRain = bEnabled && AcIsStormCapableDayGroup(DayPhase->DayGroup) &&
					RegionLighting.HasVisibleWeatherSource(*DayPhase, AcIsVisibleRetailRain);
				Out.weather = WeatherPublication.Publish(DayPhase->DayGroup, bEnabled, bRain);
			}
		}
	}
	if (bReady)
	{
		if (bPreferStandardObjectTextures)
		{
			Out.header.flags |= AC_FRAME_STANDARD_OBJECT_TEXTURES;
		}
		// The epoch persists through a frame without a sample, as the retail bridge's does.
		Out.sky.sky_epoch = SkyEpoch;
	}
	if (OutNameplates)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcNativeFrame_Nameplates);
		// Built from the same descriptions under the same lock; out of world the roster is empty and invalid.
		if (bReady)
		{
			AcBuildNativeNameplates(WorldState, Out, *OutNameplates);
		}
		else
		{
			const uint64 FrameIndex = OutNameplates->frame_index;
			*OutNameplates = {};
			OutNameplates->frame_index = FrameIndex;
		}
	}
	if (bNearbyRequested.exchange(false))
	{
		// Built from this frame's places and the same descriptions, under the same lock (#8743).
		if (bReady)
		{
			AcBuildNativeNearby(WorldState, Out, NearbySnapshot);
			bNearbyValid = true;
			if (++NearbySerial == 0)
			{
				++NearbySerial;
			}
		}
		else
		{
			NearbySnapshot.Reset();
			bNearbyValid = false;
		}
	}
	if (bTrackingEntry)
	{
		Startup.ObserveFrameGate(Gate);
	}
	if (bReady)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcNativeFrame_Project);
		PlacementSamples.Project(WorldState, Out, static_cast<uint64>(FPlatformTime::Seconds() * 1000.0));
	}
	else
	{
		PlacementSamples.Reset();
	}
	return bReady;
}

void FAcNativeSessionWorker::PublishOriginalViewRoomRegistrations()
{
	OriginalViewRoomRegistrations.Reset();
	if (!bCaptureOriginalViewRooms)
	{
		return;
	}
	for (const auto& [Id, Object] : WorldState.GetObjects())
	{
		const AcCore::FPhysicsDesc& Physics = Object.Description.Physics;
		std::vector<uint32> PlayerCells;
		AcCore::FObjectShadowCells Shadows{};
		if (Id == MovementSnapshot.ObjectId)
		{
			// Prediction keeps the local player out of its own collision registry.
			PlayerCells = PlayerMovement.FindShadowCells(Physics.SetupId, Physics.Timestamps[8]);
			Shadows = {MovementSnapshot.Position.CellId, Physics.Timestamps[8], &PlayerCells};
		}
		else
		{
			Shadows = RemoteMovement.FindObjectShadowCells(Id);
		}
		if (!Shadows.Cells || Shadows.Instance != Physics.Timestamps[8] ||
			std::none_of(Shadows.Cells->begin(), Shadows.Cells->end(),
				[](uint32 Cell) { return (Cell & 0xffffu) >= 0x100u; }))
		{
			continue;
		}
		FOriginalViewRoomRegistration& Registration = OriginalViewRoomRegistrations.Add(Id);
		Registration.PoseCell = Shadows.PoseCell;
		Registration.Instance = Shadows.Instance;
		for (uint32 Cell : *Shadows.Cells)
		{
			// The shared draw traversal identifies its unbounded outdoor pass as cell zero.
			Registration.Rooms.AddUnique((Cell & 0xffffu) < 0x100u ? 0 : Cell);
		}
	}
}

void FAcNativeSession::ObservePublishedFrame(uint32 Epoch)
{
	Worker->ObservePublishedFrame(Epoch);
}

bool FAcNativeSessionWorker::CopySpellbook(uint32& InOutRevision, FAcNativeSpellbook& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = WorldState.GetQualities();
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !bSpellDatReady || !Qualities ||
		MagicRevision == InOutRevision)
	{
		return false;
	}
	Out = {};
	Out.PlayerId = WorldState.GetPlayerId();
	TSet<uint32> SpellIds;
	for (const auto& [Id, Spell] : Qualities->Spellbook.Entries)
	{
		const auto Definition = SpellDat.Spells.find(Id);
		if (Definition != SpellDat.Spells.end())
		{
			Out.Spells.Add({Id, Definition->second});
			SpellIds.Add(Id);
		}
	}

	// Take remaining time at the read so the Magic model can count down on its own clock.
	const double Now = FPlatformTime::Seconds();
	for (const AcCore::FActiveEnchantment& Active : WorldState.GetEnchantmentRegistry().GetEffects())
	{
		const AcCore::FPlayerDescriptionEnchantment& Record = Active.Record;
		const uint32 SpellId = Record.EnchantmentId & 0xffffu;
		const auto Definition = SpellDat.Spells.find(SpellId);
		const bool bSustained = Record.Duration == -1.0;
		if (!SpellId || Definition == SpellDat.Spells.end() || !FMath::IsFinite(Record.StatModifierValue) ||
			!FMath::IsFinite(Active.StartTime) || !FMath::IsFinite(Record.Duration) ||
			(!bSustained && (Record.Duration < 0.0 || Record.Duration > TNumericLimits<float>::Max())))
		{
			continue;
		}
		const double Remaining = bSustained ? 0.0 : Active.StartTime + Record.Duration - Now;
		if (!FMath::IsFinite(Remaining))
		{
			continue;
		}
		AcMagicEffect Effect{};
		Effect.raw_enchantment_id = Record.EnchantmentId;
		Effect.spell_id = SpellId;
		Effect.spell_set_id = Record.SpellSetId.value_or(0u);
		Effect.source_iid = Record.CasterId;
		Effect.category = Record.SpellCategory;
		Effect.power_level = Record.PowerLevel;
		Effect.stat_type = Record.StatModifierType;
		Effect.stat_key = Record.StatModifierKey;
		Effect.stat_value = Record.StatModifierValue;
		Effect.flags = (Definition->second.Flags & 0x04u) != 0u ? AC_MAGIC_EFFECT_HELPFUL : AC_MAGIC_EFFECT_HARMFUL;
		if (bSustained)
		{
			Effect.flags |= AC_MAGIC_EFFECT_SOURCE_SUSTAINED;
		}
		else
		{
			Effect.flags |= AC_MAGIC_EFFECT_TIMING_VALID;
			Effect.duration_seconds = static_cast<float>(Record.Duration);
			Effect.remaining_seconds = static_cast<float>(FMath::Clamp(Remaining, 0.0, Record.Duration));
		}
		Out.Effects.Add(Effect);
		bool bAlreadyAdded = false;
		SpellIds.Add(SpellId, &bAlreadyAdded);
		if (!bAlreadyAdded)
		{
			Out.Spells.Add({SpellId, Definition->second, false});
		}
	}
	InOutRevision = MagicRevision;
	return true;
}

bool FAcNativeSessionWorker::FindSpellDefinition(uint32 SpellId, AcCore::FSpellBase& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	// The phase first: it orders the table's load before this read (SpellDat).
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !bSpellDatReady)
	{
		return false;
	}
	const auto Definition = SpellDat.Spells.find(SpellId);
	if (Definition == SpellDat.Spells.end())
	{
		return false;
	}
	Out = Definition->second;
	return true;
}

bool FAcNativeSessionWorker::ReadSelection(uint32& InOutRevision, uint32& OutObjectId, FString& OutName,
	AcSelectionUse& OutUse, bool& bOutHealthValid, float& OutHealthFraction, AcSelectionMana& OutMana,
	uint32& OutCastFlags) const
{
	FScopeLock Lock(&UpdateMutex);
	if (InOutRevision == SelectionRevision)
	{
		return false;
	}
	OutObjectId = SelectedObjectId;
	OutName.Reset();
	OutUse = {};
	bOutHealthValid = false;
	OutHealthFraction = 0.0f;
	OutMana = {};
	OutCastFlags = 0;
	const FAcNativeSelectionVitalState& Vitals = SelectionQueries.GetState();
	if (SelectedObjectId && Vitals.ObjectId == SelectedObjectId)
	{
		bOutHealthValid = Vitals.bHealthValid;
		OutHealthFraction = Vitals.HealthFraction;
		if (Vitals.bManaValid)
		{
			OutMana = {AC_SEL_MANA_VALID, SelectedObjectId, Vitals.ManaFraction, 0};
		}
	}
	if (const AcCore::FPublicWeenieDesc* Description = FindSelectionDescriptionLocked(SelectedObjectId))
	{
		const std::string Name = AcCore::FormatItemDisplayName(*Description);
		OutName = AcDecodeNativeWireText(Name);
		OutUse = {1u, Description->ItemType, Description->Useability, Description->CombatUse};
		if (const std::optional<AcCore::FSpellTargetFacts> Target = AcCore::FindSpellTarget(WorldState, SelectedObjectId))
		{
			OutCastFlags = (Target->bStacked ? AC_SEL_CAST_STACKED : 0u) |
				(Target->bPlayerOrAttackable ? AC_SEL_CAST_PLAYER_OR_ATTACKABLE : 0u) |
				(Target->bPet ? AC_SEL_CAST_PET : 0u);
		}
	}
	InOutRevision = SelectionRevision;
	return true;
}

void FAcNativeSessionWorker::TickSelectionIndicator()
{
	// Revisions never repeat within the process, so a reader's last one from an earlier session
	// cannot match a new session's first.
	static std::atomic<uint32> NextRevision{0};
	uint32 Selected = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		Selected = SelectedObjectId;
	}
	const AcSelectionIndicator Next = AcBuildNativeSelectionIndicator(WorldState, Selected,
		IsPlayerOptionEnabled(AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR),
		[this](uint32 SetupId) { return PlayerMovement.FindSelectionSphere(SetupId); });
	FScopeLock Lock(&UpdateMutex);
	if (!SelectionIndicatorRevision || FMemory::Memcmp(&Next, &PublishedSelectionIndicator, sizeof(Next)) != 0)
	{
		PublishedSelectionIndicator = Next;
		uint32 Revision = ++NextRevision;
		SelectionIndicatorRevision = Revision ? Revision : ++NextRevision;
	}
}

bool FAcNativeSession::QueryWorldName(uint32 ObjectId, FAcNativeWorldName& Out) const
{
	return Worker && Worker->QueryWorldName(ObjectId, Out);
}

bool FAcNativeSessionWorker::QueryWorldName(uint32 ObjectId, FAcNativeWorldName& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	const AcCore::FPublicWeenieDesc* Found = FindSelectionDescriptionLocked(ObjectId);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !ObjectId || !Found)
	{
		return false;
	}
	const AcCore::FPublicWeenieDesc& Description = *Found;
	Out = {};
	Out.StackSize = Description.StackSize;
	// A live stack count (picked up, split) wins over the creation message's.
	if (const auto Item = WorldState.GetItems().find(ObjectId); Item != WorldState.GetItems().end() && Item->second.StackSize)
	{
		Out.StackSize = *Item->second.StackSize;
	}
	// Vendor stock is displayed as a full stack (or the finite supply), independently of the
	// description's server count. Keep this presentation rule out of the authoritative world.
	if (const auto& VendorInfo = WorldState.GetVendor(); VendorInfo)
	{
		for (const AcCore::FItemProfile& Stock : VendorInfo->Items)
		{
			if (Stock.ItemId == ObjectId)
			{
				const uint32 StackLimit = FMath::Max(1u, static_cast<uint32>(Description.MaxStackSize));
				Out.StackSize = AcCore::IsUnlimitedVendorStock(Stock) ? StackLimit
					: FMath::Min(StackLimit, static_cast<uint32>(Stock.Amount));
				break;
			}
		}
	}
	// Retail's NAME_APPROPRIATE: a stack of more than one is named in the plural.
	const std::string Name = AcCore::FormatItemStackName(Description, Out.StackSize);
	Out.Name = AcDecodeNativeWireText(Name);
	Out.ItemType = Description.ItemType;
	Out.Wcid = Description.WeenieClassId;
	Out.MaxStackSize = Description.MaxStackSize;
	Out.IconId = Description.IconId;
	Out.UnderlayIconId = Description.IconUnderlayId;
	Out.OverlayIconId = Description.IconOverlayId;
	Out.DescriptionFlags = Description.DescriptionFlags;
	return true;
}

bool FAcNativeSession::CopyObjectAppearance(uint32 ObjectId, FAcNativeObjectAppearance& Out) const
{
	return Worker && Worker->CopyObjectAppearance(ObjectId, Out);
}

bool FAcNativeSessionWorker::CopyObjectAppearance(uint32 ObjectId, FAcNativeObjectAppearance& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	const auto Found = ObjectId ? WorldState.GetObjects().find(ObjectId) : WorldState.GetObjects().end();
	if (Update.Phase != EAcNativeSessionPhase::InWorld || Found == WorldState.GetObjects().end())
	{
		return false;
	}
	// WorldAppearance's caches are UpdateMutex's, as CopyWorldFrame uses them.
	return WorldAppearance.ComposeObject(Found->second.Description, DatDirectory, Out);
}

bool FAcNativeSession::CopySelectionIndicator(uint32& InOutRevision, AcSelectionIndicator& Out) const
{
	return Worker && Worker->CopySelectionIndicator(InOutRevision, Out);
}

bool FAcNativeSessionWorker::CopySelectionIndicator(uint32& InOutRevision, AcSelectionIndicator& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !SelectionIndicatorRevision ||
		InOutRevision == SelectionIndicatorRevision)
	{
		return false;
	}
	Out = PublishedSelectionIndicator;
	InOutRevision = SelectionIndicatorRevision;
	return true;
}

void FAcNativeSessionWorker::TickLinkStatus(double Now)
{
	// Revisions never repeat within the process, so a reader's last one from an earlier session
	// cannot match a new session's first.
	static std::atomic<uint32> NextRevision{0};
	AcLinkStatusSnapshot Sample{};
	if (!LinkStatus.TakeSample(Now, Sample))
	{
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	uint32 Revision = ++NextRevision;
	LinkStatusRevision = Revision ? Revision : ++NextRevision;
	Sample.generation = LinkStatusRevision;
	PublishedLinkStatus = Sample;
}

bool FAcNativeSession::CopyLinkStatus(uint32& InOutRevision, AcLinkStatusSnapshot& Out) const
{
	return Worker && Worker->CopyLinkStatus(InOutRevision, Out);
}

bool FAcNativeSession::IsRynthUiReady() const
{
	return Worker && Worker->IsRynthUiReady();
}

bool FAcNativeSession::TakeRynthUi(uint32& InOutRevision, FAcNativeRynthUi& Out)
{
	return Worker && Worker->TakeRynthUi(InOutRevision, Out);
}

bool FAcNativeSession::TakeRynthShapes(uint32& InOutRevision, FAcRynthShapesRef& Out)
{
	return Worker && Worker->TakeRynthShapes(InOutRevision, Out);
}

void FAcNativeSession::SetRynthCamera(const FAcNativeRynthCamera& Camera)
{
	if (Worker)
	{
		Worker->SetRynthCamera(Camera);
	}
}

void FAcNativeSession::SetRynthUiView(const FAcNativeRynthUiView& View)
{
	if (Worker)
	{
		Worker->SetRynthUiView(View);
	}
}

void FAcNativeSession::RequestRynthUiFrame()
{
	if (Worker)
	{
		Worker->RequestRynthUiFrame();
	}
}

void FAcNativeSession::SendRynthUiInput(const std::vector<uint8_t>& Events)
{
	if (Worker)
	{
		Worker->SendRynthUiInput(Events);
	}
}

void FAcNativeSession::NotePluginWindowInput(bool bRynth)
{
	if (Worker)
	{
		Worker->NotePluginWindowInput(bRynth);
	}
}

bool FAcNativeSessionWorker::CopyLinkStatus(uint32& InOutRevision, AcLinkStatusSnapshot& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !LinkStatusRevision || InOutRevision == LinkStatusRevision)
	{
		return false;
	}
	Out = PublishedLinkStatus;
	InOutRevision = LinkStatusRevision;
	return true;
}

bool FAcNativeSession::CopyVitals(AcVitals& Out) const
{
	return Worker && Worker->CopyVitals(Out);
}

bool FAcNativeSessionWorker::CopyVitals(AcVitals& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || !QualityTables)
	{
		return false;
	}
	Out = AcProjectNativeVitals(WorldState, *QualityTables);
	return (Out.flags & AC_VITALS_VALID) != 0;
}

void FAcNativeSessionWorker::ObserveBurdenLocked()
{
	// The burden the inventory publishes follows Strength and its enchantments and the load the server reports, none
	// of which is an inventory change (#5707): republish when either side moves.
	const AcCore::FBurden Burden = AcProjectCoreBurden(WorldState);
	if (Burden.Weight != PublishedBurdenWeight || Burden.Capacity != PublishedBurdenCapacity)
	{
		PublishedBurdenWeight = Burden.Weight;
		PublishedBurdenCapacity = Burden.Capacity;
		++InventoryRevision;
	}
}

bool FAcNativeSessionWorker::CopyInventory(uint32& InOutRevision, AcInventorySnapshot& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || InOutRevision == InventoryRevision ||
		!AcProjectCoreInventory(WorldState, Out))
	{
		return false;
	}
	// The inventory projection requires the player's description. Its heritage
	// selects the hosted doll's held pose and camera.
	const std::map<uint32, int32>& Traits = WorldState.GetQualities()->Properties.Integers.Entries;
	const auto Heritage = Traits.find(AcInventoryHeritageProperty);
	const auto Aetheria = Traits.find(AcInventoryAetheriaProperty);
	const uint32 HeritageGroup = Heritage != Traits.end() && Heritage->second > 0 ? static_cast<uint32>(Heritage->second) : 0u;
	const uint32 AetheriaBits = Aetheria != Traits.end() ? static_cast<uint32>(Aetheria->second) : 0u;
	AcInventory_SetPlayerTraits(&Out.header, HeritageGroup != 0, HeritageGroup, Aetheria != Traits.end(), AetheriaBits);
	// v199: the character sheet's gender and PK status. The status quality wins over the weenie's bits, which
	// the shadow does not rewrite when the status changes (FindPlayerKillerActionRefusal reads it the same way).
	const auto Player = WorldState.GetObjects().find(Update.ActiveCharacterId);
	const auto Gender = Traits.find(AcInventoryGenderProperty);
	const auto KillerStatus = Traits.find(AcInventoryPlayerKillerStatusProperty);
	uint32 PlayerKillerStatus = AC_PLAYER_KILLER_STATUS_UNKNOWN;
	if (KillerStatus != Traits.end())
	{
		PlayerKillerStatus = AcInventory_PlayerKillerStatusFromQuality(KillerStatus->second);
	}
	else if (Player != WorldState.GetObjects().end())
	{
		PlayerKillerStatus = AcInventory_PlayerKillerStatusFromBitfield(Player->second.Description.Weenie.DescriptionFlags);
	}
	const bool bGenderFound = Gender != Traits.end() && Gender->second > 0;
	AcInventory_SetPlayerIdentity(&Out.header, bGenderFound, bGenderFound ? static_cast<uint32>(Gender->second) : 0u,
		PlayerKillerStatus);
	if (Player != WorldState.GetObjects().end())
	{
		AcInventorySnapshotHeader& Header = Out.header;
		const AcCore::FPublicWeenieDesc& Description = Player->second.Description.Weenie;
		Header.item_capacity = FMath::Max<int32>(0, Description.ItemCapacity);
		Header.container_capacity = FMath::Max<int32>(0, Description.ContainerCapacity);
		uint32 Packs = 0;
		for (uint32 Index = 0; Index < Header.node_count; ++Index)
		{
			const AcInventoryNode& Node = Out.nodes[Index];
			Packs += Node.parent_kind == AC_INVENTORY_PARENT_PLAYER && Node.slot_kind == AC_INVENTORY_SLOT_CONTAINER;
		}
		Header.main_pack_free_slots = Header.item_capacity - FMath::Min(Header.item_capacity, Header.direct_count - Packs);
		Header.container_free_slots = Header.container_capacity - FMath::Min(Header.container_capacity, Packs);
	}
	InOutRevision = InventoryRevision;
	return true;
}
