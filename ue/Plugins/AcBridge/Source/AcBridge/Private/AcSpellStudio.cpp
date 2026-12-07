#include "AcSpellStudio.h"

#include "AcItemStudioCapture.h"
#include "AcScreenshot.h"
#include "AcSpellAuraSheen.h"
#include "AcSpellAuraTable.h"
#include "AcSpellProjectileTable.h"
#include "AcSpellTableParsing.h"
#include "AcWeaponFxShot.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "SceneInterface.h"
#include "Templates/Function.h"
#include "Util/AcContactSheet.h"

// Far above the map and apart from the item studio's stage: nothing else is in the picture.
static const FVector GAcSpellStudioOrigin(0.0, 400000.0, 2000000.0);
// The studio steps the systems itself, as the item studio does its elements.
static constexpr double GAcSpellStudioStepSeconds = 1.0 / 60.0;
static constexpr double GAcSpellStudioFieldOfView = 40.0;
// The flight runs at about a caster's chest over the ground, which catches the look's light.
static constexpr double GAcSpellStudioFlightHeightCm = 140.0;
// Room round the flight in the picture (cm).
static constexpr double GAcSpellStudioMarginCm = 250.0;
static constexpr int32 GAcSpellStudioMaxFrames = 16;
static constexpr int32 GAcSpellStudioMaxLevels = 4;
static const FName GAcSpellStudioLevelParameter(TEXT("User.Level"));
static const FName GAcSpellStudioVelocityParameter(TEXT("User.Velocity"));
static const FName GAcSpellStudioGroundDropParameter(TEXT("User.GroundDrop"));
static const FName GAcSpellStudioTintParameter(TEXT("User.Tint"));
static const FName GAcSpellStudioTint2Parameter(TEXT("User.Tint2"));
static const FName GAcSpellStudioAccentParameter(TEXT("User.Accent"));
static const FName GAcSpellStudioHueDriftParameter(TEXT("User.HueDrift"));
static const FName GAcSpellStudioLaidOverParameter(TEXT("User.LaidOver"));
static const FName GAcSpellStudioHeightParameter(TEXT("User.Height"));
static const FName GAcSpellStudioRadiusParameter(TEXT("User.Radius"));
// The stand-in body an aura plays on: a person's height and girth (cm), framed with this much room round it.
static constexpr double GAcSpellStudioBodyHeightCm = 180.0;
static constexpr double GAcSpellStudioBodyRadiusCm = 45.0;
static constexpr double GAcSpellStudioBodyMarginCm = 70.0;
static const FName GAcSpellStudioBodyTag(TEXT("AcSpellStudioBody"));
// An aura's stage: the ground's length (cm).
static constexpr double GAcSpellStudioAuraGroundCm = 400.0;
// An aura's ground runs this wide (cm).
static constexpr double GAcSpellStudioAuraGroundWidthCm = 2000.0;
// A projectile's ground runs this far past either end of the flight and to either side of it (cm): past the side
// view's camera and far down the flight from behind, so a look is seen against ground, not the sky under the stage.
static constexpr double GAcSpellStudioProjectileGroundReachCm = 6000.0;
// A chase camera's length from the caster or the one struck (cm), about the follow camera's.
static constexpr double GAcSpellStudioChaseArmCm = 350.0;
// The grass ground: a dark, rough green near grass's albedo (linear), on the engine shapes' own material.
static const FLinearColor GAcSpellStudioGrassColor(0.045f, 0.075f, 0.025f);
static const FName GAcSpellStudioShapeColorParameter(TEXT("Color"));
static const FName GAcSpellStudioShapeRoughnessParameter(TEXT("Roughness"));

bool AcSpellStudio::ParseView(const FString& Text, EView& OutView)
{
	static const TPair<const TCHAR*, EView> Names[] = {
		{TEXT("side"), EView::Side}, {TEXT("behind"), EView::Behind}, {TEXT("toward"), EView::Toward}};
	for (const TPair<const TCHAR*, EView>& Name : Names)
	{
		if (Text.Equals(Name.Key, ESearchCase::IgnoreCase))
		{
			OutView = Name.Value;
			return true;
		}
	}
	return false;
}

bool AcSpellStudio::ParseGround(const FString& Text, EGround& OutGround)
{
	static const TPair<const TCHAR*, EGround> Names[] = {{TEXT("pale"), EGround::Pale}, {TEXT("grass"), EGround::Grass}};
	for (const TPair<const TCHAR*, EGround>& Name : Names)
	{
		if (Text.Equals(Name.Key, ESearchCase::IgnoreCase))
		{
			OutGround = Name.Value;
			return true;
		}
	}
	return false;
}

TArray<FString> AcSpellStudio::GetLookNames()
{
	TArray<FString> Names;
	const FAcSpellProjectileTable& Table = FAcSpellProjectileTable::Shipped();
	for (int32 Look = 0; Look < Table.GetLookCount(); ++Look)
	{
		Names.Add(Table.GetLook(Look)->Name);
	}
	const FAcSpellAuraTable& Auras = FAcSpellAuraTable::Shipped();
	for (int32 Look = 0; Look < Auras.GetLookCount(); ++Look)
	{
		Names.Add(Auras.GetLook(Look)->Name);
	}
	return Names;
}

bool AcSpellStudio::IsAuraLook(const FString& Look)
{
	return FAcSpellAuraTable::Shipped().FindLook(Look) != INDEX_NONE;
}

bool AcSpellStudio::Validate(const FOptions& Options, FString& OutError)
{
	const bool bAura = IsAuraLook(Options.Look);
	if (!bAura && FAcSpellProjectileTable::Shipped().FindLook(Options.Look) == INDEX_NONE)
	{
		OutError = FString::Printf(TEXT("look must be one the spell projectile or aura table names: %s"),
			*FString::Join(GetLookNames(), TEXT(", ")));
		return false;
	}
	FLinearColor Tint;
	if (bAura && ((!Options.Tint.IsEmpty() && !AcSpellTableParsing::ReadTint(Options.Tint, Tint)) ||
		Options.AuraSeconds < 0.5 || Options.AuraSeconds > 6.0))
	{
		OutError = TEXT("an aura's tint is #RRGGBB and its seconds 0.5-6");
		return false;
	}
	if (bAura && Options.View != EView::Side)
	{
		OutError = TEXT("an aura is seen from the front: view applies to a projectile");
		return false;
	}
	if (Options.Levels.Num() > GAcSpellStudioMaxLevels ||
		Options.Levels.ContainsByPredicate([](float Level) { return Level < 0.0f || Level > 1.0f; }))
	{
		OutError = FString::Printf(TEXT("levels: at most %d, each 0..1"), GAcSpellStudioMaxLevels);
		return false;
	}
	if (Options.Frames < 1 || Options.Frames > GAcSpellStudioMaxFrames || Options.Size < 128 || Options.Size > 1024 ||
		Options.DistanceCm < 200.0 || Options.DistanceCm > 5000.0 || Options.SpeedCmPerSecond < 100.0 ||
		Options.SpeedCmPerSecond > 10000.0 || Options.ImpactSeconds < 0.0 || Options.ImpactSeconds > 3.0 ||
		Options.Zoom < 0.5 || Options.Zoom > 10.0 || Options.Focus < 0.0 || Options.Focus > 1.0)
	{
		OutError = FString::Printf(TEXT("frames 1-%d, size 128-1024, distance 200-5000 cm, speed 100-10000 cm/s, "
			"impact 0-3 s, zoom 0.5-10, focus 0-1"), GAcSpellStudioMaxFrames);
		return false;
	}
	return true;
}

double AcSpellStudio::GetFrameSeconds(const FOptions& Options, int32 Index)
{
	const double Total = IsAuraLook(Options.Look) ? Options.AuraSeconds :
		Options.DistanceCm / Options.SpeedCmPerSecond + Options.ImpactSeconds;
	return (Index + 1) * Total / FMath::Max(1, Options.Frames);
}

double AcSpellStudio::GetSimulatedSeconds(const FOptions& Options, int32 Index)
{
	// The tolerance keeps a frame that lands on a step from taking one more.
	const int32 Steps = FMath::CeilToInt32(GetFrameSeconds(Options, Index) / GAcSpellStudioStepSeconds - 1.0e-6);
	return FMath::Max(0, Steps) * GAcSpellStudioStepSeconds;
}

AcSpellStudio::FCamera AcSpellStudio::GetProjectileCamera(const FOptions& Options)
{
	FCamera Camera;
	Camera.Target = FVector((Options.Focus - 0.5) * Options.DistanceCm, 0.0, 0.0);
	if (Options.View == EView::Side)
	{
		// Far enough off the flight's side that it fills the picture at zoom 1.
		const double Radius = Options.DistanceCm * 0.5 + GAcSpellStudioMarginCm;
		const double Distance =
			Radius / FMath::Sin(FMath::DegreesToRadians(GAcSpellStudioFieldOfView * 0.5)) * 1.05 / Options.Zoom;
		Camera.Eye = Camera.Target + FRotator(Options.Pitch, 90.0 - Options.Yaw, 0.0).Vector() * Distance;
		return Camera;
	}
	// A chase camera's length behind the launch (behind), or behind the one struck at the far end (toward), turned by
	// Yaw about it and raised by Pitch; it looks at Focus along the flight.
	const bool bBehind = Options.View == EView::Behind;
	const double StruckDepth = Options.bBody ? 2.0 * GAcSpellStudioBodyRadiusCm : 0.0;
	const FVector Pivot(bBehind ? -0.5 * Options.DistanceCm : 0.5 * Options.DistanceCm + StruckDepth, 0.0, 0.0);
	const double Heading = (bBehind ? 180.0 : 0.0) + Options.Yaw;
	Camera.Eye = Pivot + FRotator(Options.Pitch, Heading, 0.0).Vector() * (GAcSpellStudioChaseArmCm / Options.Zoom);
	return Camera;
}

static UNiagaraSystem* AcLoadStudioSystem(const FString& Path, FString& OutError)
{
	UNiagaraSystem* System = Path.IsEmpty() ? nullptr : LoadObject<UNiagaraSystem>(nullptr, *Path);
	if (!System)
	{
		OutError = FString::Printf(TEXT("%s did not load"), *Path);
		return nullptr;
	}
#if WITH_EDITORONLY_DATA
	System->WaitForCompilationComplete(false, false);
#endif
	if (!System->IsReadyToRun())
	{
		OutError = FString::Printf(TEXT("%s is not ready to run (still compiling, or it failed to)"), *Path);
		return nullptr;
	}
	return System;
}

/** One of the look's systems on the stage, active, placed at Location facing +X, its user parameters set by
 *  Configure; null with OutError when its materials' shaders are not ready (a first use compiles them, and a sprite
 *  drawn before then is not drawn at all). */
static UNiagaraComponent* AcSpawnStudioEffect(AActor& Stage, UNiagaraSystem& System, const FVector& Location,
	TFunctionRef<void(UNiagaraComponent&)> Configure, FString& OutError)
{
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(&Stage, NAME_None, RF_Transient);
	Component->SetupAttachment(Stage.GetRootComponent());
	Component->SetUsingAbsoluteLocation(true);
	Component->SetUsingAbsoluteRotation(true);
	Component->SetAutoActivate(false);
	Component->SetAutoDestroy(false);
	// The studio steps it itself, far from any player view that scalability would cull it by. Not kept to scene
	// captures as the ground is: a Niagara component so kept draws its lights but none of its sprites.
	Component->SetForceSolo(true);
	Component->SetAllowScalability(false);
	Component->RegisterComponent();
	Component->SetAsset(&System);
	Component->SetWorldLocationAndRotation(Location, FRotator::ZeroRotator);
	Configure(*Component);
	// Active first: its renderers' materials are known once the system instance exists.
	Component->Activate(true);
	const UWorld* World = Stage.GetWorld();
	const EShaderPlatform ShaderPlatform = World && World->Scene ? World->Scene->GetShaderPlatform() : GMaxRHIShaderPlatform;
	TArray<UMaterialInterface*> Materials;
	Component->GetUsedMaterials(Materials);
	for (UMaterialInterface* Material : Materials)
	{
		if (Material && !AcPrepareStudioMaterial(*Material, ShaderPlatform, OutError))
		{
			Component->DestroyComponent();
			return nullptr;
		}
	}
	return Component;
}

/** The stage: an empty root at the studio origin and a ground under the flight, LengthCm along it and WidthCm across,
 *  seen only by scene captures; with BodyFeet, a stand-in body standing on it there (relative to the origin). */
static AActor* AcSpawnSpellStage(UWorld& World, double LengthCm, double WidthCm, AcSpellStudio::EGround GroundKind,
	const FVector* BodyFeet, FString& OutError)
{
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AActor* Stage = World.SpawnActor<AActor>(Parameters);
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (!Stage || !Plane)
	{
		OutError = TEXT("the studio stage could not be built");
		if (Stage)
		{
			Stage->Destroy();
		}
		return nullptr;
	}
	USceneComponent* Root = NewObject<USceneComponent>(Stage, NAME_None, RF_Transient);
	Stage->SetRootComponent(Root);
	Root->RegisterComponent();
	Stage->SetActorLocation(GAcSpellStudioOrigin);
	UStaticMeshComponent* Ground = NewObject<UStaticMeshComponent>(Stage, NAME_None, RF_Transient);
	Ground->SetupAttachment(Root);
	Ground->SetStaticMesh(Plane);
	Ground->SetVisibleInSceneCaptureOnly(true);
	Ground->RegisterComponent();
	// The engine plane is a metre square.
	Ground->SetWorldLocation(GAcSpellStudioOrigin - FVector(0.0, 0.0, GAcSpellStudioFlightHeightCm));
	Ground->SetWorldScale3D(FVector(LengthCm / 100.0, WidthCm / 100.0, 1.0));
	if (GroundKind == AcSpellStudio::EGround::Grass)
	{
		// The plane wears the engine's default (checker) material, which takes no colour: the shapes' own one does.
		UMaterialInterface* Shape =
			LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		UMaterialInstanceDynamic* Grass = Shape ? UMaterialInstanceDynamic::Create(Shape, Stage) : nullptr;
		const EShaderPlatform ShaderPlatform = World.Scene ? World.Scene->GetShaderPlatform() : GMaxRHIShaderPlatform;
		if (!Grass || !AcPrepareStudioMaterial(*Grass, ShaderPlatform, OutError))
		{
			OutError = Grass ? OutError : TEXT("the grass ground's material did not load");
			Stage->Destroy();
			return nullptr;
		}
		Grass->SetVectorParameterValue(GAcSpellStudioShapeColorParameter, GAcSpellStudioGrassColor);
		Grass->SetScalarParameterValue(GAcSpellStudioShapeRoughnessParameter, 1.0f);
		Ground->SetMaterial(0, Grass);
	}
	UStaticMesh* Cylinder =
		BodyFeet ? LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")) : nullptr;
	if (Cylinder)
	{
		UStaticMeshComponent* Body = NewObject<UStaticMeshComponent>(Stage, NAME_None, RF_Transient);
		Body->SetupAttachment(Root);
		Body->SetStaticMesh(Cylinder);
		Body->ComponentTags.Add(GAcSpellStudioBodyTag);
		Body->SetVisibleInSceneCaptureOnly(true);
		Body->RegisterComponent();
		// The engine cylinder is a metre tall and across, about its middle.
		Body->SetWorldLocation(GAcSpellStudioOrigin + *BodyFeet + FVector(0.0, 0.0, GAcSpellStudioBodyHeightCm * 0.5));
		Body->SetWorldScale3D(FVector(GAcSpellStudioBodyRadiusCm / 50.0, GAcSpellStudioBodyRadiusCm / 50.0,
			GAcSpellStudioBodyHeightCm / 100.0));
	}
	return Stage;
}

/** One aura row: the look played on the stand-in body at Level in Colours (a script's tints and variety) from its
 *  start, a frame at each of the options' times; with SheenMaterial, the body wears the look's sheen as a mirrored
 *  one does. */
static bool AcRenderAuraRow(AActor& Stage, UNiagaraSystem& System, UMaterialInterface* SheenMaterial,
	const AcSpellStudio::FOptions& Options, float Level, const FAcSpellAuraClaim& Colours,
	FAcWeaponFxCamera& Camera, TArray<FImage>& OutFrames, FString& OutError)
{
	const FLinearColor& Tint = Colours.Tint;
	const FVector Feet = GAcSpellStudioOrigin - FVector(0.0, 0.0, GAcSpellStudioFlightHeightCm);
	UMeshComponent* Body = nullptr;
	UMaterialInstanceDynamic* Sheen = nullptr;
	if (SheenMaterial)
	{
		const TArray<UActorComponent*> Tagged = Stage.GetComponentsByTag(UMeshComponent::StaticClass(), GAcSpellStudioBodyTag);
		Body = Tagged.IsEmpty() ? nullptr : Cast<UMeshComponent>(Tagged[0]);
		Sheen = Body ? AcSpellAuraSheen::Create(*SheenMaterial, Stage, Tint, Level,
			static_cast<float>(GAcSpellStudioBodyHeightCm), Colours.bLaidOver) : nullptr;
		const UWorld* World = Stage.GetWorld();
		if (!Sheen || !AcPrepareStudioMaterial(*Sheen,
			World && World->Scene ? World->Scene->GetShaderPlatform() : GMaxRHIShaderPlatform, OutError))
		{
			OutError = Sheen ? OutError : TEXT("the look's sheen could not be put on the stand-in body");
			return false;
		}
		AcSpellAuraSheen::Drive(*Sheen, Feet, 0.0f);
		Body->SetOverlayMaterial(Sheen);
	}
	ON_SCOPE_EXIT
	{
		if (Body)
		{
			Body->SetOverlayMaterial(nullptr);
		}
	};
	UNiagaraComponent* Component = AcSpawnStudioEffect(Stage, System, Feet, [Level, &Colours](UNiagaraComponent& Aura)
	{
		Aura.SetVariableFloat(GAcSpellStudioLevelParameter, Level);
		Aura.SetVariableLinearColor(GAcSpellStudioTintParameter, Colours.Tint);
		Aura.SetVariableLinearColor(GAcSpellStudioTint2Parameter, Colours.Tint2);
		Aura.SetVariableLinearColor(GAcSpellStudioAccentParameter, Colours.Accent);
		Aura.SetVariableFloat(GAcSpellStudioHueDriftParameter, Colours.HueDrift);
		Aura.SetVariableFloat(GAcSpellStudioLaidOverParameter, Colours.bLaidOver ? 1.0f : 0.0f);
		Aura.SetVariableFloat(GAcSpellStudioHeightParameter, static_cast<float>(GAcSpellStudioBodyHeightCm));
		Aura.SetVariableFloat(GAcSpellStudioRadiusParameter, static_cast<float>(GAcSpellStudioBodyRadiusCm));
	}, OutError);
	if (!Component)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Component->DestroyComponent();
	};
	int32 Steps = 0;
	for (int32 Frame = 0; Frame < Options.Frames; ++Frame)
	{
		const double FrameSeconds = AcSpellStudio::GetSimulatedSeconds(Options, Frame);
		while ((Steps + 0.5) * GAcSpellStudioStepSeconds < FrameSeconds)
		{
			++Steps;
			Component->AdvanceSimulation(1, static_cast<float>(GAcSpellStudioStepSeconds));
		}
		if (Sheen)
		{
			AcSpellAuraSheen::Drive(*Sheen, Feet, static_cast<float>(FrameSeconds));
		}
		FImage Image;
		if (!Camera.Capture(Image, OutError))
		{
			return false;
		}
		OutFrames.Add(MoveTemp(Image));
	}
	return true;
}

/** The aura sheet: from the front of the stand-in body, a row per level, in Options.Tint or the look's first
 *  script's. */
static bool AcRenderAuraSheet(UWorld& World, const AcSpellStudio::FOptions& Options, const TArray<float>& Levels,
	FImage& OutSheet, FString& OutError)
{
	const FAcSpellAuraTable& Table = FAcSpellAuraTable::Shipped();
	const int32 Look = Table.FindLook(Options.Look);
	UNiagaraSystem* System = AcLoadStudioSystem(Table.GetLook(Look)->SystemPath, OutError);
	if (!System)
	{
		return false;
	}
	const FString& SheenPath = Table.GetLook(Look)->SheenPath;
	UMaterialInterface* Sheen = SheenPath.IsEmpty() ? nullptr : LoadObject<UMaterialInterface>(nullptr, *SheenPath);
	if (!Sheen && !SheenPath.IsEmpty())
	{
		OutError = FString::Printf(TEXT("the look's sheen %s did not load"), *SheenPath);
		return false;
	}
	// The look's first script's colours, variety and blend; or those of its script in the colour asked for; or, when
	// none of its scripts is that colour, the colour plain: both of its colours, no variety, added as light.
	const TArray<TPair<uint32, FAcSpellAuraClaim>> Scripts = Table.GetScripts(Look);
	FAcSpellAuraClaim Colours;
	if (Options.Tint.IsEmpty())
	{
		Colours = Scripts.IsEmpty() ? FAcSpellAuraClaim{} : Scripts[0].Value;
	}
	else
	{
		AcSpellTableParsing::ReadTint(Options.Tint, Colours.Tint);
		Colours.Tint2 = Colours.Tint;
		for (const TPair<uint32, FAcSpellAuraClaim>& Script : Scripts)
		{
			if (Script.Value.Tint.Equals(Colours.Tint))
			{
				Colours = Script.Value;
				break;
			}
		}
	}
	const FVector Feet(0.0, 0.0, -GAcSpellStudioFlightHeightCm);
	AActor* Stage = AcSpawnSpellStage(World, GAcSpellStudioAuraGroundCm, GAcSpellStudioAuraGroundWidthCm, Options.Ground,
		&Feet, OutError);
	if (!Stage)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Stage->Destroy();
	};
	const FVector Target = GAcSpellStudioOrigin +
		FVector(0.0, 0.0, GAcSpellStudioBodyHeightCm * 0.55 - GAcSpellStudioFlightHeightCm);
	const double Radius = GAcSpellStudioBodyHeightCm * 0.5 + GAcSpellStudioBodyMarginCm;
	const double Distance =
		Radius / FMath::Sin(FMath::DegreesToRadians(GAcSpellStudioFieldOfView * 0.5)) * 1.05 / Options.Zoom;
	FAcWeaponFxView View;
	View.FieldOfView = GAcSpellStudioFieldOfView;
	View.Eye = Target + FRotator(Options.Pitch, 90.0 - Options.Yaw, 0.0).Vector() * Distance;
	View.Rotation = (Target - View.Eye).Rotation();
	View.bClouds = false;
	FAcWeaponFxCamera Camera;
	if (!Camera.Begin(World, View, Options.Size, OutError))
	{
		return false;
	}
	TArray<FImage> Frames;
	for (const float Level : Levels)
	{
		if (!AcRenderAuraRow(*Stage, *System, Sheen, Options, Level, Colours, Camera, Frames, OutError))
		{
			return false;
		}
	}
	AcContactSheet::Tile(Frames, Options.Frames, true, OutSheet);
	return true;
}

/** One row: the look flown at Level from launch to past the strike, a frame at each of the options' times. */
static bool AcRenderSpellRow(AActor& Stage, UNiagaraSystem& Flight, UNiagaraSystem* Impact,
	const AcSpellStudio::FOptions& Options, float Level, FAcWeaponFxCamera& Camera, TArray<FImage>& OutFrames,
	FString& OutError)
{
	const FVector Velocity(Options.SpeedCmPerSecond, 0.0, 0.0);
	const FVector Start = GAcSpellStudioOrigin - FVector(Options.DistanceCm * 0.5, 0.0, 0.0);
	const FVector End = GAcSpellStudioOrigin + FVector(Options.DistanceCm * 0.5, 0.0, 0.0);
	const double StrikeSeconds = Options.DistanceCm / Options.SpeedCmPerSecond;
	auto Configure = [Level, &Velocity](UNiagaraComponent& Component)
	{
		Component.SetVariableFloat(GAcSpellStudioLevelParameter, Level);
		Component.SetVariableVec3(GAcSpellStudioVelocityParameter, Velocity);
		// The stage's ground, for what a strike leaves at its target's feet.
		Component.SetVariableFloat(GAcSpellStudioGroundDropParameter, static_cast<float>(GAcSpellStudioFlightHeightCm));
	};
	UNiagaraComponent* FlightComponent = AcSpawnStudioEffect(Stage, Flight, Start, Configure, OutError);
	if (!FlightComponent)
	{
		return false;
	}
	UNiagaraComponent* ImpactComponent = nullptr;
	bool bStruck = false;
	ON_SCOPE_EXIT
	{
		for (UNiagaraComponent* Component : {FlightComponent, ImpactComponent})
		{
			if (Component)
			{
				Component->DestroyComponent();
			}
		}
	};
	int32 Steps = 0;
	double Seconds = 0.0;
	for (int32 Frame = 0; Frame < Options.Frames; ++Frame)
	{
		const double FrameSeconds = AcSpellStudio::GetSimulatedSeconds(Options, Frame);
		while (Seconds + GAcSpellStudioStepSeconds * 0.5 < FrameSeconds)
		{
			Seconds = ++Steps * GAcSpellStudioStepSeconds;
			// The same tolerance as GetSimulatedSeconds: a strike on a step is struck on it, not one after.
			if (!bStruck && Seconds >= StrikeSeconds - 1.0e-6 * GAcSpellStudioStepSeconds)
			{
				// As the game does: the flight goes out (its trail finishes) and the impact plays where it struck.
				bStruck = true;
				FlightComponent->SetWorldLocation(End);
				FlightComponent->Deactivate();
				if (Impact && !(ImpactComponent = AcSpawnStudioEffect(Stage, *Impact, End, Configure, OutError)))
				{
					return false;
				}
			}
			else if (!bStruck)
			{
				FlightComponent->SetWorldLocation(Start + Velocity * Seconds);
			}
			for (UNiagaraComponent* Component : {FlightComponent, ImpactComponent})
			{
				if (Component)
				{
					Component->AdvanceSimulation(1, static_cast<float>(GAcSpellStudioStepSeconds));
				}
			}
		}
		FImage Image;
		if (!Camera.Capture(Image, OutError))
		{
			return false;
		}
		OutFrames.Add(MoveTemp(Image));
	}
	return true;
}

bool AcSpellStudio::Render(UWorld& World, const FOptions& Options, FImage& OutSheet, FString& OutError)
{
	if (!Validate(Options, OutError))
	{
		return false;
	}
	TArray<float> Levels = Options.Levels;
	if (Levels.IsEmpty())
	{
		Levels.Add(0.0f);
	}
	if (IsAuraLook(Options.Look))
	{
		return AcRenderAuraSheet(World, Options, Levels, OutSheet, OutError);
	}
	const FAcSpellProjectileTable& Table = FAcSpellProjectileTable::Shipped();
	const FAcSpellProjectileLook& Look = *Table.GetLook(Table.FindLook(Options.Look));
	UNiagaraSystem* Flight = AcLoadStudioSystem(Look.SystemPath, OutError);
	if (!Flight)
	{
		return false;
	}
	UNiagaraSystem* Impact = nullptr;
	if (!Look.ImpactSystemPath.IsEmpty() && !(Impact = AcLoadStudioSystem(Look.ImpactSystemPath, OutError)))
	{
		return false;
	}
	// The one struck stands with its near side at the strike, its feet on the ground.
	const FVector BodyFeet(Options.DistanceCm * 0.5 + GAcSpellStudioBodyRadiusCm, 0.0, -GAcSpellStudioFlightHeightCm);
	AActor* Stage = AcSpawnSpellStage(World, Options.DistanceCm + 2.0 * GAcSpellStudioProjectileGroundReachCm,
		2.0 * GAcSpellStudioProjectileGroundReachCm, Options.Ground,
		Options.bBody ? &BodyFeet : nullptr, OutError);
	if (!Stage)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Stage->Destroy();
	};
	const AcSpellStudio::FCamera Placed = AcSpellStudio::GetProjectileCamera(Options);
	FAcWeaponFxView View;
	View.FieldOfView = GAcSpellStudioFieldOfView;
	View.Eye = GAcSpellStudioOrigin + Placed.Eye;
	View.Rotation = (Placed.Target - Placed.Eye).Rotation();
	View.bClouds = false;
	FAcWeaponFxCamera Camera;
	if (!Camera.Begin(World, View, Options.Size, OutError))
	{
		return false;
	}
	TArray<FImage> Frames;
	for (const float Level : Levels)
	{
		if (!AcRenderSpellRow(*Stage, *Flight, Impact, Options, Level, Camera, Frames, OutError))
		{
			return false;
		}
	}
	AcContactSheet::Tile(Frames, Options.Frames, true, OutSheet);
	return true;
}

FString AcSpellStudio::Save(const FImage& Image, const FString& Stem)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ScreenShotDir(), TEXT("SpellFx")));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Path = FPaths::Combine(Directory, AcScreenshot::SanitizeFileStem(Stem) + TEXT(".png"));
	return FImageUtils::SaveImageByExtension(*Path, Image) ? Path : FString();
}

FString AcSpellStudio::DefaultStem(const FOptions& Options)
{
	FString Stem = FString::Printf(TEXT("spellstudio_%s"), *Options.Look);
	for (const float Level : Options.Levels)
	{
		Stem += FString::Printf(TEXT("_l%g"), Level);
	}
	if (IsAuraLook(Options.Look))
	{
		Stem += FString::Printf(TEXT("_t%s_s%g_n%d"), Options.Tint.IsEmpty() ? TEXT("look") : *Options.Tint.Mid(1),
			Options.AuraSeconds, Options.Frames);
		if (Options.Ground == EGround::Grass)
		{
			Stem += TEXT("_grass");
		}
		return Options.Zoom != 1.0 ? Stem + FString::Printf(TEXT("_z%g"), Options.Zoom) : Stem;
	}
	Stem += FString::Printf(TEXT("_d%g_s%g_n%d"), Options.DistanceCm, Options.SpeedCmPerSecond, Options.Frames);
	if (Options.View != EView::Side)
	{
		Stem += Options.View == EView::Behind ? TEXT("_behind") : TEXT("_toward");
	}
	if (Options.bBody)
	{
		Stem += TEXT("_body");
	}
	if (Options.Ground == EGround::Grass)
	{
		Stem += TEXT("_grass");
	}
	return Options.Zoom != 1.0 ? Stem + FString::Printf(TEXT("_z%g_f%g"), Options.Zoom, Options.Focus) : Stem;
}
