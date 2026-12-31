#include "AcSurfaceMaterialGeneratorLibrary.h"
#include "AcVegetationWeatherCode.h"
#include "AcPrecisionFieldGraph.h"
#include "AcWorldMaterialWeather.h"
#include "AcBiomeBarkMaterial.h"
#include "AcBiomeStoneMaterial.h"

#include "Engine/Texture.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionNormalize.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialParameterCollection.h"
#include "UObject/Package.h"

namespace
{
bool HasPin(const UMaterialExpressionCustom& Wet, const TCHAR* Name)
{
    return Wet.Inputs.ContainsByPredicate([Name](const FCustomInput& Pin) { return Pin.InputName == Name; });
}

// Removes the pin and returns what it read, or nullptr.
UMaterialExpression* TakePin(UMaterialExpressionCustom& Wet, const TCHAR* Name)
{
    const int32 Index = Wet.Inputs.IndexOfByPredicate([Name](const FCustomInput& Pin) { return Pin.InputName == Name; });
    if (Index == INDEX_NONE) { return nullptr; }
    UMaterialExpression* Expression = Wet.Inputs[Index].Input.Expression;
    Wet.Inputs.RemoveAt(Index);
    return Expression;
}

UMaterialExpression* MaskXY(UMaterial& Material, UMaterialExpression& Input)
{
    auto* Mask = CastChecked<UMaterialExpressionComponentMask>(UMaterialEditingLibrary::CreateMaterialExpression(
        &Material, UMaterialExpressionComponentMask::StaticClass(), 700, 760));
    Mask->R = true; Mask->G = true; Mask->B = false; Mask->A = false;
    Mask->Input.Connect(0, &Input);
    return Mask;
}

UMaterialExpression* CoverageVector(UMaterial& Material, UMaterialExpression* Existing, const TCHAR* Name)
{
    if (Existing) { return Existing; }
    auto* Parameter = CastChecked<UMaterialExpressionVectorParameter>(UMaterialEditingLibrary::CreateMaterialExpression(
        &Material, UMaterialExpressionVectorParameter::StaticClass(), 500, 760));
    Parameter->ParameterName = Name;
    Parameter->DefaultValue = FLinearColor(0, 0, 0, 0);
    return Parameter;
}

// The film's world-anchored inputs (#3975): CoverageUv, computed at large-world precision, and
// FieldCm, the object frame for the beads, glints and ripples. A film composed before them read
// Origin, CoverageScale and CoverageOffset itself; those pins move behind CoverageUv and the
// origin node, now read by nothing, is dropped.
bool ConnectFilmFields(UMaterial& Material, UMaterialExpressionCustom& Wet)
{
    if (!HasPin(Wet, TEXT("CoverageUv")))
    {
        UMaterialExpression* Scale = CoverageVector(Material, TakePin(Wet, TEXT("CoverageScale")), TEXT("CoverageScale"));
        UMaterialExpression* Offset = CoverageVector(Material, TakePin(Wet, TEXT("CoverageOffset")), TEXT("CoverageOffset"));
        UMaterialExpression* Origin = TakePin(Wet, TEXT("Origin"));
        UMaterialExpression* Uv = AcPrecisionField::AddWorldAnchoredUv(Material, *MaskXY(Material, *Scale),
            MaskXY(Material, *Offset), 1000, 760);
        if (!Uv) { return false; }
        FCustomInput& Pin = Wet.Inputs.AddDefaulted_GetRef();
        Pin.InputName = TEXT("CoverageUv");
        Pin.Input.Connect(0, Uv);
        if (Origin && !AcWorldMaterialWeather::FConsumers(Material).ReachesRoot(*Origin))
        {
            UMaterialEditingLibrary::DeleteMaterialExpression(&Material, Origin);
        }
    }
    if (!HasPin(Wet, TEXT("FieldCm")))
    {
        UMaterialExpression* Field = AcPrecisionField::AddObjectFrameCm(Material, 1000, 600);
        if (!Field) { return false; }
        FCustomInput& Pin = Wet.Inputs.AddDefaulted_GetRef();
        Pin.InputName = TEXT("FieldCm");
        Pin.Input.Connect(0, Field);
    }
    Wet.IncludeFilePaths.AddUnique(AcPrecisionField::IncludePath);
    return true;
}

// Reuse a sky bake only where the material already reads it. Other trees
// use UV3 for unrelated data such as the limb collar projection.
static const TCHAR* ConnectRainExposure(UMaterial& Material, UMaterialExpressionCustom& Wet)
{
	TakePin(Wet, TEXT("RainSky"));
	for (UMaterialExpression* Expression : Material.GetExpressions())
	{
		const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expression);
		if (!Custom || Custom == &Wet)
		{
			continue;
		}
		for (const FCustomInput& Existing : Custom->Inputs)
		{
			if (Existing.InputName != TEXT("Sky"))
			{
				continue;
			}
			UMaterialExpressionTextureCoordinate* Coordinates = Cast<UMaterialExpressionTextureCoordinate>(Existing.Input.Expression);
			if (Coordinates && Coordinates->CoordinateIndex == 3)
			{
				FCustomInput& Pin = Wet.Inputs.AddDefaulted_GetRef();
				Pin.InputName = TEXT("RainSky");
				Pin.Input.Connect(0, Coordinates);
				return TEXT("float RainExposure = smoothstep(0.1, 0.6, RainSky.x);\n");
			}
		}
	}
	return TEXT("float RainExposure = 0.0;\n");
}

bool SetVegetationCode(UMaterial* Material, UMaterialExpressionCustom* Wet, bool bTree, bool bGrassFoliage,
    bool bAllLeaf)
{
    Wet->Modify();
    Wet->Code = bTree ? FString(bAllLeaf ? AcVegetationWeatherCode::TreeAllLeaf
            : AcVegetationWeatherCode::TreeLeafFromColor) + ConnectRainExposure(*Material, *Wet) + AcVegetationWeatherCode::Tree
        : FString(AcVegetationWeatherCode::GrassHead) + (bGrassFoliage
            ? AcVegetationWeatherCode::GrassWetFoliage : AcVegetationWeatherCode::GrassWetDressing) +
            AcVegetationWeatherCode::GrassTail + (bGrassFoliage
            ? AcVegetationWeatherCode::GrassFoliageColor : AcVegetationWeatherCode::GrassDressingColor);
    if (!ConnectFilmFields(*Material, *Wet)) { return false; }
	if (bTree)
	{
		Wet->IncludeFilePaths.AddUnique(TEXT("/Plugin/AcBridge/Private/AcTreeRainFilm.ush"));
	}
    if (bTree && !HasPin(*Wet, TEXT("LocalPosition")))
    {
        auto* Local = CastChecked<UMaterialExpressionLocalPosition>(
            UMaterialEditingLibrary::CreateMaterialExpression(Material,
                UMaterialExpressionLocalPosition::StaticClass(), 1000, 400));
        Local->IncludedOffsets = EPositionIncludedOffsets::ExcludeOffsets;
        auto& Pin = Wet->Inputs.AddDefaulted_GetRef();
        Pin.InputName = TEXT("LocalPosition");
        Pin.Input.Connect(0, Local);
    }
    Wet->RebuildOutputs();
    return true;
}
}

static const FExpressionInput* FindInput(UMaterialExpressionCustom& Wet, const TCHAR* Name)
{
	const FCustomInput* Pin = Wet.Inputs.FindByPredicate([Name](const FCustomInput& Candidate) {
		return Candidate.InputName == Name;
	});
	return Pin && Pin->Input.Expression ? &Pin->Input : nullptr;
}

static bool IsTierGate(const UMaterialExpression* Expression)
{
	const auto* Gate = Cast<UMaterialExpressionStaticSwitchParameter>(Expression);
	return Gate && (Gate->ParameterName == TEXT("SurfaceTierEnabled") || Gate->ParameterName == TEXT("SurfaceTierHigh"));
}

// The surface tier gates (issue #2770), matching compose_wet_only: SurfaceTierEnabled off passes
// the dry shading through, and SurfaceTierHigh off keeps the wet colour, roughness and specular but
// drops the moving film normal. Both default on, so only a tier MIC changes them. The gates sit on
// the film's own outputs, rerouting every link that reads it, so stages an importer layers over
// the film afterwards (resting snow, weathered needles, darker bark) still shade every tier.
static bool ConnectVegetationTierGates(UMaterial* Material, UMaterialExpressionCustom& Wet)
{
	const FExpressionInput* Dry[] = {FindInput(Wet, TEXT("DryColor")), FindInput(Wet, TEXT("DryRoughness")),
		FindInput(Wet, TEXT("DrySpecular"))};
	if (!Dry[0] || !Dry[1] || !Dry[2]) { return false; }
	const AcWorldMaterialWeather::FConsumers Consumers(*Material);
	const TArray<AcWorldMaterialWeather::FConsumers::FLink> Readers = Consumers.Find(Wet);
	if (Readers.IsEmpty()) { return false; }
	// An existing gate keeps its Off pin on the shading the film wrapped when the gate was made. A
	// later edit that rewires the film's dry inputs (the fern tissue, #8229) would leave the Off tier
	// drawing the old shading, so composing again points each Off pin at the film's current dry input.
	for (const AcWorldMaterialWeather::FConsumers::FLink& Link : Readers)
	{
		auto* Existing = Cast<UMaterialExpressionStaticSwitchParameter>(Link.Owner);
		const int32 Output = Link.Input ? Link.Input->OutputIndex : INDEX_NONE;
		if (Existing && Existing->ParameterName == TEXT("SurfaceTierEnabled") && Link.Input == &Existing->A &&
			Output >= 0 && Output < 3 && !AcWorldMaterialWeather::IsSameSource(Existing->B, *Dry[Output]))
		{
			Existing->Modify();
			Existing->B = *Dry[Output];
		}
	}
	// Only links the tier cannot yet switch off are rerouted, so composing again adds nothing: a
	// tier gate, or a later stage that already feeds one (the weathered fir's film relief), stays.
	TArray<FExpressionInput*> Links;
	for (const AcWorldMaterialWeather::FConsumers::FLink& Link : Readers)
	{
		if (!Link.Owner || (!IsTierGate(Link.Owner) && Consumers.ReachesRootUngated(*Link.Owner)))
		{
			Links.Add(Link.Input);
		}
	}
	auto Gate = [Material](const TCHAR* Name, const FExpressionInput& Enabled, const FExpressionInput& Disabled) {
		auto* Switch = CastChecked<UMaterialExpressionStaticSwitchParameter>(
			UMaterialEditingLibrary::CreateMaterialExpression(Material,
				UMaterialExpressionStaticSwitchParameter::StaticClass(), 1500, 0));
		Switch->ParameterName = Name;
		Switch->DefaultValue = true;
		Switch->A = Enabled;
		Switch->B = Disabled;
		return Switch;
	};
	auto Input = [](int32 Output, UMaterialExpression* Expression) {
		FExpressionInput Result;
		Result.Connect(Output, Expression);
		return Result;
	};
	TMap<int32, UMaterialExpression*> Gates;
	for (FExpressionInput* Link : Links)
	{
		const int32 Output = Link->OutputIndex;
		UMaterialExpression* Routed = Gates.FindRef(Output);
		if (!Routed && Output >= 0 && Output < 3)
		{
			Routed = Gate(TEXT("SurfaceTierEnabled"), Input(Output, &Wet), *Dry[Output]);
		}
		else if (!Routed && Output == 3)
		{
			auto* Flat = CastChecked<UMaterialExpressionConstant3Vector>(UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant3Vector::StaticClass(), 1300, 0));
			Flat->Constant = FLinearColor(0, 0, 0, 0);
			const FExpressionInput None = Input(0, Flat);
			Routed = Gate(TEXT("SurfaceTierEnabled"), Input(0, Gate(TEXT("SurfaceTierHigh"), Input(3, &Wet), None)), None);
		}
		if (!Routed) { return false; }
		Gates.Add(Output, Routed);
		Link->Connect(0, Routed);
	}
	return true;
}

// A generator that rewires its outputs and composes again (the biome P2 -MaterialOnly regen)
// orphans the old film, which then drives nothing and the foliage stays dry (issue #2770). Drop it,
// then whatever of its inputs and tier gates no longer reaches the shading, so the response is
// recomposed over the current shading without touching anything another branch still uses.
static void DeleteOrphanedVegetationWeather(UMaterial* Material, UMaterialExpressionCustom* Wet)
{
	TArray<UMaterialExpression*> Candidates;
	TArray<UMaterialExpression*> Dry;
	for (const FCustomInput& Pin : Wet->Inputs)
	{
		if (Pin.Input.Expression)
		{
			(Pin.InputName.ToString().StartsWith(TEXT("Dry")) ? Dry : Candidates).AddUnique(Pin.Input.Expression);
		}
	}
	// The film's own inputs can be chains (the world-anchored UV, the object frame): collect what
	// feeds them too, stopping at the dry shading the film wrapped.
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		for (FExpressionInputIterator It{Candidates[Index]}; It; ++It)
		{
			if (It->Expression && !Dry.Contains(It->Expression))
			{
				Candidates.AddUnique(It->Expression);
			}
		}
	}
	{
		const AcWorldMaterialWeather::FConsumers Consumers(*Material);
		TArray<const UMaterialExpression*> Open{Wet};
		while (!Open.IsEmpty())
		{
			for (const AcWorldMaterialWeather::FConsumers::FLink& Link : Consumers.Find(*Open.Pop()))
			{
				if (IsTierGate(Link.Owner) && !Candidates.Contains(Link.Owner))
				{
					Candidates.Add(Link.Owner);
					Open.Add(Link.Owner);
				}
			}
		}
	}
	UMaterialEditingLibrary::DeleteMaterialExpression(Material, Wet);
	// A node that reaches no shading root cannot change the shading, whoever else still reads it.
	const AcWorldMaterialWeather::FConsumers Consumers(*Material);
	for (UMaterialExpression* Candidate : Candidates)
	{
		if (!Consumers.ReachesRoot(*Candidate))
		{
			UMaterialEditingLibrary::DeleteMaterialExpression(Material, Candidate);
		}
	}
}

void UAcSurfaceMaterialGeneratorLibrary::ClearExpressions(UMaterial& Material)
{
	// The engine's DeleteAllMaterialExpressions deletes while iterating the live expression array,
	// so each in-place rebuild kept about half the previous graph as dead copies. Delete from a snapshot.
	const TArray<TObjectPtr<UMaterialExpression>> Expressions(Material.GetExpressions());
	for (UMaterialExpression* Expression : Expressions)
	{
		UMaterialEditingLibrary::DeleteMaterialExpression(&Material, Expression);
	}
}

bool UAcSurfaceMaterialGeneratorLibrary::ComposeVegetationWeather(UMaterial* Material, bool bTree,
	bool bGrassFoliage, bool bAllLeaf)
{
	if (!Material) { return false; }
	UMaterialExpressionCustom* Previous = nullptr;
	UMaterialExpressionCustom* Orphaned = nullptr;
	for (UMaterialExpression* Expression : Material->GetExpressions())
	{
		if (auto* Existing = Cast<UMaterialExpressionCustom>(Expression))
		{
			if (Existing->Description == TEXT("Vegetation moving water film"))
			{
				Material->Modify();
				if (!AcWorldMaterialWeather::FConsumers(*Material).ReachesRoot(*Existing))
				{
					Orphaned = Existing;
					break;
				}
				return SetVegetationCode(Material, Existing, bTree, bGrassFoliage, bAllLeaf) &&
					ConnectVegetationTierGates(Material, *Existing);
			}
			if (Existing->Description == TEXT("Vegetation wet-up and recovery")) { Previous = Existing; }
		}
	}
	if (Orphaned) { DeleteOrphanedVegetationWeather(Material, Orphaned); }
	auto* Weather = LoadObject<UMaterialParameterCollection>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
	auto* Coverage = LoadObject<UTexture>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/T_AcCoverageDefault.T_AcCoverageDefault"));
	if (!Weather || !Coverage) { return false; }
	auto* Data = Material->GetEditorOnlyData();
	if (Previous)
	{
		// Upgrade the first calibration without stacking another response on its output.
		for (const FCustomInput& Pin : Previous->Inputs)
		{
			if (Pin.InputName == TEXT("DryColor")) { Data->BaseColor.Connect(Pin.Input.OutputIndex, Pin.Input.Expression); }
			if (Pin.InputName == TEXT("DryRoughness")) { Data->Roughness.Connect(Pin.Input.OutputIndex, Pin.Input.Expression); }
			if (Pin.InputName == TEXT("DrySpecular")) { Data->Specular.Connect(Pin.Input.OutputIndex, Pin.Input.Expression); }
		}
		UMaterialEditingLibrary::DeleteMaterialExpression(Material, Previous);
	}
	if (!Data->BaseColor.Expression || !Data->Roughness.Expression || !Data->Specular.Expression) { return false; }
	Material->Modify();
	auto Node = [Material](UClass* Class) {
		return UMaterialEditingLibrary::CreateMaterialExpression(Material, Class, 1200, 0);
	};
	auto* Wet = CastChecked<UMaterialExpressionCustom>(Node(UMaterialExpressionCustom::StaticClass()));
	Wet->Description = TEXT("Vegetation moving water film");
	Wet->OutputType = CMOT_Float3;
	Wet->Inputs.Reset();
	auto Input = [Wet](const TCHAR* Name, UMaterialExpression* Expression, int32 Output = 0) {
		auto& Pin = Wet->Inputs.AddDefaulted_GetRef();
		Pin.InputName = Name;
		Pin.Input.Connect(Output, Expression);
	};
	Input(TEXT("DryColor"), Data->BaseColor.Expression, Data->BaseColor.OutputIndex);
	Input(TEXT("DryRoughness"), Data->Roughness.Expression, Data->Roughness.OutputIndex);
	Input(TEXT("DrySpecular"), Data->Specular.Expression, Data->Specular.OutputIndex);
	Input(TEXT("Color"), Node(UMaterialExpressionVertexColor::StaticClass()));
	Input(TEXT("Normal"), Node(UMaterialExpressionVertexNormalWS::StaticClass()));
	auto* Position = CastChecked<UMaterialExpressionWorldPosition>(Node(UMaterialExpressionWorldPosition::StaticClass()));
	Position->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
	Input(TEXT("Position"), Position);
	Input(TEXT("Time"), Node(UMaterialExpressionTime::StaticClass()));
	auto Collection = [&](const TCHAR* Name, UMaterialParameterCollection* MPC, const TCHAR* Parameter) {
		auto* P = CastChecked<UMaterialExpressionCollectionParameter>(Node(UMaterialExpressionCollectionParameter::StaticClass()));
		P->Collection = MPC; P->ParameterName = Parameter; P->ParameterId = MPC->GetParameterId(Parameter);
		Input(Name, P);
	};
	Collection(TEXT("Wetness"), Weather, TEXT("Wetness"));
	auto Scalar = [&](const TCHAR* Name, float Default) {
		auto* P = CastChecked<UMaterialExpressionScalarParameter>(Node(UMaterialExpressionScalarParameter::StaticClass()));
		P->ParameterName = Name; P->DefaultValue = Default; Input(Name, P);
	};
	Scalar(TEXT("SurfaceResponseStrength"), 0.0f);
	Scalar(TEXT("CoverageRoofBaseM"), 0.0f);
	Scalar(TEXT("CoverageRoofRangeM"), 0.1f);
	Scalar(TEXT("CoverageHasHeight"), 0.0f);
	auto* Texture = CastChecked<UMaterialExpressionTextureObjectParameter>(Node(UMaterialExpressionTextureObjectParameter::StaticClass()));
	Texture->ParameterName = TEXT("Coverage"); Texture->Texture = Coverage; Input(TEXT("CoverageTexture"), Texture);
	for (const TCHAR* Name : { TEXT("WetRoughness"), TEXT("WetSpecular") })
	{
		auto& Output = Wet->AdditionalOutputs.AddDefaulted_GetRef();
		Output.OutputName = Name; Output.OutputType = CMOT_Float1;
	}
	auto& FilmNormal = Wet->AdditionalOutputs.AddDefaulted_GetRef();
	FilmNormal.OutputName = TEXT("FilmNormalDelta"); FilmNormal.OutputType = CMOT_Float3;
	if (!SetVegetationCode(Material, Wet, bTree, bGrassFoliage, bAllLeaf)) { return false; }
	Data->BaseColor.Connect(0, Wet);
	Wet->RebuildOutputs();
	Data->Roughness.Connect(1, Wet);
	Data->Specular.Connect(2, Wet);
	UMaterialExpression* Delta = Wet;
	int32 DeltaOutput = 3;
	if (Material->bTangentSpaceNormal)
	{
		auto* Transform = CastChecked<UMaterialExpressionTransform>(Node(UMaterialExpressionTransform::StaticClass()));
		Transform->TransformSourceType = TRANSFORMSOURCE_World;
		Transform->TransformType = TRANSFORM_Tangent;
		Transform->Input.Connect(3, Wet);
		Delta = Transform; DeltaOutput = 0;
	}
	auto* Add = CastChecked<UMaterialExpressionAdd>(Node(UMaterialExpressionAdd::StaticClass()));
	if (Data->Normal.Expression) { Add->A.Connect(Data->Normal.OutputIndex, Data->Normal.Expression); }
	else if (Material->bTangentSpaceNormal)
	{
		auto* Flat = CastChecked<UMaterialExpressionConstant3Vector>(Node(UMaterialExpressionConstant3Vector::StaticClass()));
		Flat->Constant = FLinearColor(0, 0, 1, 0); Add->A.Connect(0, Flat);
	}
	else { Add->A.Connect(0, Node(UMaterialExpressionVertexNormalWS::StaticClass())); }
	Add->B.Connect(DeltaOutput, Delta);
	auto* Normalize = CastChecked<UMaterialExpressionNormalize>(Node(UMaterialExpressionNormalize::StaticClass()));
	Normalize->VectorInput.Connect(0, Add);
	Data->Normal.Connect(0, Normalize);
	return ConnectVegetationTierGates(Material, *Wet);
}

bool UAcSurfaceMaterialGeneratorLibrary::AddVegetationTierGates(UMaterial* Material)
{
	if (!Material) { return false; }
	for (UMaterialExpression* Expression : Material->GetExpressions())
	{
		auto* Wet = Cast<UMaterialExpressionCustom>(Expression);
		if (Wet && Wet->Description == TEXT("Vegetation moving water film"))
		{
			// An orphaned film needs ComposeVegetationWeather, which knows the plant kind.
			if (!AcWorldMaterialWeather::FConsumers(*Material).ReachesRoot(*Wet)) { return false; }
			Material->Modify();
			return ConnectVegetationTierGates(Material, *Wet);
		}
	}
	return false;
}

bool UAcSurfaceMaterialGeneratorLibrary::ComposeDressingWeather(UMaterial& Material, float DrySpecular)
{
	auto* Specular = CastChecked<UMaterialExpressionConstant>(UMaterialEditingLibrary::CreateMaterialExpression(
		&Material, UMaterialExpressionConstant::StaticClass(), -250, 400));
	Specular->R = DrySpecular;
	Material.GetEditorOnlyData()->Specular.Connect(0, Specular);
	if (!ComposeVegetationWeather(&Material)) { return false; }
	UAcWorldMaterialWeatherLibrary::ClearWeatherExemption(&Material);
	return true;
}

bool UAcSurfaceMaterialGeneratorLibrary::BuildBiomeDressingMaterials()
{
	return BuildAcBiomeStoneMaterial() && BuildAcBiomeTundraStoneMaterial() && BuildAcBiomeBarkMaterial();
}

bool UAcSurfaceMaterialGeneratorLibrary::ConnectSnowDisplacement(UMaterial* Material,
	UMaterialExpression* Expression, float MagnitudeCm)
{
	if (!Material || !Expression || Expression->GetTypedOuter<UMaterial>() != Material)
	{
		return false;
	}
	Material->Modify();
	Material->bEnableTessellation = true;
	Material->DisplacementScaling.Magnitude = FMath::Max(MagnitudeCm, 0.0f);
	Material->DisplacementScaling.Center = 0.0f;
	return UMaterialEditingLibrary::ConnectMaterialProperty(Expression, FString(), MP_Displacement);
}

bool UAcSurfaceMaterialGeneratorLibrary::IsStaticSwitchOverriddenTo(const UMaterialInstanceConstant* Instance,
	FName ParameterName, bool bValue)
{
	if (!Instance) { return false; }
	bool bOverriddenValue = false;
	FGuid ExpressionGuid;
	return Instance->GetStaticSwitchParameterValue(FHashedMaterialParameterInfo(ParameterName), bOverriddenValue,
		ExpressionGuid, /*bOveriddenOnly*/ true) && bOverriddenValue == bValue;
}

void UAcSurfaceMaterialGeneratorLibrary::RefreshMaterialInstanceInMemory(UMaterialInstanceConstant* Instance)
{
	if (!Instance) { return; }
	UPackage* Package = Instance->GetPackage();
	const bool bWasDirty = Package->IsDirty();
	UMaterialEditingLibrary::UpdateMaterialInstance(Instance);
	if (!bWasDirty)
	{
		Package->SetDirtyFlag(false);
	}
}
