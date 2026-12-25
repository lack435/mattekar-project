#include "AcWinterFestiveDomain.h"

#include "AcSeasonAssets.h"
#include "AcAssetLibrary.h"
#include "AcAuthoredPropComponent.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDungeonAmbientChannels.h"
#include "AcEffectsDomain.h"
#include "AcExteriorLightSchedule.h"
#include "AcFlameFlicker.h"
#include "AcHoltburgDetailMesh.h"
#include "AcLightingController.h"
#include "AcObjectMirror.h"
#include "AcParticleCells.h"
#include "AcPlacedContent.h"
#include "AcPresentationFrame.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSeasonDomain.h"
#include "AcWinterWindowLightComponent.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "ac_bridge_protocol.h"
#include "Util/AcFrameMath.h"
#include "Util/AcWinterWindows.h"

#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CoreGlobals.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Templates/UnrealTemplate.h"

static TAutoConsoleVariable<float> CVarWindowWeightOverride(
	TEXT("ac.Seasons.WindowGlow"), -1.0f,
	TEXT("Lookdev override of the winter window lamps' weight: -1 follows the sun (dark by day, up through the late ")
	TEXT("afternoon, full at night), 0..1 holds it. Winter must still be effective, and indoors still holds them dark."),
	ECVF_Default);

static FString FestiveDataPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Seasons"),
		TEXT("winter_festive_v1.json")) : FString();
}

void UAcWinterFestiveDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Season = Owner.GetDomain<UAcSeasonDomain>();
	Streamer = Owner.GetDomain<UAcWorldStreamer>();
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	Effects = Owner.GetDomain<UAcEffectsDomain>();
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	LoadPlacements();
}

void UAcWinterFestiveDomain::LoadPlacements()
{
	DestroyAll();
	Placements.Reset();
	FString Text;
	TArray<FString> Errors;
	const FString Path = FestiveDataPath();
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Text, *Path) ||
		!AcWinterFestive::Parse(Text, Placements, Errors))
	{
		UE_LOG(LogAcBridge, Warning, TEXT("Winter festive: no placements from %s"), *Path);
	}
	// A hosted piece whose art has not landed yet stands nothing; say so once rather than on every tick.
	Placements.RemoveAll([&Errors](const AcWinterFestive::FPlacement& Row)
	{
		const FString* Missing = Row.Meshes.FindByPredicate([](const FString& Path)
		{
			return !FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(Path));
		});
		if (Missing)
		{
			Errors.Add(FString::Printf(TEXT("no mesh %s; its row stands nothing"), **Missing));
		}
		return Missing != nullptr;
	});
	for (const FString& Error : Errors)
	{
		UE_LOG(LogAcBridge, Warning, TEXT("Winter festive: %s"), *Error);
	}
	Standing.SetNum(Placements.Num());
	Anchors.SetNum(Placements.Num());
	HostedPieces.SetNum(Placements.Num());
}

void UAcWinterFestiveDomain::Deinitialize()
{
	OnBridgeLost();
	GlassGlow = nullptr;
	ScreenGlow = nullptr;
	Subsystem = nullptr;
	Season = nullptr;
	Streamer = nullptr;
	Assets = nullptr;
	Effects = nullptr;
	Mirror = nullptr;
}

void UAcWinterFestiveDomain::OnBridgeLost()
{
	DestroyAll();
	ApplyWindows(0.0f);
	Panes.Reset();
}

void UAcWinterFestiveDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const EAcSeason Active = Ctx.bInWorld && Season ? Season->GetEffectiveSeason() : EAcSeason::Default;
	const bool bWinter = Active == EAcSeason::Winter;
	TickFrame = Ctx.Frame;
	if (MountRequest)
	{
		UE_LOG(LogAcBridge, Display, TEXT("ac.Seasons.FestiveMount: %s"), *DescribeMount(*MountRequest));
		MountRequest.Reset();
	}
	float Weight = 0.0f;
	if (bWinter)
	{
		Weight = Season->GetWinterWeight();
	}
	else if (Active == EAcSeason::Spring)
	{
		Weight = Season->GetSpringWeight();
	}
	else if (Active == EAcSeason::Autumn)
	{
		Weight = Season->GetAutumnWeight();
	}
	// Default also names the fallback in Original View and outside the world. Neither can host shades.
	const bool bAllowDefault = Ctx.bInWorld && Season && Season->GetInputs().bRemasteredWorldArt &&
		!Season->GetInputs().bOriginalView;
	TickPlacements(Active, Weight, bAllowDefault);
	TickFrame = nullptr;
	TickWindows(Ctx, bWinter, Dt);
}

void UAcWinterFestiveDomain::TickPlacements(EAcSeason Active, float Weight, bool bAllowDefault)
{
	PlacedSeason = Active;
	PlacedWeight = Weight;
	bPlacedDefault = bAllowDefault;
	auto IsBuilt = [this](uint32 Block) { return Streamer && Streamer->IsLandblockSceneBuilt(Block); };
	Reconcile([&](uint32 Block) { return Active == EAcSeason::Winter && IsBuilt(Block); },
		[this](const AcWinterFestive::FPlacement& Row) { return Spawn(Row); });
	ReconcileHosted(Active, Weight, bAllowDefault, IsBuilt,
		[this](const AcWinterFestive::FPlacement& Row) { return FindHostAnchor(Row); },
		[this](const AcWinterFestive::FPlacement& Row, USceneComponent& Anchor) { return SpawnHosted(Row, Anchor); });
}

void UAcWinterFestiveDomain::Reconcile(TFunctionRef<bool(uint32)> IsWanted,
	TFunctionRef<AActor*(const AcWinterFestive::FPlacement&)> SpawnActor)
{
	for (int32 Index = 0; Index < Placements.Num(); ++Index)
	{
		const AcWinterFestive::FPlacement& Row = Placements[Index];
		if (Row.bHosted)
		{
			continue;
		}
		if (!IsWanted(Row.Landblock))
		{
			if (AActor* Actor = Standing[Index].Get())
			{
				Actor->Destroy();
				Standing[Index].Reset();
			}
		}
		else if (!Standing[Index].IsValid())
		{
			Standing[Index] = SpawnActor(Row);
		}
	}
}

void UAcWinterFestiveDomain::ReconcileHosted(EAcSeason Active, float Weight, bool bAllowDefault,
	TFunctionRef<bool(uint32)> IsWanted,
	TFunctionRef<USceneComponent*(const AcWinterFestive::FPlacement&)> FindAnchor,
	TFunctionRef<AActor*(const AcWinterFestive::FPlacement&, USceneComponent&)> SpawnActor)
{
	if (HostedPieces.Num() != Placements.Num())
	{
		HostedPieces.SetNum(Placements.Num());
	}
	const uint8 EffectsRendition = Assets ? Assets->GetRequestedEffectsRendition() : 0;
	const float FlickerStrength = AcFlameFlicker::Strength();
	const uint32 FlickerStride = AcFlameFlicker::Stride();
	const uint32 CurrentFlickerSlot = FlickerTick++ % FlickerStride;
	const float GlowExposureComp = UAcLightingController::GetGlowExposureCompensation();
	const uint32 SpawnSlot = SpawnTick++ % AcWinterFestive::SpawnSpreadTicks;
	for (int32 Index = 0; Index < Placements.Num(); ++Index)
	{
		const AcWinterFestive::FPlacement& Row = Placements[Index];
		if (!Row.bHosted)
		{
			continue;
		}
		const bool bWanted = IsRowInSeason(Row, Active, Weight, bAllowDefault) && IsWanted(Row.Landblock);
		AActor* Piece = Standing[Index].Get();
		const USceneComponent* Anchor = Anchors[Index].Get();
		// The piece comes down with its host: unstreamed, hidden, or its remastered part gone.
		if (Piece && (!bWanted || !Anchor || !IsAnchorShown(*Anchor) || !Piece->GetRootComponent() ||
			Piece->GetRootComponent()->GetAttachParent() != Anchor))
		{
			Piece->Destroy();
			Piece = nullptr;
		}
		if (!Piece)
		{
			Standing[Index].Reset();
			Anchors[Index].Reset();
			HostedPieces[Index] = FHostedPieceState{};
			const bool bSpawnDue = Row.Season == EAcSeason::Default || Weight >= AcWinterFestive::SpawnSpreadWeight ||
				Index % AcWinterFestive::SpawnSpreadTicks == SpawnSlot;
			USceneComponent* Found = bWanted && bSpawnDue ? FindAnchor(Row) : nullptr;
			if (Found && IsAnchorShown(*Found))
			{
				Piece = SpawnActor(Row, *Found);
				Standing[Index] = Piece;
				Anchors[Index] = Piece ? Found : nullptr;
			}
		}
		if (Piece)
		{
			FHostedPieceState& State = HostedPieces[Index];
			if (!State.bInitialized)
			{
				InitHostedPieceState(*Piece, Row, Anchors[Index].Get(), State);
			}
			if (Row.bDissolve)
			{
				// Dissolve the shades before the midpoint, then reveal the incoming dressing.
				const float Fade = Row.Season == EAcSeason::Default ? Weight / AcWinterFestive::PieceShowWeight :
					FMath::Min(1.0f, (1.0f - Weight) / (1.0f - AcWinterFestive::PieceShowWeight));
				if (State.LastEffective != Fade)
				{
					for (const TWeakObjectPtr<USceneComponent>& WeakMesh : State.Meshes)
					{
						if (UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(WeakMesh.Get()))
						{
							Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::DressingFade, Fade);
						}
					}
					State.LastEffective = Fade;
				}
				continue;
			}
			const float LitFraction = (State.Light.IsValid() || !State.GlowMeshes.IsEmpty())
				? AcExteriorLightSchedule::CurrentLitFraction(State.DuskFraction, EffectsRendition)
				: 0.0f;
			ApplyHostedWeight(*Piece, State, Weight, LitFraction, FlickerStrength, FlickerStride,
				CurrentFlickerSlot, GlowExposureComp);
		}
	}
}

bool UAcWinterFestiveDomain::IsRowInSeason(const AcWinterFestive::FPlacement& Row, EAcSeason Active, float Weight,
	bool bAllowDefault)
{
	const bool bDefaultPhase = bAllowDefault && Weight < AcWinterFestive::PieceShowWeight;
	return Row.Season == EAcSeason::Default ? bDefaultPhase :
		Row.Season == Active && !(bDefaultPhase && Row.bSharesDefaultHost);
}

bool UAcWinterFestiveDomain::IsAnchorShown(const USceneComponent& Anchor)
{
	const AActor* Host = Anchor.GetOwner();
	if (!Anchor.IsRegistered() || !Anchor.IsVisible() || !IsValid(Host) || Host->IsHidden())
	{
		return false;
	}
	// A drawn part is a mesh holding real art: a bare pivot or a mesh without render data draws nothing, and an
	// engine placeholder (the mirror's cube for a missing model) is no remaster.
	const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(&Anchor);
	const UStaticMesh* Asset = Mesh ? Mesh->GetStaticMesh() : nullptr;
	return Asset && Asset->HasValidRenderData() && !Asset->GetPathName().StartsWith(TEXT("/Engine/"));
}

static const FName FestivePieceTag(TEXT("MattekarFestivePiece"));
static const FName FestiveGlowTag(TEXT("MattekarFestiveGlow"));

void UAcWinterFestiveDomain::InitHostedPieceState(AActor& Piece, const AcWinterFestive::FPlacement& Placement,
	const USceneComponent* Anchor, FHostedPieceState& OutState)
{
	OutState = FHostedPieceState{};
	OutState.bInitialized = true;
	Piece.ForEachComponent<USceneComponent>(false, [&](USceneComponent* Component)
	{
		if (!Component->ComponentHasTag(FestivePieceTag))
		{
			return;
		}
		if (UPointLightComponent* Light = Cast<UPointLightComponent>(Component))
		{
			OutState.Light = Light;
			return;
		}
		OutState.Meshes.Add(Component);
		if (UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(Component))
		{
			const UStaticMesh* StaticMesh = MeshComponent->GetStaticMesh();
			if (MeshComponent->ComponentHasTag(FestiveGlowTag) ||
				(StaticMesh && AcWinterFestive::IsGlowMeshName(StaticMesh->GetName())))
			{
				OutState.GlowMeshes.Add(MeshComponent);
			}
		}
	});
	if (OutState.Light.IsValid())
	{
		OutState.BaseIntensityCd = Placement.Light.bPresent
			? Placement.Light.IntensityCd
			: AcWinterFestive::DefaultLanternIntensityCd;
	}
	const AActor* Host = Anchor ? Anchor->GetOwner() : nullptr;
	uint32 PhaseSeed = OutState.Light.IsValid() ? OutState.Light->GetUniqueID() : Piece.GetUniqueID();
	if (Host && AcExteriorLightSchedule::OwnsScheduledLight(*Host))
	{
		// A shade mounted on a street lamp shares the lamp's dusk timing and flicker phase.
		OutState.DuskFraction = AcExteriorLightSchedule::DuskFraction(*Host);
		TInlineComponentArray<ULightComponent*> HostLights(Host);
		for (const ULightComponent* HostLight : HostLights)
		{
			if (HostLight->ComponentHasTag(AcExteriorLightSchedule::LightTag))
			{
				PhaseSeed = HostLight->GetUniqueID();
				break;
			}
		}
	}
	else
	{
		const UWorld* World = Piece.GetWorld();
		const FVector Absolute = Piece.GetActorLocation() + (World ? FVector(World->OriginLocation) : FVector::ZeroVector);
		OutState.DuskFraction = AcExteriorLightSchedule::DuskFraction(Absolute);
	}
	OutState.FlickerPhase = static_cast<float>(PhaseSeed % 628u) * 0.01f;
	OutState.FlickerSlot = NextFlickerSlot++;
}

void UAcWinterFestiveDomain::ApplyHostedWeight(AActor& Piece, FHostedPieceState& State, float Weight,
	float LitFraction, float FlickerStrength, uint32 FlickerStride, uint32 CurrentFlickerSlot, float GlowExposureComp)
{
	const bool bShow = Weight >= AcWinterFestive::PieceShowWeight;
	if (!State.bShownApplied || bShow != State.bShown)
	{
		for (const TWeakObjectPtr<USceneComponent>& WeakMesh : State.Meshes)
		{
			if (USceneComponent* Mesh = WeakMesh.Get())
			{
				Mesh->SetVisibility(bShow);
			}
		}
		State.bShown = bShow;
		State.bShownApplied = true;
	}
	UPointLightComponent* Light = State.Light.Get();
	if (!Light && State.GlowMeshes.IsEmpty())
	{
		return;
	}
	const float Effective = FMath::Max(0.0f, Weight * LitFraction);
	if (Effective <= 0.0f)
	{
		if (!State.bLitApplied || State.LastEffective > 0.0f)
		{
			if (Light)
			{
				Light->SetIntensity(0.0f);
				Light->SetVisibility(false);
			}
			for (const TWeakObjectPtr<UStaticMeshComponent>& WeakGlow : State.GlowMeshes)
			{
				if (UStaticMeshComponent* Glow = WeakGlow.Get())
				{
					Glow->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterLanternGlow, 0.0f);
				}
			}
			State.bLitApplied = true;
			State.LastEffective = 0.0f;
			State.LastFlickerStrength = FlickerStrength;
			State.LastGlowComp = GlowExposureComp;
		}
		return;
	}
	const bool bForce = !State.bLitApplied || State.LastEffective <= 0.0f ||
		!FMath::IsNearlyEqual(Effective, State.LastEffective, 1e-4f) ||
		!FMath::IsNearlyEqual(FlickerStrength, State.LastFlickerStrength, 1e-4f) ||
		(!State.GlowMeshes.IsEmpty() && !FMath::IsNearlyEqual(GlowExposureComp, State.LastGlowComp, 1e-4f));
	const bool bFlickerDue = FlickerStrength > 0.0f &&
		(GIsAutomationTesting || (State.FlickerSlot % FlickerStride == CurrentFlickerSlot));
	if (!bForce && !bFlickerDue)
	{
		return;
	}
	float FlickerFactor = 1.0f;
	if (FlickerStrength > 0.0f)
	{
		const UWorld* World = Piece.GetWorld();
		const double TimeSeconds = World ? World->GetTimeSeconds() : 0.0;
		FlickerFactor = FMath::Max(0.0f, 1.0f + FlickerStrength * AcFlameFlicker::Wave(TimeSeconds, State.FlickerPhase));
	}
	if (Light)
	{
		Light->SetVisibility(true);
		Light->SetIntensity(State.BaseIntensityCd * Effective * FlickerFactor);
	}
	if (!State.GlowMeshes.IsEmpty())
	{
		const float GlowDrive = Effective * FlickerFactor * GlowExposureComp * 100.0f;
		for (const TWeakObjectPtr<UStaticMeshComponent>& WeakGlow : State.GlowMeshes)
		{
			if (UStaticMeshComponent* Glow = WeakGlow.Get())
			{
				Glow->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterLanternGlow, GlowDrive);
			}
		}
	}
	State.bLitApplied = true;
	State.LastEffective = Effective;
	State.LastFlickerStrength = FlickerStrength;
	State.LastGlowComp = GlowExposureComp;
}

FName UAcWinterFestiveDomain::HostPartName(const USceneComponent& Component)
{
	const FName Name = Component.GetFName();
	if (!AcWinterFestive::IsGeneratedName(Name, *Component.GetClass()))
	{
		return Name;
	}
	const AActor* Owner = Component.GetOwner();
	if (Owner && Owner->GetRootComponent() == &Component)
	{
		return AcWinterFestive::ShellPart;
	}
	if (Component.ComponentHasTag(AcHoltburgDetailMesh::DetailTag))
	{
		return AcHoltburgDetailMesh::DetailTag;
	}
	const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(&Component);
	const UStaticMesh* Asset = Mesh ? Mesh->GetStaticMesh() : nullptr;
	return Asset && !AcWinterFestive::IsGeneratedName(Asset->GetFName(), *Asset->GetClass()) ? Asset->GetFName() : NAME_None;
}

USceneComponent* UAcWinterFestiveDomain::FindHostPart(const AActor& Host, FName Part)
{
	TInlineComponentArray<USceneComponent*> Components(&Host);
	USceneComponent* const* Found = Components.FindByPredicate([Part](const USceneComponent* Component)
	{
		return HostPartName(*Component) == Part;
	});
	return Found ? *Found : nullptr;
}

USceneComponent* UAcWinterFestiveDomain::FindHostAnchor(const AcWinterFestive::FPlacement& Placement) const
{
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !Streamer)
	{
		return nullptr;
	}
	TArray<AActor*> Hosts;
	TArray<FVector> AtAcLocal;
	// A server object the mirror draws: the bridge frame names its setup and where it stands in its landblock.
	if (TickFrame && Mirror)
	{
		const uint32 Count = FMath::Min<uint32>(TickFrame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcObject& Object = TickFrame->objects[Index];
			if (Object.setup_id != Placement.Host.ModelId || (Object.cell_id >> 16) != Placement.Landblock)
			{
				continue;
			}
			if (AActor* Actor = Mirror->FindMirroredActor(Object.object_id))
			{
				Hosts.Add(Actor);
				AtAcLocal.Add(FVector(Object.origin.x, Object.origin.y, Object.origin.z));
			}
		}
	}
	// A static placement the streamer built, back into landblock-local AC metres (AcWorldToUe inverted).
	TArray<AActor*> Statics;
	Streamer->FindSceneActors(Placement.Landblock, Placement.Host.ModelId, Statics);
	const FVector Origin(World->OriginLocation);
	const FVector Block(static_cast<double>((Placement.Landblock >> 8) & 0xFFu) * AcUtil::AcLandblockMeters,
		static_cast<double>(Placement.Landblock & 0xFFu) * AcUtil::AcLandblockMeters, 0.0);
	for (AActor* Host : Statics)
	{
		const FVector Ue = Host->GetActorLocation() + Origin;
		Hosts.Add(Host);
		AtAcLocal.Add(FVector(Ue.X, -Ue.Y, Ue.Z) / AcUtil::AcToUe - Block);
	}
	const int32 Match = AcWinterFestive::MatchHost(Placement, AtAcLocal);
	if (Match == INDEX_NONE)
	{
		return nullptr;
	}
	AActor* Host = Hosts[Match];
	if (Placement.Host.Part.IsNone())
	{
		return Host->GetRootComponent();
	}
	return FindHostPart(*Host, Placement.Host.Part);
}

AActor* UAcWinterFestiveDomain::SpawnHosted(const AcWinterFestive::FPlacement& Placement, USceneComponent& Anchor)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World)
	{
		return nullptr;
	}
	TArray<UStaticMesh*> Meshes;
	Meshes.Reserve(Placement.Meshes.Num());
	const bool bAsyncMeshLoad = FApp::CanEverRender() && UAssetManager::IsInitialized();
	bool bPendingMeshes = false;
	for (const FString& Path : Placement.Meshes)
	{
		const FSoftObjectPath SoftPath(Path);
		UStaticMesh* Mesh = Cast<UStaticMesh>(SoftPath.ResolveObject());
		if (!Mesh)
		{
			if (bAsyncMeshLoad && SoftPath.IsValid())
			{
				TSharedPtr<FStreamableHandle>& Handle = HostedMeshLoads.FindOrAdd(SoftPath);
				if (!Handle)
				{
					Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(SoftPath);
					Mesh = Cast<UStaticMesh>(SoftPath.ResolveObject());
				}
				if (!Mesh)
				{
					if (Handle && Handle->HasLoadCompleted())
					{
						// Load finished and the asset is missing; let the host keep its plain look.
						return nullptr;
					}
					bPendingMeshes = true;
					continue;
				}
			}
			else
			{
				Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
				if (!Mesh)
				{
					// Missing art stands nothing: the host keeps its plain look.
					return nullptr;
				}
			}
		}
		Meshes.Add(Mesh);
	}
	if (bPendingMeshes)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* Piece = World->SpawnActor<AActor>(AActor::StaticClass(), Anchor.GetComponentTransform(), Params);
	if (!Piece)
	{
		return nullptr;
	}
	USceneComponent* Root = NewObject<USceneComponent>(Piece);
	Piece->SetRootComponent(Root);
	Root->SetMobility(Anchor.Mobility);
	// The piece keeps its own size on a scaled or mirrored host; its mount is in the host's frame.
	Root->SetAbsolute(false, false, true);
	Root->SetupAttachment(&Anchor);
	Root->SetRelativeTransform(AcWinterFestive::MountTransform(Placement));
	Root->RegisterComponent();
	// The frame and its glowing paper are separate components. Give both the
	// same phase even across an origin shift, without a third MPC on the wick.
	const FVector Mount = Root->GetComponentLocation() + FVector(World->OriginLocation);
	const float SwingPhase = static_cast<float>(FMath::Fmod(0.014 * Mount.X + 0.022 * Mount.Y, UE_TWO_PI));
	UStaticMesh* FirstGlowMesh = nullptr;
	for (UStaticMesh* Mesh : Meshes)
	{
		const bool bGlowMesh = AcWinterFestive::IsGlowMeshName(Mesh->GetName());
		if (bGlowMesh && !FirstGlowMesh)
		{
			FirstGlowMesh = Mesh;
		}
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Piece);
		Component->SetMobility(Anchor.Mobility);
		Component->SetStaticMesh(Mesh);
		// Cosmetic: nothing collides with it, the camera included, and nothing picks it.
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetGenerateOverlapEvents(false);
		Component->SetCanEverAffectNavigation(false);
		Component->SetCastShadow(false);
		Component->SetAffectDistanceFieldLighting(false);
		Component->SetAffectDynamicIndirectLighting(false);
		Component->bVisibleInRayTracing = false;
		Component->ComponentTags.Add(FestivePieceTag);
		Component->SetupAttachment(Root);
		if (Placement.Season == EAcSeason::Winter)
		{
			Component->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterSwingPhase, SwingPhase);
			if (bGlowMesh)
			{
				// This slot drives M_WinterWick / M_WinterGlass emissive in step with the lamp schedule and flicker.
				Component->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterLanternGlow, 0.0f);
				Component->ComponentTags.Add(FestiveGlowTag);
			}
		}
		AcDungeonAmbientChannels::SelectProp(*Component);
		Component->RegisterComponent();
		if (Streamer && (Placement.Season == EAcSeason::Winter || Placement.bDissolve))
		{
			// These transient actors arrive after the host's placement weather pass.
			Streamer->ApplySurfaceWeatherMaterials(Component, Placement.Landblock);
			if (Placement.Season == EAcSeason::Winter)
			{
				Streamer->BindWinterCapAffinity(*Component);
			}
		}
	}
	// A host that carries its own light (a lamp post) lights its dressing: the piece's light is for a dark host.
	TInlineComponentArray<ULightComponent*> HostLights(Anchor.GetOwner());
	const bool bHostLit = HostLights.ContainsByPredicate([](const ULightComponent* Light)
	{
		return Light->IsRegistered() && Light->IsVisible();
	});
	const bool bDerivedLanternLight = Placement.Season == EAcSeason::Winter && FirstGlowMesh != nullptr;
	if ((Placement.Light.bPresent || bDerivedLanternLight) && !bHostLit)
	{
		const FLinearColor Color = Placement.Light.bPresent ? Placement.Light.Color : AcWinterFestive::DefaultLanternColor;
		const float RadiusM = Placement.Light.bPresent ? Placement.Light.RadiusM : AcWinterFestive::DefaultLanternRadiusM;
		FVector LocalOffset = FVector::ZeroVector;
		if (Placement.Light.bPresent)
		{
			LocalOffset = FVector(Placement.Light.Offset.X, -Placement.Light.Offset.Y,
				Placement.Light.Offset.Z) * AcUtil::AcToUe;
		}
		else if (FirstGlowMesh)
		{
			const FBox GlowBounds = FirstGlowMesh->GetBoundingBox();
			if (GlowBounds.IsValid)
			{
				LocalOffset = GlowBounds.GetCenter();
			}
		}
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Piece);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetLightColor(Color);
		Light->SetAttenuationRadius(RadiusM * AcUtil::AcToUe);
		Light->SetSourceRadius(AcWinterFestive::DefaultLanternSourceRadiusCm);
		Light->SetCastShadows(false);
		Light->SetVolumetricScatteringIntensity(0.0f);
		Light->bAffectTranslucentLighting = false;
		Light->MaxDrawDistance = AcWinterFestive::LanternLightMaxDrawDistanceCm;
		Light->MaxDistanceFadeRange = AcWinterFestive::LanternLightFadeRangeCm;
		Light->SetIntensity(0.0f);
		Light->SetVisibility(false);
		Light->SetRelativeLocation(LocalOffset);
		Light->ComponentTags.Add(FestivePieceTag);
		Light->SetupAttachment(Root);
		Light->RegisterComponent();
	}
	return Piece;
}

void UAcWinterFestiveDomain::RequestMount(uint32 Landblock, uint32 HostModelId, FName Part, const FVector& At)
{
	AcWinterFestive::FPlacement Probe;
	Probe.Landblock = Landblock;
	Probe.Host.ModelId = HostModelId;
	Probe.Host.At = At;
	Probe.Host.WithinM = 8.0f;
	Probe.Host.Part = Part;
	// The mirrored hosts are named by the bridge frame, which only a tick holds.
	MountRequest = Probe;
}

FString UAcWinterFestiveDomain::DescribeMount(const AcWinterFestive::FPlacement& Probe) const
{
	const USceneComponent* Anchor = FindHostAnchor(Probe);
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!Anchor && !Probe.Host.Part.IsNone())
	{
		// The host stands but not that part: name the parts it has.
		AcWinterFestive::FPlacement Whole = Probe;
		Whole.Host.Part = NAME_None;
		if (const USceneComponent* Root = FindHostAnchor(Whole))
		{
			FString Parts;
			TInlineComponentArray<USceneComponent*> Components(Root->GetOwner());
			for (const USceneComponent* Component : Components)
			{
				const FName Name = HostPartName(*Component);
				if (!Name.IsNone())
				{
					Parts += FString::Printf(TEXT(" %s%s"), *Name.ToString(), Component->IsVisible() ? TEXT("") : TEXT("(hidden)"));
				}
			}
			return FString::Printf(TEXT("host 0x%08X has no part %s; its parts:%s"), Probe.Host.ModelId,
				*Probe.Host.Part.ToString(), *Parts);
		}
	}
	if (!Anchor || !World)
	{
		// Name what of that model the frame does hold, so a wrong spot or landblock is plain.
		FString Seen;
		const uint32 Count = TickFrame ? FMath::Min<uint32>(TickFrame->header.object_count, AC_BRIDGE_MAX_OBJECTS) : 0u;
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcObject& Object = TickFrame->objects[Index];
			if (Object.setup_id == Probe.Host.ModelId)
			{
				Seen += FString::Printf(TEXT(" 0x%08X in 0x%08X at [%.3f, %.3f, %.3f]%s;"), Object.object_id,
					Object.cell_id, Object.origin.x, Object.origin.y, Object.origin.z,
					Mirror && Mirror->FindMirroredActor(Object.object_id) ? TEXT("") : TEXT(" (not drawn)"));
			}
		}
		return FString::Printf(TEXT("no host 0x%08X within 8 m of [%.3f, %.3f, %.3f] in 0x%04X; the frame has%s"),
			Probe.Host.ModelId, Probe.Host.At.X, Probe.Host.At.Y, Probe.Host.At.Z, Probe.Landblock,
			Seen.IsEmpty() ? TEXT(" none") : *Seen);
	}
	const FVector Block(static_cast<double>((Probe.Landblock >> 8) & 0xFFu) * AcUtil::AcLandblockMeters,
		static_cast<double>(Probe.Landblock & 0xFFu) * AcUtil::AcLandblockMeters, 0.0);
	const FVector Local =
		Anchor->GetComponentTransform().InverseTransformPosition(AcUtil::AcWorldToUe(Block + Probe.Host.At, World));
	const FVector HostUe = Anchor->GetOwner()->GetActorLocation() + FVector(World->OriginLocation);
	const FVector HostAc = FVector(HostUe.X, -HostUe.Y, HostUe.Z) / AcUtil::AcToUe - Block;
	return FString::Printf(TEXT("host 0x%08X at [%.3f, %.3f, %.3f] on %s: \"mount\": [%.3f, %.3f, %.3f]"),
		Probe.Host.ModelId, HostAc.X, HostAc.Y, HostAc.Z, *HostPartName(*Anchor).ToString(), Local.X / AcUtil::AcToUe,
		-Local.Y / AcUtil::AcToUe, Local.Z / AcUtil::AcToUe);
}

void UAcWinterFestiveDomain::RegisterExteriorGlass(UStaticMeshComponent& Mesh)
{
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	if (!Asset)
	{
		return;
	}
	const TArray<FStaticMaterial>& Materials = Asset->GetStaticMaterials();
	for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
	{
		TStringBuilder<128> Name;
		Materials[Slot].MaterialSlotName.AppendString(Name);
		const FStringView SlotName = Name.ToView();
		const bool bPaper = SlotName == TEXT("SHO_screen_paper") || SlotName == TEXT("SHO_exterior_screen_paper");
		if (bPaper || SlotName.Contains(TEXT("08000724")) || SlotName.Contains(TEXT("080008E0")))
		{
			Panes.Add(FPane{&Mesh, Slot, bPaper});
		}
	}
}

void UAcWinterFestiveDomain::TickWindows(const FAcFrameContextV2& Ctx, bool bWinter, float Dt)
{
	// Indoors the room keeps its own look: the lamps are for the street.
	if ((!bWinter && !Ctx.bCharacterScene) || Ctx.WorldPresentation().bInEnvCell)
	{
		ApplyWindows(0.0f);
		return;
	}
	const float Override = CVarWindowWeightOverride.GetValueOnGameThread();
	const float Target = Override >= 0.0f ? FMath::Min(Override, 1.0f)
		: AcWinterWindows::DuskWeight(UAcLightingController::GetSunHeight());
	// The towns behind character select (#9476) have their lamps lit in every season, and at once.
	ApplyWindows(Ctx.bCharacterScene ? Target : AcWinterWindows::Ease(WindowWeight, Target * Season->GetWinterWeight(), Dt));
}

void UAcWinterFestiveDomain::ApplyWindows(float Weight)
{
	WindowWeight = Weight;
	Panes.RemoveAllSwap([](const FPane& Pane) { return !Pane.Mesh.IsValid(); });
	if (Weight > 0.0f && !GlassGlow)
	{
		GlassGlow = LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::WinterWindowGlowMaterial);
		ScreenGlow = LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::WinterScreenGlowMaterial);
	}
	for (FPane& Pane : Panes)
	{
		UMaterialInterface* Glow = Pane.bPaper ? ScreenGlow.Get() : GlassGlow.Get();
		const bool bLight = Weight > 0.0f && Glow;
		if (bLight != Pane.bApplied)
		{
			UMaterialInterface* Current = Pane.Mesh->GetOverlayMaterial(true, Pane.Slot);
			if (bLight ? !Current : Current == Glow)
			{
				Pane.Mesh->SetOverlayMaterial(bLight ? Glow : nullptr, true, Pane.Slot);
			}
			Pane.bApplied = bLight && !Current;
		}
	}
	// Lit lamps follow the exposure ramp every tick; dark ones are settled once and then skip.
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World && (WindowWeight > 0.0f || LitWindows > 0))
	{
		LitWindows = UAcWinterWindowLightComponent::ApplyWeight(*World, WindowWeight, GlassGlow);
	}
}

AActor* UAcWinterFestiveDomain::Spawn(const AcWinterFestive::FPlacement& Placement)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !Assets)
	{
		return nullptr;
	}
	bool bPending = false;
	UStaticMesh* Mesh = Assets->ResolveStreamedMesh(Placement.ModelId, &bPending);
	if (!Mesh)
	{
		return nullptr;
	}
	const double BlockX = static_cast<double>((Placement.Landblock >> 8) & 0xFFu) * AcUtil::AcLandblockMeters;
	const double BlockY = static_cast<double>(Placement.Landblock & 0xFFu) * AcUtil::AcLandblockMeters;
	FVector AcWorld(BlockX + Placement.Position.X, BlockY + Placement.Position.Y, Placement.Position.Z);
	if (!Placement.bHasZ)
	{
		float GroundCm = 0.0f;
		if (!Streamer || !Streamer->GetTerrainHeightAtAcCm(AcWorld.X * AcUtil::AcToUe, AcWorld.Y * AcUtil::AcToUe, GroundCm))
		{
			return nullptr;
		}
		AcWorld.Z = GroundCm / AcUtil::AcToUe;
	}
	// The streamer's placement frame: C = (x, -y, z) * 100, the AC rotation conjugated by C.
	const FQuat AcRot = AcWinterFestive::AcRotation(Placement.HeadingDegrees);
	const FTransform Transform(FQuat(AcRot.X, -AcRot.Y, AcRot.Z, -AcRot.W), AcUtil::AcWorldToUe(AcWorld, World),
		FVector(Placement.Scale));
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), Transform, Params);
	if (!Actor)
	{
		return nullptr;
	}
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Component);
	Actor->SetActorTransform(Transform);
	Component->SetMobility(EComponentMobility::Static);
	Component->SetStaticMesh(Mesh);
	Component->bCastShadowAsTwoSided = true;
	// Cosmetic: nothing collides with it, the camera included, and nothing picks it.
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetCanEverAffectNavigation(false);
	Component->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Component, Placement.ModelId);
	Actor->ForEachComponent<UPrimitiveComponent>(false, [](UPrimitiveComponent* Primitive)
	{
		Primitive->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	});
	if (Effects)
	{
		// Outdoors, in no building cell: the lantern's own light and flame, on the town's lamp schedule.
		AcWorldStreamerPrivate::AttachPlacementEffects(*Effects, *Actor, Placement.ModelId, true, 0,
			FAcParticleCells::OutdoorParentCell(Placement.Landblock, Placement.Position), Assets.Get());
	}
	return Actor;
}

void UAcWinterFestiveDomain::RefreshSurfaceShaderMaterials(UAcWorldStreamer& InStreamer)
{
	for (const TWeakObjectPtr<AActor>& Weak : Standing)
	{
		AActor* Actor = Weak.Get();
		if (!Actor)
		{
			continue;
		}
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes)
		{
			InStreamer.RefreshSurfaceWeatherMaterialsForTier(Mesh);
		}
	}
}

void UAcWinterFestiveDomain::DestroyAll()
{
	for (TPair<FSoftObjectPath, TSharedPtr<FStreamableHandle>>& Pair : HostedMeshLoads)
	{
		if (Pair.Value)
		{
			Pair.Value->CancelHandle();
		}
	}
	HostedMeshLoads.Reset();
	for (TWeakObjectPtr<AActor>& Weak : Standing)
	{
		if (AActor* Actor = Weak.Get())
		{
			Actor->Destroy();
		}
		Weak.Reset();
	}
	for (TWeakObjectPtr<USceneComponent>& Weak : Anchors)
	{
		Weak.Reset();
	}
	for (FHostedPieceState& State : HostedPieces)
	{
		State = FHostedPieceState{};
	}
}

void UAcWinterFestiveDomain::CountPlaced(uint32 Landblock, const AcBridgeFrame* Frame, FAcPlacedContentCount& OutCount)
{
	const TGuardValue<const AcBridgeFrame*> FrameGuard(TickFrame, Frame);
	for (int32 Index = 0; Index < Placements.Num(); ++Index)
	{
		const AcWinterFestive::FPlacement& Row = Placements[Index];
		if (Row.Landblock != Landblock)
		{
			continue;
		}
		if (Row.bHosted ? !IsRowInSeason(Row, PlacedSeason, PlacedWeight, bPlacedDefault) : PlacedSeason != EAcSeason::Winter)
		{
			OutCount.AddLeftOut(TEXT("another season"));
			continue;
		}
		if (Standing.IsValidIndex(Index) && Standing[Index].IsValid())
		{
			OutCount.AddStanding();
			continue;
		}
		if (!Row.bHosted)
		{
			OutCount.AddMissing([&Row]()
			{
				return FString::Printf(TEXT("model 0x%08X at [%.1f, %.1f] has no mesh or no ground"), Row.ModelId,
					Row.Position.X, Row.Position.Y);
			});
			continue;
		}
		AcWinterFestive::FPlacement Whole = Row;
		Whole.Host.Part = NAME_None;
		const USceneComponent* HostRoot = FindHostAnchor(Whole);
		if (!HostRoot || !HostRoot->GetOwner() || HostRoot->GetOwner()->IsHidden())
		{
			OutCount.AddLeftOut(TEXT("host not drawn"));
			continue;
		}
		if (const USceneComponent* Part = FindHostPart(*HostRoot->GetOwner(), Row.Host.Part);
			Part && (!Part->IsRegistered() || !Part->IsVisible()))
		{
			OutCount.AddLeftOut(TEXT("host part hidden"));
			continue;
		}
		OutCount.AddMissing([this, &Row, HostRoot]() { return DescribeMissing(Row, *HostRoot); });
	}
}

FString UAcWinterFestiveDomain::DescribeMissing(const AcWinterFestive::FPlacement& Row, const USceneComponent& HostRoot) const
{
	const FString Piece = FString::Printf(TEXT("%s on host 0x%08X"),
		Row.Meshes.IsEmpty() ? TEXT("a piece") : *FPackageName::ObjectPathToObjectName(Row.Meshes[0]), Row.Host.ModelId);
	const USceneComponent* Part = FindHostPart(*HostRoot.GetOwner(), Row.Host.Part);
	if (!Part)
	{
		return FString::Printf(TEXT("%s: the host has no part %s"), *Piece, *Row.Host.Part.ToString());
	}
	if (!IsAnchorShown(*Part))
	{
		return FString::Printf(TEXT("%s: the host's part %s has no art"), *Piece, *Row.Host.Part.ToString());
	}
	return FString::Printf(TEXT("%s: its meshes have not loaded"), *Piece);
}

FString UAcWinterFestiveDomain::DescribeStatus() const
{
	int32 Stand = 0;
	int32 Hosted = 0;
	int32 LanternLights = 0;
	int32 LitLanternLights = 0;
	for (int32 Index = 0; Index < Standing.Num(); ++Index)
	{
		Stand += Standing[Index].IsValid() ? 1 : 0;
		Hosted += Anchors.IsValidIndex(Index) && Anchors[Index].IsValid() ? 1 : 0;
		if (HostedPieces.IsValidIndex(Index))
		{
			if (const UPointLightComponent* Light = HostedPieces[Index].Light.Get())
			{
				++LanternLights;
				LitLanternLights += Light->IsVisible() && Light->Intensity > 0.0f ? 1 : 0;
			}
		}
	}
	// Each hosted piece: where it hangs, and whether its meshes are drawn.
	FString Pieces;
	for (int32 Index = 0; Index < Standing.Num(); ++Index)
	{
		const AActor* Piece = Standing[Index].Get();
		if (!Piece || !Anchors.IsValidIndex(Index) || !Anchors[Index].IsValid())
		{
			continue;
		}
		int32 Drawn = 0;
		int32 Meshes = 0;
		Piece->ForEachComponent<UStaticMeshComponent>(false, [&](const UStaticMeshComponent* Mesh)
		{
			++Meshes;
			Drawn += Mesh->IsVisible() && Mesh->IsRegistered() && Mesh->GetStaticMesh() ? 1 : 0;
		});
		Pieces += FString::Printf(TEXT(" [%d on %s at %s drawn %d/%d bounds %s]"), Index, *Anchors[Index]->GetName(),
			*Piece->GetActorLocation().ToCompactString(), Drawn, Meshes,
			*Piece->GetComponentsBoundingBox(true).GetExtent().ToCompactString());
	}
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	return FString::Printf(TEXT("festive placements=%d standing=%d hosted=%d lantern_lights=%d/%d panes=%d window_lamps=%d lit=%d window_weight=%.2f sun_height=%.3f"),
		Placements.Num(), Stand, Hosted, LitLanternLights, LanternLights, Panes.Num(), World ? UAcWinterWindowLightComponent::CountInWorld(*World) : 0, LitWindows,
		WindowWeight, UAcLightingController::GetSunHeight()) + Pieces;
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GSeasonsFestiveReloadCommand(
	TEXT("ac.Seasons.FestiveReload"),
	TEXT("Read winter_festive_v1.json again and stand its placements anew (authoring, #7916)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcWinterFestiveDomain* Festive = Bridge ? Bridge->GetDomain<UAcWinterFestiveDomain>() : nullptr;
			if (Festive)
			{
				Festive->LoadPlacements();
				Output.Log(TEXT("Festive placements reloaded. Standing count updates next tick."));
			}
			Output.Log(Festive ? *Festive->DescribeStatus() : TEXT("festive unavailable (no bridge world)"));
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GSeasonsFestiveCommand(
	TEXT("ac.Seasons.Festive"),
	TEXT("Print winter's festive layer: placements loaded and standing, the window lamps and their weight (#7916)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			const UAcWinterFestiveDomain* Festive = Bridge ? Bridge->GetDomain<UAcWinterFestiveDomain>() : nullptr;
			Output.Log(Festive ? *Festive->DescribeStatus() : TEXT("festive unavailable (no bridge world)"));
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GSeasonsFestiveMountCommand(
	TEXT("ac.Seasons.FestiveMount"),
	TEXT("Authoring (#7982): ac.Seasons.FestiveMount <landblock 0xXXYY> <host model 0x...> <x> <y> <z> [part]. Logs the ")
	TEXT("mount, in the frame of the live host nearest the landblock-local point, for a hosted festive row."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcWinterFestiveDomain* Festive = Bridge ? Bridge->GetDomain<UAcWinterFestiveDomain>() : nullptr;
			if (!Festive || Args.Num() < 5)
			{
				Output.Log(TEXT("usage: ac.Seasons.FestiveMount <landblock> <host model> <x> <y> <z> [part]"));
				return;
			}
			const uint32 Landblock = FParse::HexNumber(*Args[0]);
			const uint32 Host = FParse::HexNumber(*Args[1]);
			const FVector At(FCString::Atod(*Args[2]), FCString::Atod(*Args[3]), FCString::Atod(*Args[4]));
			Festive->RequestMount(Landblock, Host, Args.Num() > 5 ? FName(*Args[5]) : NAME_None, At);
			Output.Log(TEXT("The mount is logged on the next tick (ac.Seasons.FestiveMount: ...)."));
		}));
