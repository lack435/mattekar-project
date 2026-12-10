#include "AcPreWorldArt.h"

#include "AcBridgeLog.h"
#include "AcPreWorldArtParticipants.h"
#include "AcPreWorldArtTypes.h"
#include "AcPreWorldArtUtilities.h"
#include "AcRuntimeContentCacheDomain.h"
#include "MattekarContentBootstrap.h"
#include "Dom/JsonObject.h"
#include "Engine/StreamableManager.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Subsystems/SubsystemCollection.h"
#include "UObject/StrongObjectPtr.h"
#include "Util/AcManifest.h"

namespace
{
	// v1 has no appearance block; v2 (#2156) adds it. Either presents the art, map and lore.
	const TCHAR* PreWorldArtSchemaV1 = TEXT("mattekar.ue.preworld-art.v1");
	const TCHAR* PreWorldArtSchemaV2 = TEXT("mattekar.ue.preworld-art.v2");

	// ADR 0028 section 9 (D5): frozen parse-bounds for the preworld_art.json listed
	// artifact. Integrity rests on activation's set hash (no re-verify on read); these
	// bound a pathological (dev-authored) manifest so a single parse cannot exhaust memory
	// or the stack. Fail modes differ by which bound is exceeded: the byte ceiling, depth,
	// and the page/option member caps fail the WHOLE manifest closed (the screens present
	// client text only, exactly like a missing/corrupt manifest), whereas a town-count
	// overflow discards only the map and keeps pages/options valid -- matching the existing
	// duplicate-start-area behavior. Ceilings sit far above the real corpus (~22 KB, 6
	// pages, 13 heritages, 7 professions, 4 towns) so production never trips them. The
	// byte + depth ceilings are enforced by AcUtil::LoadBoundedJsonObject (bounded read +
	// recursion-depth preflight); the page/town caps below are enforced during Load, and the
	// option cap during AcPreWorldArtPrivate::ReadOptions (AcPreWorldArtUtilities.cpp).
	constexpr int64 MaxPreWorldArtBytes = 2 * 1024 * 1024;
	constexpr int32 MaxPreWorldArtDepth = 32;
	constexpr int32 MaxPreWorldPages = 64;
	constexpr int32 MaxPreWorldTowns = 256;

	bool EvictFailedCandidateIdentity(
		TMap<FString, TSet<FString>>& Failures, const FString& ProtectedKey)
	{
		auto EvictOne = [&Failures, &ProtectedKey](bool bAllowProtectedKey)
		{
			for (auto Entry = Failures.CreateIterator(); Entry; ++Entry)
			{
				if (!bAllowProtectedKey && Entry.Key() == ProtectedKey)
				{
					continue;
				}
				bool bSetEmpty = false;
				{
					auto Candidate = Entry.Value().CreateIterator();
					if (!Candidate)
					{
						continue;
					}
					Candidate.RemoveCurrent();
					bSetEmpty = Entry.Value().IsEmpty();
				}
				if (bSetEmpty)
				{
					Entry.RemoveCurrent();
				}
				return true;
			}
			return false;
		};
		return EvictOne(false) || EvictOne(true);
	}

	void AddBundlePath(
		const FSoftObjectPath& Path, const FString& ExpectedClass, bool bRequired,
		TArray<FSoftObjectPath>& Paths, TArray<FString>& ExpectedClasses,
		TArray<bool>& Required)
	{
		if (!Path.IsValid())
		{
			return;
		}
		const int32 Existing = Paths.IndexOfByKey(Path);
		if (Existing != INDEX_NONE)
		{
			Required[Existing] = Required[Existing] || bRequired;
			return;
		}
		Paths.Add(Path);
		ExpectedClasses.Add(ExpectedClass);
		Required.Add(bRequired);
	}
}

UAcPreWorldArtSubsystem::UAcPreWorldArtSubsystem() = default;
UAcPreWorldArtSubsystem::~UAcPreWorldArtSubsystem() = default;

void UAcPreWorldArtSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UMattekarRenditionSubsystem>();
	State = MakeShared<FAcPreWorldArtState>();
	State->Rendition = GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>();
	ArmRuntimeArtCache();
	Load();
	RegisterRenditionParticipant();
}

void UAcPreWorldArtSubsystem::Deinitialize()
{
	ResetRuntimeArtCache();
	UnregisterRenditionParticipant();
	ResetModel();
	State.Reset();
	Super::Deinitialize();
}

void UAcPreWorldArtSubsystem::ReloadLocalArt()
{
	UnregisterRenditionParticipant();
	ResetRuntimeArtCache();
	ResetModel();
	ArmRuntimeArtCache();
	Load();
	RegisterRenditionParticipant();
}

void UAcPreWorldArtSubsystem::ResetRuntimeArtCache()
{
	if (RuntimeArtTickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(RuntimeArtTickHandle);
		RuntimeArtTickHandle.Reset();
	}
	for (uint32 Did : RuntimeArtPins)
	{
		if (RuntimeArtCache) { RuntimeArtCache->ReleaseRuntimeTexture(Did); }
	}
	RuntimeArtPins.Reset();
	FailedRuntimeArt.Reset();
	if (RuntimeArtCache)
	{
		RuntimeArtCache->Deinitialize();
		RuntimeArtCache = nullptr;
	}
	bRuntimeArtReady = false;
	bRuntimeArtProvenanceLocalSet = false;
}

void UAcPreWorldArtSubsystem::ArmRuntimeArtCache()
{
	// ADR 0033 P3 Interface Art: this game-instance subsystem owns and drives a standalone runtime
	// texture cache for the pre-world corpus, because the world-scoped UAcBridgeSubsystem caches do
	// not exist during character creation. Same direct by-key texture route as the icon families,
	// keyed by the retail 0x06 DID parsed from the resolved object path.
	RuntimeArtCache = NewObject<UAcRuntimeContentCacheDomain>(this);
	RuntimeArtCache->InitializeStandalone();

	FString ArchivePath;
	FString Override;
	// An explicit override is trusted as-mounted and never claims installed-set provenance.
	bool bOverride = false;
	if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimePreWorldArtArchive="), Override) &&
		!Override.IsEmpty())
	{
		ArchivePath = Override;
		bOverride = true;
	}
	else
	{
		ArchivePath = AcUtil::AcLooseArtifactPath(TEXT("runtime-preworld-art.accontent"));
	}
	if (!ArchivePath.IsEmpty())
	{
		FString Error;
		uint64 Budget = RuntimeArtCache->GetStats().BudgetBytes;
		FString BudgetText;
		if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentBudgetBytes="), BudgetText))
		{
			Budget = FCString::Strtoui64(*BudgetText, nullptr, 10);
		}
		bRuntimeArtReady = RuntimeArtCache->ConfigureArchive(ArchivePath, Budget, Error);
		if (!bRuntimeArtReady)
		{
			UE_LOG(LogAcCharacter, Warning,
				TEXT("ADR0033 pre-world runtime art archive rejected: %s"), *Error);
		}
		if (bRuntimeArtReady && !bOverride)
		{
			const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
			bRuntimeArtProvenanceLocalSet = Snapshot.HasAcceptedLocal() &&
				Snapshot.FindLooseArtifact(TEXT("AcAssets/runtime-preworld-art.accontent")) != nullptr;
		}
	}

	// A UGameInstanceSubsystem has no TickDomain, so pump the cache's worker drain + game-thread
	// commits from the core ticker (game thread, which Pump requires). When a runtime build commits
	// (the cache's commit count advances), broadcast ArtChanged so the pre-world widgets re-resolve
	// and the runtime prefix supersedes any cooked texture that loaded while the build was pending.
	RuntimeArtTickHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateWeakLambda(this, [this](float Dt)
		{
			// ResolveTexture defers to the transaction while a rendition transition is active,
			// so a refresh during commit can present stale art; re-resolve once it settles.
			const bool bTransitionActive =
				State && State->Rendition.IsValid() && State->Rendition->IsTransitionActive();
			if (bLastRenditionTransitionActive && !bTransitionActive)
			{
				ArtChanged.Broadcast();
			}
			bLastRenditionTransitionActive = bTransitionActive;
			if (RuntimeArtCache)
			{
				RuntimeArtCache->Pump(Dt);
				const FAcRuntimeContentCacheStats Stats = RuntimeArtCache->GetStats();
				const uint64 Generation = Stats.CommitCount;
				// A build that failed or was refused (a load failure, a budget or pin rejection, a request
				// error) commits nothing: re-resolve then too, so an asset waiting on it stops counting as
				// loading (IsTextureLoading) and its screen falls back.
				const uint64 Failures = Stats.LoadFailures + Stats.Rejections + Stats.RequestErrors;
				const bool bWaitingBuildFailed = Failures != LastRuntimeArtFailures && !RuntimeArtInFlight.IsEmpty();
				LastRuntimeArtFailures = Failures;
				if (Generation != LastRuntimeArtGeneration || bWaitingBuildFailed)
				{
					LastRuntimeArtGeneration = Generation;
					ArtChanged.Broadcast();
				}
			}
			return true;
		}));
}

void UAcPreWorldArtSubsystem::ResetModel()
{
	bValid = false;
	Pages.Reset();
	Heritages.Reset();
	Professions.Reset();
	Map = FAcPreWorldArtMap();
	Appearance.Reset();
	if (State)
	{
		State->PendingLoads.Reset();
		State->LoadedTextures.Reset();
		State->LoadedCandidateIdentities.Reset();
		State->LoadedCatalogEpochs.Reset();
		State->LoadedHandles.Reset();
		State->ResidentKeysByHash.Reset();
		State->HashesByResidentKey.Reset();
		State->StrongTextures.Reset();
	}
}

void UAcPreWorldArtSubsystem::Load()
{
	// DAT-authored pre-world semantics come from the accepted Local set in cookless sessions.
	// Missing Local content fails closed to the existing client-text presentation.
	const FString Path = AcUtil::AcClassicRuntimeManifestPath(TEXT("preworld_art.json"));
	if (!FPlatformFileManager::Get().GetPlatformFile().FileExists(*Path))
	{
		UE_LOG(LogAcCharacter, Log,
			TEXT("[preworld] no character-creation art manifest at %s; presenting client text only"),
			*Path);
		return;
	}
	// D5: bounded read (rejects an oversized file by on-disk size before reading it) plus a
	// recursion-depth preflight, then deserialize. Fail-closed to client text only.
	TSharedPtr<FJsonObject> Root;
	FString JsonError;
	if (!AcUtil::LoadBoundedJsonObject(
			Path, MaxPreWorldArtBytes, MaxPreWorldArtDepth, Root, JsonError))
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("[preworld] character-creation art manifest %s rejected (%s); presenting "
				 "client text only"),
			*Path, *JsonError);
		return;
	}
	const FString Schema = AcPreWorldArtPrivate::StringField(Root, TEXT("schema"));
	if (Schema != PreWorldArtSchemaV1 && Schema != PreWorldArtSchemaV2)
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("[preworld] unsupported character-creation art schema '%s' in %s"),
			*Schema, *Path);
		return;
	}

	const TArray<TSharedPtr<FJsonValue>>* PageEntries = nullptr;
	if (Root->TryGetArrayField(TEXT("pages"), PageEntries) && PageEntries != nullptr)
	{
		if (PageEntries->Num() > MaxPreWorldPages)
		{
			// D5 member bound: an over-count pages array is a malformed manifest.
			UE_LOG(LogAcCharacter, Warning,
				TEXT("[preworld] manifest %s has %d pages, over the %d bound; presenting "
					 "client text only"),
				*Path, PageEntries->Num(), MaxPreWorldPages);
			return;
		}
		TSet<FString> PageKeys;
		for (const TSharedPtr<FJsonValue>& Entry : *PageEntries)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (!Entry.IsValid() || !Entry->TryGetObject(Object) || Object == nullptr)
			{
				continue;
			}
			FAcPreWorldArtPage Page;
			Page.Key = AcPreWorldArtPrivate::StringField(*Object, TEXT("key"));
			Page.Name = AcPreWorldArtPrivate::StringField(*Object, TEXT("name"));
			Page.Tooltip = AcPreWorldArtPrivate::StringField(*Object, TEXT("tooltip"));
			if (Page.Key.IsEmpty() || Page.Name.IsEmpty())
			{
				continue;
			}
			// D5 duplicate-key rejection: a repeated page key makes the manifest ambiguous.
			if (PageKeys.Contains(Page.Key))
			{
				UE_LOG(LogAcCharacter, Warning,
					TEXT("[preworld] manifest %s repeats page key '%s'; presenting client "
						 "text only"),
					*Path, *Page.Key);
				Pages.Reset();
				return;
			}
			PageKeys.Add(Page.Key);
			Pages.Add(MoveTemp(Page));
		}
	}

	if (!AcPreWorldArtPrivate::ReadOptions(Root, TEXT("heritages"), AcPreWorldArtPrivate::EOptionJoin::HeritageKey, Heritages) ||
		!AcPreWorldArtPrivate::ReadOptions(Root, TEXT("professions"), AcPreWorldArtPrivate::EOptionJoin::TemplateIndex, Professions))
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("[preworld] discarding the character-creation art manifest %s; the screens present client text only"),
			*Path);
		ResetModel();
		return;
	}

	const TSharedPtr<FJsonObject>* MapObject = nullptr;
	if (Root->TryGetObjectField(TEXT("map"), MapObject) && MapObject != nullptr)
	{
		Map.Image = AcPreWorldArtPrivate::AssetPath(*MapObject, TEXT("image"), TEXT("map/image"));
		Map.MarkerNormal = AcPreWorldArtPrivate::AssetPath(
			*MapObject, TEXT("marker_normal"), TEXT("map/marker_normal"));
		Map.MarkerSelected = AcPreWorldArtPrivate::AssetPath(
			*MapObject, TEXT("marker_selected"), TEXT("map/marker_selected"));
		Map.Size = FIntPoint(
			AcPreWorldArtPrivate::IntField(*MapObject, TEXT("width"), 0),
			AcPreWorldArtPrivate::IntField(*MapObject, TEXT("height"), 0));
		Map.MarkerSize = AcPreWorldArtPrivate::IntField(*MapObject, TEXT("marker_size"), 0);
		const TArray<TSharedPtr<FJsonValue>>* TownEntries = nullptr;
		if ((*MapObject)->TryGetArrayField(TEXT("towns"), TownEntries) && TownEntries != nullptr &&
			TownEntries->Num() > MaxPreWorldTowns)
		{
			// D5 member bound: an over-count towns array discards the map (matching the
			// duplicate-start-area handling below); pages/options still present.
			UE_LOG(LogAcCharacter, Warning,
				TEXT("[preworld] manifest %s map has %d towns, over the %d bound; discarding the map"),
				*Path, TownEntries->Num(), MaxPreWorldTowns);
			Map = FAcPreWorldArtMap();
			TownEntries = nullptr;
		}
		if (TownEntries != nullptr)
		{
			for (const TSharedPtr<FJsonValue>& Entry : *TownEntries)
			{
				const TSharedPtr<FJsonObject>* Object = nullptr;
				if (!Entry.IsValid() || !Entry->TryGetObject(Object) || Object == nullptr)
				{
					continue;
				}
				FAcPreWorldArtTown Town;
				Town.Key = AcPreWorldArtPrivate::StringField(*Object, TEXT("key"));
				Town.Name = AcPreWorldArtPrivate::StringField(*Object, TEXT("name"));
				Town.Lore = AcPreWorldArtPrivate::StringField(*Object, TEXT("lore"));
				Town.StartArea = AcPreWorldArtPrivate::IntField(*Object, TEXT("start_area"), INDEX_NONE);
				Town.Marker = FIntPoint(
					AcPreWorldArtPrivate::IntField(*Object, TEXT("marker_x"), 0),
					AcPreWorldArtPrivate::IntField(*Object, TEXT("marker_y"), 0));
				if (Town.Key.IsEmpty() || Town.StartArea < 0)
				{
					continue;
				}
				const int32 StartArea = Town.StartArea;
				if (Map.Towns.ContainsByPredicate(
						[StartArea](const FAcPreWorldArtTown& Existing)
						{
							return Existing.StartArea == StartArea;
						}))
				{
					UE_LOG(LogAcCharacter, Warning,
						TEXT("[preworld] map repeats start area %d ('%s'); discarding the map"),
						StartArea, *Town.Key);
					Map = FAcPreWorldArtMap();
					break;
				}
				Map.Towns.Add(MoveTemp(Town));
			}
		}
	}

	// The appearance colours (#2156) are presentation on top: a v1 manifest has none, and a malformed block
	// drops only them (the creator keeps its text rows), never the art, map or lore.
	if (Schema == PreWorldArtSchemaV2 && !AcPreWorldArtPrivate::ReadAppearance(Root, Appearance))
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("[preworld] manifest %s has a malformed appearance block; the creator shows its choices as text"),
			*Path);
	}

	bValid = Pages.Num() > 0 && Heritages.Num() > 0 && Professions.Num() > 0;
	TArray<const FAcPreWorldArtAsset*> Assets;
	for (const FAcPreWorldArtOption& Option : Heritages)
	{
		Assets.Add(&Option.Illustration);
		Assets.Add(&Option.Icon);
	}
	for (const FAcPreWorldArtOption& Option : Professions)
	{
		Assets.Add(&Option.Illustration);
		Assets.Add(&Option.Icon);
	}
	Assets.Add(&Map.Image);
	Assets.Add(&Map.MarkerNormal);
	Assets.Add(&Map.MarkerSelected);
	for (const FAcPreWorldArtAsset* Asset : Assets)
	{
		if (Asset && Asset->IsValid() && !State->ResidentKeysByHash.Contains(Asset->PointerHash))
		{
			const uint64 Key = static_cast<uint64>(State->ResidentKeysByHash.Num() + 1);
			State->ResidentKeysByHash.Add(Asset->PointerHash, Key);
			State->HashesByResidentKey.Add(Key, Asset->PointerHash);
		}
	}
	UE_LOG(LogAcCharacter, Log,
		TEXT("[preworld] character-creation art: %d pages, %d heritages, %d professions, %d mapped towns (map %s), appearance %s, %d rendition-addressable textures from %s"),
		Pages.Num(), Heritages.Num(), Professions.Num(), Map.Towns.Num(),
		Map.IsValid() ? TEXT("valid") : TEXT("absent"), Appearance.IsEmpty() ? TEXT("absent") : TEXT("valid"),
		State->ResidentKeysByHash.Num(), *Path);
}

const FAcPreWorldArtOption* UAcPreWorldArtSubsystem::FindHeritage(int32 HeritageKey) const
{
	return Heritages.FindByPredicate(
		[HeritageKey](const FAcPreWorldArtOption& Option)
		{
			return Option.HeritageKey == HeritageKey;
		});
}

const FAcPreWorldArtOption* UAcPreWorldArtSubsystem::FindProfession(int32 TemplateIndex) const
{
	return Professions.FindByPredicate(
		[TemplateIndex](const FAcPreWorldArtOption& Option)
		{
			return Option.TemplateIndex == TemplateIndex;
		});
}

const FAcPreWorldArtTown* UAcPreWorldArtSubsystem::FindTown(int32 StartArea) const
{
	return Map.Towns.FindByPredicate(
		[StartArea](const FAcPreWorldArtTown& Town)
		{
			return Town.StartArea == StartArea;
		});
}

uint8 UAcPreWorldArtSubsystem::GetEffectiveInterfaceArtRendition() const
{
	if (!State || !State->Rendition.IsValid())
	{
		return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	}
	for (const FMattekarRenditionFamilyStatus& Family :
		State->Rendition->GetStatusSnapshotRef().Families)
	{
		if (Family.Family == EMattekarRenditionFamily::InterfaceArt)
		{
			return static_cast<uint8>(Family.Effective);
		}
	}
	return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
}

bool UAcPreWorldArtSubsystem::BuildTexturePlan(
	const FAcPreWorldArtAsset& Asset, int32 AttemptIndex, FAcPreWorldArtPlan& OutPlan)
{
	if (!State || !Asset.IsValid())
	{
		return false;
	}
	OutPlan = FAcPreWorldArtPlan();
	OutPlan.PointerHash = Asset.PointerHash;
	OutPlan.ResidentKey = State->ResidentKeysByHash.FindRef(Asset.PointerHash);
	OutPlan.CatalogEpoch = State->Rendition.IsValid()
		? static_cast<uint64>(State->Rendition->GetStatusSnapshotRef().CatalogEpoch) : 1;
	RepairCatalogEpoch(OutPlan.CatalogEpoch);
	if (State->FailedCatalogEpoch != OutPlan.CatalogEpoch)
	{
		State->FailedCatalogEpoch = OutPlan.CatalogEpoch;
		State->FailedCandidateIdentities.Reset();
	}
	if (AttemptIndex == 0 && State->Rendition.IsValid())
	{
		FMattekarRenditionAssetResolution Resolution;
		const TSet<FString>* Excluded = State->FailedCandidateIdentities.Find(Asset.PointerHash);
		if (State->Rendition->ResolvePreWorldArt(
				Asset.PointerHash,
				static_cast<EMattekarRenditionChoiceV1>(GetEffectiveInterfaceArtRendition()),
				Resolution, Excluded) &&
			Resolution.EffectiveRendition != EMattekarRenditionChoiceV1::Classic)
		{
			OutPlan.PrimaryPath = FSoftObjectPath(Resolution.ObjectPath);
			OutPlan.CandidateIdentity = Resolution.ProviderCandidateId;
			OutPlan.CatalogEpoch = Resolution.CatalogEpoch;
			OutPlan.bCatalogCandidate = true;
			for (const FMattekarRenditionProviderObject& Object : Resolution.BundleObjects)
			{
				for (const FString& ObjectPath : Object.ObjectPaths)
				{
					AddBundlePath(FSoftObjectPath(ObjectPath), Object.ExpectedClass,
						Object.bRequired, OutPlan.Paths,
						OutPlan.ExpectedClasses, OutPlan.Required);
				}
			}
			AddBundlePath(OutPlan.PrimaryPath, Resolution.ExpectedClass, true,
				OutPlan.Paths, OutPlan.ExpectedClasses, OutPlan.Required);
			return OutPlan.PrimaryPath.IsValid();
		}
	}
	// Classic pre-world pixels are Local runtime artifacts. Imported Classic packages are not a
	// fallback in either editor or player, so there is no package plan; ResolveTexture serves the
	// runtime texture for the asset's DID or presents its ordinary missing-art state.
	return false;
}

void UAcPreWorldArtSubsystem::RepairCatalogEpoch(uint64 CatalogEpoch)
{
	if (!State)
	{
		return;
	}
	if (State->ObservedCatalogEpoch != CatalogEpoch)
	{
		State->ObservedCatalogEpoch = CatalogEpoch;
		State->FailedCatalogEpoch = CatalogEpoch;
		State->FailedCandidateIdentities.Reset();
	}
	uint64 Removed = 0;
	for (auto Iterator = State->PendingLoads.CreateIterator(); Iterator &&
		Removed < FMattekarRenditionLimits::EvictionEntriesPerTick; ++Iterator)
	{
		if (Iterator.Value().Plan.CatalogEpoch != CatalogEpoch)
		{
			Iterator.RemoveCurrent();
			++Removed;
		}
	}
	if (Removed > 0)
	{
		UE_LOG(LogAcCharacter, Display,
			TEXT("Pre-world art: released %llu stale rendition load(s) after catalog epoch %llu"),
			Removed, CatalogEpoch);
	}
}

namespace
{
	// The cooked pre-world texture object path names the retail 0x06 DID as its asset stem
	// (/Game/AcAssets/UI/PreWorld/<DID8hex>.<DID8hex>, and the legacy fallback likewise), matching the
	// catalog's DID-token rule. Parse that stem so the DID-keyed runtime cache can serve it.
	bool ParsePreWorldSourceDid(const FSoftObjectPath& Path, uint32& OutDid)
	{
		const FString Name = Path.GetAssetName();
		if (Name.Len() != 8)
		{
			return false;
		}
		uint32 Value = 0;
		for (int32 Index = 0; Index < 8; ++Index)
		{
			const TCHAR Ch = Name[Index];
			uint32 Digit;
			if (Ch >= TEXT('0') && Ch <= TEXT('9')) { Digit = static_cast<uint32>(Ch - TEXT('0')); }
			else if (Ch >= TEXT('a') && Ch <= TEXT('f')) { Digit = 10u + static_cast<uint32>(Ch - TEXT('a')); }
			else if (Ch >= TEXT('A') && Ch <= TEXT('F')) { Digit = 10u + static_cast<uint32>(Ch - TEXT('A')); }
			else { return false; }
			Value = (Value << 4) | Digit;
		}
		if ((Value >> 24) != 0x06)
		{
			return false;
		}
		OutDid = Value;
		return true;
	}
}

UTexture2D* UAcPreWorldArtSubsystem::ResolveRuntimePreWorldTexture(const FAcPreWorldArtPlan& Plan)
{
	uint32 Did = 0;
	if (!bRuntimeArtReady || RuntimeArtCache == nullptr ||
		!ParsePreWorldSourceDid(Plan.PrimaryPath, Did) || FailedRuntimeArt.Contains(Did))
	{
		return nullptr;
	}
	if (UTexture2D* Runtime = RuntimeArtCache->FindRuntimeTexture(Did))
	{
		if (!RuntimeArtPins.Contains(Did))
		{
			UTexture2D* Acquired = RuntimeArtCache->AcquireRuntimeTexture(Did);
			if (Acquired == Runtime)
			{
				RuntimeArtPins.Add(Did);
			}
			else
			{
				if (Acquired != nullptr) { RuntimeArtCache->ReleaseRuntimeTexture(Did); }
				FailedRuntimeArt.Add(Did);
				return nullptr;  // pin race: present the cooked art
			}
		}
		return Runtime;
	}
	EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
	FString RuntimeError;
	if (RuntimeArtCache->GetRequestFailure(Did, 0, Failure, RuntimeError))
	{
		FailedRuntimeArt.Add(Did);
		UE_LOG(LogAcCharacter, Warning,
			TEXT("ADR0033 pre-world art 0x%08X runtime resolve failed terminally: %s"), Did,
			*RuntimeError);
	}
	else if (RuntimeArtCache->RequestRuntimeTexture(Did))
	{
		return nullptr;  // worker build in flight; retried on the next resolve
	}
	else
	{
		RuntimeArtCache->GetRequestFailure(Did, 0, Failure, RuntimeError);
		FailedRuntimeArt.Add(Did);
	}
	return nullptr;
}

bool UAcPreWorldArtSubsystem::IsTextureLoading(const FAcPreWorldArtAsset& Asset) const
{
	return State && (State->PendingLoads.Contains(Asset.PointerHash) || RuntimeArtInFlight.Contains(Asset.PointerHash));
}

void UAcPreWorldArtSubsystem::PreloadCreatorArt()
{
	// Copied first: a resolve can complete a load and broadcast ArtChanged, whose listeners run meanwhile.
	TArray<FAcPreWorldArtAsset> Assets = {Map.Image, Map.MarkerNormal, Map.MarkerSelected};
	for (const TArray<FAcPreWorldArtOption>* Options : {&Heritages, &Professions})
	{
		for (const FAcPreWorldArtOption& Option : *Options)
		{
			Assets.Add(Option.Illustration);
			Assets.Add(Option.Icon);
		}
	}
	for (const FAcPreWorldArtAsset& Asset : Assets)
	{
		if (Asset.IsValid())
		{
			ResolveTexture(Asset);
		}
	}
}

UTexture2D* UAcPreWorldArtSubsystem::ResolveTexture(const FAcPreWorldArtAsset& Asset)
{
	if (!State || !Asset.IsValid())
	{
		return nullptr;
	}
	const bool bTransitionActive =
		State->Rendition.IsValid() && State->Rendition->IsTransitionActive();
	if (!bTransitionActive)
	{
		if (const FAcPreWorldArtPendingLoad* Pending =
				State->PendingLoads.Find(Asset.PointerHash);
			Pending && Pending->Handle.IsValid() && Pending->Handle->HasLoadCompleted())
		{
			HandleTextureLoaded(
				Asset.PointerHash, Pending->Plan.CandidateIdentity,
				Pending->Plan.CatalogEpoch, Pending->AttemptIndex);
		}
	}
	FAcPreWorldArtPlan Plan;
	const bool bCatalogPlan = BuildTexturePlan(Asset, 0, Plan);
	if (!bCatalogPlan)
	{
		// No non-Classic catalog candidate: the Classic pixels are the Local runtime artifact,
		// named by the retail 0x06 DID stem of the manifest path. Only the runtime cache serves
		// them -- the imported package at that path is never loaded.
		Plan.PrimaryPath = Asset.LegacyPath;
		Plan.CandidateIdentity.Reset();
		Plan.bCatalogCandidate = false;
	}
	// ADR 0033 P3 Interface Art: runtime precedence. Outside a rendition transition, prefer the runtime
	// pre-world texture (ACTX corpus keyed by the DID the resolved path names) whenever the cache has
	// built it -- checked BEFORE accepting a reusable cooked entry, so a cooked texture cached while the
	// build was pending is superseded once the build lands (the ticker broadcasts ArtChanged on
	// completion, prompting this re-resolve). Adoption is skipped during a transition: the participant
	// Prepare/CompletePrepare transaction owns LoadedTextures then, and mutating it here could be
	// discarded or overwritten by Commit. A pending build or typed failure falls through to the cooked
	// path, which is both the transient and the retained fallback.
	if (!bTransitionActive)
	{
		UTexture2D* const Runtime = ResolveRuntimePreWorldTexture(Plan);
		// A runtime build still in flight (not failed) counts as loading (IsTextureLoading).
		uint32 RuntimeDid = 0;
		if (!Runtime && bRuntimeArtReady && RuntimeArtCache && ParsePreWorldSourceDid(Plan.PrimaryPath, RuntimeDid) &&
			!FailedRuntimeArt.Contains(RuntimeDid))
		{
			RuntimeArtInFlight.Add(Asset.PointerHash);
		}
		else
		{
			RuntimeArtInFlight.Remove(Asset.PointerHash);
		}
		if (Runtime)
		{
			State->LoadedTextures.Add(Asset.PointerHash, Runtime);
			State->LoadedCandidateIdentities.Add(Asset.PointerHash, Plan.CandidateIdentity);
			State->LoadedCatalogEpochs.Add(Asset.PointerHash, Plan.CatalogEpoch);
			RebuildStrongTextures();
			return Runtime;
		}
	}
	if (!bCatalogPlan)
	{
		// Runtime build pending or typed-failed: present the missing-art state. During a
		// transition keep whatever is presented; the transaction owns LoadedTextures.
		return bTransitionActive ? State->LoadedTextures.FindRef(Asset.PointerHash) : nullptr;
	}
	if (State->LoadedTextures.Contains(Asset.PointerHash) &&
		FMattekarRenditionCachePolicy::IsReusable(
			State->LoadedCandidateIdentities.FindRef(Asset.PointerHash),
			State->LoadedCatalogEpochs.FindRef(Asset.PointerHash),
			Plan.CandidateIdentity, Plan.CatalogEpoch))
	{
		return State->LoadedTextures.FindRef(Asset.PointerHash);
	}
	if (!bTransitionActive)
	{
		BeginTextureLoad(Asset, 0);
	}
	return State->LoadedTextures.FindRef(Asset.PointerHash);
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcPreWorldArtSubsystem::IsRenditionTransitionActive() const
{
	return State && State->Rendition.IsValid() && State->Rendition->IsTransitionActive();
}

void UAcPreWorldArtSubsystem::ResolveRuntimePreWorldForProof(
	const FAcPreWorldArtAsset& Asset, bool& bOutRuntime, bool& bOutPending,
	bool& bOutBudgetFailure, UTexture2D*& OutRuntimeTexture)
{
	bOutRuntime = false;
	bOutPending = false;
	bOutBudgetFailure = false;
	OutRuntimeTexture = nullptr;
	if (!State || !Asset.IsValid())
	{
		return;
	}
	FAcPreWorldArtPlan Plan;
	if (!BuildTexturePlan(Asset, 0, Plan))
	{
		Plan.PrimaryPath = Asset.LegacyPath;  // Classic: runtime-only, as in ResolveTexture
	}
	uint32 Did = 0;
	if (!ParsePreWorldSourceDid(Plan.PrimaryPath, Did))
	{
		return;
	}
	// Start each drive from a clean per-DID state so the worker build is re-attempted every tick.
	FailedRuntimeArt.Remove(Did);
	if (RuntimeArtPins.Contains(Did))
	{
		if (RuntimeArtCache != nullptr) { RuntimeArtCache->ReleaseRuntimeTexture(Did); }
		RuntimeArtPins.Remove(Did);
	}
	State->LoadedTextures.Remove(Asset.PointerHash);
	UTexture2D* Runtime = ResolveRuntimePreWorldTexture(Plan);
	OutRuntimeTexture = Runtime;
	bOutRuntime = Runtime != nullptr && RuntimeArtPins.Contains(Did);
	bOutPending = Runtime == nullptr && !FailedRuntimeArt.Contains(Did);
	if (Runtime == nullptr && RuntimeArtCache != nullptr)
	{
		EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
		FString FailureError;
		if (RuntimeArtCache->GetRequestFailure(Did, 0, Failure, FailureError))
		{
			bOutBudgetFailure = Failure == EAcRuntimeContentRequestFailure::BudgetPressure;
		}
	}
}
#endif

void UAcPreWorldArtSubsystem::BeginTextureLoad(
	const FAcPreWorldArtAsset& Asset, int32 AttemptIndex)
{
	FAcPreWorldArtPlan Plan;
	if (!BuildTexturePlan(Asset, AttemptIndex, Plan))
	{
		return;
	}
	if (Plan.Paths.IsEmpty())
	{
		return;
	}
	if (const FAcPreWorldArtPendingLoad* Existing = State->PendingLoads.Find(Asset.PointerHash);
		Existing && Existing->Plan.CandidateIdentity == Plan.CandidateIdentity &&
		Existing->Plan.CatalogEpoch == Plan.CatalogEpoch)
	{
		return;
	}
	FMattekarRenditionCacheUsage Usage;
	Usage.PendingLoads = State->PendingLoads.Num();
	FMattekarRenditionCacheUsage Addition;
	Addition.PendingLoads = State->PendingLoads.Contains(Asset.PointerHash) ? 0 : 1;
	if (FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition) !=
		EMattekarRenditionCachePressure::None)
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("Pre-world art: rendition pending-load budget reached; %s deferred"),
			*Asset.PointerHash);
		return;
	}
	FAcPreWorldArtPendingLoad Pending;
	Pending.Plan = Plan;
	Pending.AttemptIndex = AttemptIndex;
	Pending.Handle = State->StreamableManager.RequestAsyncLoad(
		Plan.Paths, FStreamableDelegate::CreateUObject(
			this, &UAcPreWorldArtSubsystem::HandleTextureLoaded,
			Asset.PointerHash, Plan.CandidateIdentity, Plan.CatalogEpoch, AttemptIndex));
	if (Pending.Handle.IsValid())
	{
		State->PendingLoads.Add(Asset.PointerHash, MoveTemp(Pending));
	}
}

void UAcPreWorldArtSubsystem::HandleTextureLoaded(
	FString PointerHashValue, FString CandidateIdentity,
	uint64 CatalogEpoch, int32 AttemptIndex)
{
	if (!State || (State->Rendition.IsValid() && State->Rendition->IsTransitionActive()))
	{
		return;
	}
	FAcPreWorldArtPendingLoad Pending;
	if (!State->PendingLoads.RemoveAndCopyValue(PointerHashValue, Pending) ||
		Pending.Plan.CandidateIdentity != CandidateIdentity ||
		Pending.Plan.CatalogEpoch != CatalogEpoch || Pending.AttemptIndex != AttemptIndex)
	{
		return;
	}
	UObject* Primary = Pending.Plan.PrimaryPath.ResolveObject();
	UTexture2D* Texture = Cast<UTexture2D>(Primary);
	const bool bComplete = Texture && Primary->GetClass()->GetPathName() == AcPreWorldArtPrivate::Texture2DClass &&
		AcPreWorldArtPrivate::IsBundleComplete(Pending.Plan.Paths, Pending.Plan.ExpectedClasses, Pending.Plan.Required);
	if (!bComplete && Pending.Plan.bCatalogCandidate && AttemptIndex == 0)
	{
		RecordFailedCatalogCandidate(PointerHashValue, CandidateIdentity, CatalogEpoch);
		RetryWithoutFailedCandidate(PointerHashValue, Pending.Plan.ResidentKey);
		return;
	}
	FMattekarRenditionCacheUsage Usage;
	Usage.Entries = State->LoadedTextures.Num() -
		(State->LoadedTextures.Contains(PointerHashValue) ? 1 : 0);
	for (const TPair<FString, UTexture2D*>& Entry : State->LoadedTextures)
	{
		if (Entry.Key != PointerHashValue)
		{
			Usage.StrongReferenceBytes +=
				FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Entry.Value);
		}
	}
	FMattekarRenditionCacheUsage Addition;
	Addition.Entries = 1;
	Addition.StrongReferenceBytes =
		FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Texture);
	const EMattekarRenditionCachePressure Pressure =
		FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition);
	if (Pressure != EMattekarRenditionCachePressure::None)
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("Pre-world art: rejected %s under rendition cache pressure %u"),
			*PointerHashValue, static_cast<uint8>(Pressure));
		if (Pending.Plan.bCatalogCandidate && AttemptIndex == 0)
		{
			RecordFailedCatalogCandidate(PointerHashValue, CandidateIdentity, CatalogEpoch);
			RetryWithoutFailedCandidate(PointerHashValue, Pending.Plan.ResidentKey);
		}
		return;
	}
	State->LoadedTextures.Add(PointerHashValue, bComplete ? Texture : nullptr);
	State->LoadedCandidateIdentities.Add(PointerHashValue, CandidateIdentity);
	State->LoadedCatalogEpochs.Add(PointerHashValue, CatalogEpoch);
	State->LoadedHandles.Add(PointerHashValue, Pending.Handle);
	RebuildStrongTextures();
	++State->Generation;
	ArtChanged.Broadcast();
}

void UAcPreWorldArtSubsystem::RetryWithoutFailedCandidate(
	const FString& PointerHashValue, uint64 ResidentKey)
{
	if (const FString* Hash = State->HashesByResidentKey.Find(ResidentKey))
	{
		if (const FAcPreWorldArtAsset* Asset =
			FAcPreWorldArtRenditionParticipant::FindAsset(*this, *Hash))
		{
			BeginTextureLoad(*Asset, 1);
		}
	}
	// With no further package candidate there is nothing to load; the Classic runtime
	// texture is served on re-resolve, so ask the screens to resolve again now rather than
	// on some unrelated later refresh.
	if (!State->PendingLoads.Contains(PointerHashValue))
	{
		++State->Generation;
		ArtChanged.Broadcast();
	}
}

void UAcPreWorldArtSubsystem::RecordFailedCatalogCandidate(
	const FString& PointerHashValue, const FString& CandidateIdentity,
	uint64 CatalogEpoch)
{
	if (State->FailedCatalogEpoch != CatalogEpoch)
	{
		State->FailedCatalogEpoch = CatalogEpoch;
		State->FailedCandidateIdentities.Reset();
	}
	FMattekarRenditionCacheUsage Usage;
	Usage.NegativeEntries = AcPreWorldArtPrivate::CountFailedCandidateIdentities(State->FailedCandidateIdentities);
	FMattekarRenditionCacheUsage Addition;
	const TSet<FString>* Existing = State->FailedCandidateIdentities.Find(PointerHashValue);
	Addition.NegativeEntries = Existing && Existing->Contains(CandidateIdentity) ? 0 : 1;
	if (FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition) ==
		EMattekarRenditionCachePressure::NegativeEntryLimit)
	{
		if (EvictFailedCandidateIdentity(
			State->FailedCandidateIdentities, PointerHashValue))
		{
			UE_LOG(LogAcCharacter, Display,
				TEXT("Pre-world art: evicted one negative rendition entry under cache pressure"));
		}
	}
	State->FailedCandidateIdentities.FindOrAdd(PointerHashValue).Add(CandidateIdentity);
}

void UAcPreWorldArtSubsystem::RebuildStrongTextures()
{
	State->StrongTextures.Reset();
	for (const TPair<FString, UTexture2D*>& Entry : State->LoadedTextures)
	{
		if (Entry.Value)
		{
			State->StrongTextures.Emplace(Entry.Value);
		}
	}
}

void UAcPreWorldArtSubsystem::RegisterRenditionParticipant()
{
	if (!State || !State->Rendition.IsValid() || State->Participant.IsValid())
	{
		return;
	}
	State->Participant = MakeShared<FAcPreWorldArtRenditionParticipant>(*this);
	FString Error;
	if (!State->Rendition->RegisterParticipant(State->Participant.ToSharedRef(), Error))
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("[preworld] failed to register rendition participant: %s"), *Error);
		State->Participant.Reset();
	}
}

void UAcPreWorldArtSubsystem::UnregisterRenditionParticipant()
{
	if (!State || !State->Rendition.IsValid() || !State->Participant.IsValid())
	{
		return;
	}
	FString Error;
	if (!State->Rendition->UnregisterParticipant(State->Participant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcCharacter, Warning,
			TEXT("[preworld] failed to unregister rendition participant: %s"), *Error);
	}
	State->Participant.Reset();
}

uint64 UAcPreWorldArtSubsystem::GetGeneration() const
{
	return State ? State->Generation : 0;
}
