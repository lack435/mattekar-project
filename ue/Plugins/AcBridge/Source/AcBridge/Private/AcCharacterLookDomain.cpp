#include "AcCharacterLookDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterScreens.h"
#include "AcDungeonMap.h"
#include "AcDungeonMapService.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcLocalSettingsScope.h"
#include "AcMapCoordinates.h"
#include "AcNativeSessionTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "MattekarMapSubsystem.h"
#include "Util/AcFrameMath.h"

void UAcCharacterLookDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcCharacterLookDomain::Deinitialize()
{
	EndRecording();
	DrainPendingCreatedSaves();
	Recorder.Finish();
	Loading = {};
	Subsystem = nullptr;
}

void UAcCharacterLookDomain::OnBridgeLost()
{
	EndRecording();
}

FString UAcCharacterLookDomain::FindAccountScope() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (ScopeOverrideForTest.IsSet())
	{
		return ScopeOverrideForTest.GetValue();
	}
#endif
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (!Lobby || !Lobby->IsNativeBackend() || !Lobby->GetNativeUpdate())
	{
		return FString();
	}
	const FAcLocalAccountScope Scope = AcLocalSettingsScope::ResolveAccountScope();
	return Scope.bWritable && !Scope.bLocalDefault ? Scope.Token : FString();
}

FString UAcCharacterLookDomain::ResolveDirectory(const FString& Scope) const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (!DirectoryOverrideForTest.IsEmpty())
	{
		return DirectoryOverrideForTest;
	}
#endif
	return AcCharacterLooks::Directory(Scope);
}

void UAcCharacterLookDomain::FlushPendingCreatedSaves()
{
	if (Loading.IsValid() || PendingCreatedSaves.IsEmpty() || LoadedScope.IsEmpty())
	{
		return;
	}
	if (Recorder.IsIdle())
	{
		const FAcCharacterLook Next = PendingCreatedSaves[0];
		PendingCreatedSaves.RemoveAt(0);
		Recorder.Save(ResolveDirectory(LoadedScope), Next);
	}
}

void UAcCharacterLookDomain::DrainPendingCreatedSaves()
{
	if (PendingCreatedSaves.IsEmpty())
	{
		return;
	}
	if (Loading.IsValid())
	{
		Loading.Wait();
		Loading = {};
	}
	if (!LoadedScope.IsEmpty())
	{
		const FString Directory = ResolveDirectory(LoadedScope);
		for (const FAcCharacterLook& Pending : PendingCreatedSaves)
		{
			Recorder.Finish();
			Recorder.Save(Directory, Pending);
		}
	}
	PendingCreatedSaves.Reset();
}

void UAcCharacterLookDomain::Synchronize()
{
	Recorder.Pump();
	const bool bScreens = AcCharacterScreens::IsEnabled();
	if (bScreens != bAnswers)
	{
		bAnswers = bScreens;
		++Revision;
	}
	if (const FString Scope = FindAccountScope(); Scope != LoadedScope)
	{
		DrainPendingCreatedSaves();
		LoadedScope = Scope;
		Loading = {};
		bFilesRead = false;
		Looks.Reset();
		++Revision;
		if (Scope.IsEmpty())
		{
			return;
		}
		TArray<uint32> Roster;
		if (const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
			Lobby && Lobby->GetNativeUpdate())
		{
			for (const FAcNativeCharacter& Character : Lobby->GetNativeUpdate()->Characters)
			{
				Roster.Add(Character.Id);
			}
		}
		StartLoading(MoveTemp(Roster));
	}
	if (Loading.IsValid() && Loading.IsCompleted())
	{
		TMap<uint32, FAcCharacterLook> Loaded = MoveTemp(Loading.GetResult());
		Loading = {};
		// Whoever was recorded while the files were read is newer than their file.
		Loaded.Append(MoveTemp(Looks));
		Looks = MoveTemp(Loaded);
		++Revision;
	}
	if (bScreens && !bFilesRead && !Loading.IsValid() && !LoadedScope.IsEmpty())
	{
		// The screens came on after the login.
		StartLoading({});
	}
	FlushPendingCreatedSaves();
}

void UAcCharacterLookDomain::StartLoading(TArray<uint32>&& Roster)
{
	// Only the character screens show the records, so without them the files are only tidied.
	bFilesRead = AcCharacterScreens::IsEnabled();
	// An empty roster may only be one that has not arrived.
	if (!bFilesRead && Roster.IsEmpty())
	{
		return;
	}
	Loading = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[Directory = ResolveDirectory(LoadedScope), Roster = MoveTemp(Roster), bRead = bFilesRead]()
		{
			if (!Roster.IsEmpty())
			{
				AcCharacterLooks::DeleteOthers(Directory, Roster);
			}
			return bRead ? AcCharacterLooks::LoadAll(Directory) : TMap<uint32, FAcCharacterLook>();
		}, UE::Tasks::ETaskPriority::BackgroundNormal);
}

const FAcCharacterLook* UAcCharacterLookDomain::FindLook(uint32 CharacterId, const FString& Name)
{
	Synchronize();
	const FAcCharacterLook* Look = bAnswers ? Looks.Find(CharacterId) : nullptr;
	return Look && AcCharacterLooks::IsSameName(Look->Name, Name) ? Look : nullptr;
}

uint32 UAcCharacterLookDomain::GetRevision()
{
	Synchronize();
	return Revision;
}

bool UAcCharacterLookDomain::IsLoading()
{
	Synchronize();
	return bAnswers && Loading.IsValid();
}

const FString& UAcCharacterLookDomain::GetLoadedScope()
{
	Synchronize();
	return LoadedScope;
}

uint32 UAcCharacterLookDomain::SelectLastPlayedCharacterId(
	const TMap<uint32, FAcCharacterLook>& InLooks, TConstArrayView<FAcNativeCharacter> Characters)
{
	uint32 BestId = 0u;
	FDateTime BestPlayed = AcCharacterLooks::NeverPlayed;
	for (const FAcNativeCharacter& Character : Characters)
	{
		if (Character.Id == 0u || Character.bDeleted || Character.GreyedSeconds != 0u)
		{
			continue;
		}
		const FAcCharacterLook* Look = InLooks.Find(Character.Id);
		if (Look && AcCharacterLooks::IsSameName(Look->Name, Character.Name) && Look->LastPlayedUtc > BestPlayed)
		{
			BestPlayed = Look->LastPlayedUtc;
			BestId = Character.Id;
		}
	}
	return BestId;
}

uint32 UAcCharacterLookDomain::FindLastPlayedCharacterId(TConstArrayView<FAcNativeCharacter> Characters)
{
	Synchronize();
	if (!bAnswers || Loading.IsValid())
	{
		return 0u;
	}
	return SelectLastPlayedCharacterId(Looks, Characters);
}

bool UAcCharacterLookDomain::ComposeLook(const FAcCharacterLook& Look, FAcComposedLook& Out) const
{
	Out = FAcComposedLook();
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	FAcNativeCharacterAppearance Appearance;
	if (!Lobby || !Lobby->ComposeNativeCharacterLook(Look.Look, Appearance))
	{
		return false;
	}
	Out = FAcComposedLook::Make(MoveTemp(Appearance));
	return true;
}

FAcComposedLook FAcComposedLook::Make(FAcNativeCharacterAppearance&& Appearance)
{
	FAcComposedLook Out;
	Out.Body = MoveTemp(Appearance.Body);
	Out.Scale = Appearance.Scale;
	for (FAcNativeHeldAppearance& Item : Appearance.Held)
	{
		FAcComposedHeldItem& Held = Out.Held.AddDefaulted_GetRef();
		Held.Appearance = MoveTemp(Item.Appearance);
		Held.Scale = Item.Scale;
		Held.PlacementId = Item.PlacementId;
		Held.ParentPart = Item.ParentPart;
		// AC's axes to UE's, as the presentation frame converts a live attachment.
		const AcCore::FDatFrame& Frame = Item.PartRelative;
		Held.PartRelative = FTransform(FQuat(Frame.X, -Frame.Y, Frame.Z, -Frame.W).GetNormalized(),
			FVector(Frame.Origin.X, -Frame.Origin.Y, Frame.Origin.Z) * AcUtil::AcToUe);
	}
	return Out;
}

void UAcCharacterLookDomain::Remember(const FAcCharacterLook& Look)
{
	Looks.Add(Look.Look.CharacterId, Look);
	++Revision;
}

void UAcCharacterLookDomain::RememberCreated(const FAcCharacterLook& Look)
{
	Synchronize();
	if (!LoadedScope.IsEmpty())
	{
		Remember(Look);
		// Defer the disk write while Loading (and its DeleteOthers pass) is still running so DeleteOthers cannot
		// delete the newly created character's file before the updated roster is known.
		if (Loading.IsValid() || !PendingCreatedSaves.IsEmpty() || !Recorder.IsIdle())
		{
			if (FAcCharacterLook* Existing = PendingCreatedSaves.FindByPredicate(
				[Id = Look.Look.CharacterId](const FAcCharacterLook& Entry) { return Entry.Look.CharacterId == Id; }))
			{
				*Existing = Look;
			}
			else
			{
				PendingCreatedSaves.Add(Look);
			}
		}
		else
		{
			Recorder.Save(ResolveDirectory(LoadedScope), Look);
		}
	}
}

void UAcCharacterLookDomain::EndRecording()
{
	if (Recorder.End())
	{
		Remember(Recorder.GetCurrent());
	}
	RecordedCharacter = 0;
	RecordedEntry = 0;
}

FAcCharacterPlace UAcCharacterLookDomain::ReadPlace(const FAcFrameContextV2& Ctx) const
{
	FAcCharacterPlace Place;
	const FWorldPresentationContextV1& World = Ctx.WorldPresentation();
	if (!World.bCoherent || !World.bHavePlayerLandblock || World.PlayerCellId == 0u)
	{
		return Place;
	}
	Place.CellId = World.PlayerCellId;
	Place.Local = World.PlayerAcLocalOrigin;
	Place.bDungeon = World.bInEnvCell && World.bEnclosedInteriorKnown;
	const UGameInstance* GameInstance = Ctx.World ? Ctx.World->GetGameInstance() : nullptr;
	const UMattekarMapSubsystem* Map = GameInstance ? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
	if (!Map)
	{
		return Place;
	}
	const uint32 Landblock = Place.CellId >> 16;
	if (Place.bDungeon)
	{
		if (const UAcDungeonMapService* Dungeons = Map->GetDungeonMaps())
		{
			// Dungeons that share a landblock are told apart by the cells of the player's area, once it is built.
			FAcDungeonMapView View;
			const bool bHaveArea = !Dungeons->IsPreviewing() && Dungeons->GetView(View) && View.Area &&
				View.Area->Landblock == Landblock;
			Place.Name = Dungeons->FindDungeonName(Landblock, static_cast<uint16>(Place.CellId & 0xFFFFu),
				bHaveArea ? &View.Area->Cells : nullptr);
		}
		return Place;
	}
	FVector2D Normalized = FVector2D::ZeroVector;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	if (AcMapCoordinates::FromLandblockLocal(Landblock, Place.Local.X, Place.Local.Y, Normalized, EastWest, NorthSouth))
	{
		Place.Name = Map->FindTownName(EastWest, NorthSouth);
	}
	return Place;
}

bool UAcCharacterLookDomain::ReadCharacter(const FAcFrameContextV2& Ctx, FAcCharacterLook& Out) const
{
	const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
	const FAcNativeSessionUpdate* Update = Lobby ? Lobby->GetNativeUpdate() : nullptr;
	if (!Update || !Lobby->CopyNativeCharacterLook(Out.Look) || Out.Look.CharacterId != Ctx.PlayerGuid)
	{
		return false;
	}
	const FAcNativeCharacter* Character = Update->Characters.FindByPredicate(
		[&Out](const FAcNativeCharacter& Entry) { return Entry.Id == Out.Look.CharacterId; });
	if (!Character || Character->Name.IsEmpty())
	{
		return false;
	}
	Out.Name = Character->Name;
	Out.Place = ReadPlace(Ctx);
	Out.LastPlayedUtc = FDateTime::UtcNow();
	return true;
}

bool UAcCharacterLookDomain::FollowCharacter(uint32 CharacterId, uint64 Entry, double Now)
{
	if (RecordedCharacter != CharacterId || RecordedEntry != Entry)
	{
		EndRecording();
		Synchronize();
		if (LoadedScope.IsEmpty())
		{
			return false;
		}
		Recorder.Begin(ResolveDirectory(LoadedScope));
		RecordedCharacter = CharacterId;
		RecordedEntry = Entry;
		NextObserveSeconds = Now;
	}
	if (Now < NextObserveSeconds)
	{
		return false;
	}
	NextObserveSeconds = Now + ObserveSeconds;
	Synchronize();
	return true;
}

bool UAcCharacterLookDomain::Observe(FAcCharacterLook&& Look, double Now)
{
	if (!Recorder.Observe(MoveTemp(Look), Now))
	{
		return false;
	}
	Remember(Recorder.GetCurrent());
	return true;
}

void UAcCharacterLookDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	const FAcNativeSessionUpdate* Update = Lobby ? Lobby->GetNativeUpdate() : nullptr;
	if (!Ctx.bInWorld || Ctx.PlayerGuid == 0u || !Update)
	{
		EndRecording();
		Synchronize();
		return;
	}
	const double Now = FPlatformTime::Seconds();
	FAcCharacterLook Look;
	if (FollowCharacter(Ctx.PlayerGuid, Update->WorldEntrySequence, Now) && ReadCharacter(Ctx, Look) &&
		Observe(MoveTemp(Look), Now))
	{
		UE_LOG(LogAcUi, Log, TEXT("AC_CHARACTER_LOOK recording the character's look (%.3f ms)"),
			(FPlatformTime::Seconds() - Now) * 1000.0);
	}
}
