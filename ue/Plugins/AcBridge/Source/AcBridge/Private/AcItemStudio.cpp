#include "AcItemStudio.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcItemReplacement.h"
#include "AcItemStudioCapture.h"
#include "AcItemStudioElement.h"
#include "AcItemStudioMotion.h"
#include "AcItemStudioPalette.h"
#include "AcItemStudioRecolor.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcScreenshot.h"
#include "AcWeaponElementPlacement.h"
#include "AcWeaponElementRegistry.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "AcRuntimeStaticMesh.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonValue.h"
#include "Dom/JsonObject.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraSystem.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "TextureResource.h"
#include "Math/RotationMatrix.h"
#include "NiagaraComponent.h"
#include "Misc/Paths.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SceneInterface.h"
#include "Util/AcContactSheet.h"

/** The presets' intensities are relative; this brings them to a good exposure at Exposure 0. */
static constexpr float GAcItemStudioLightScale = 0.8f;

bool AcItemStudio::ParseLighting(const FString& Text, ELighting& OutLighting)
{
	static const TPair<const TCHAR*, ELighting> Names[] = {{TEXT("studio"), ELighting::Studio},
		{TEXT("overcast"), ELighting::Overcast}, {TEXT("sunset"), ELighting::Sunset}, {TEXT("torch"), ELighting::Torch},
		{TEXT("stripes"), ELighting::Stripes}};
	for (const TPair<const TCHAR*, ELighting>& Name : Names)
	{
		if (Text.Equals(Name.Key, ESearchCase::IgnoreCase))
		{
			OutLighting = Name.Value;
			return true;
		}
	}
	return false;
}

bool AcItemStudio::ParseView(const FString& Text, EView& OutView)
{
	static const TPair<const TCHAR*, EView> Names[] = {{TEXT("lit"), EView::Lit}, {TEXT("basecolor"), EView::BaseColor},
		{TEXT("normal"), EView::Normal}, {TEXT("regions"), EView::Regions}};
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

bool AcItemStudio::ParseSide(const FString& Text, ESide& OutSide)
{
	static const TPair<const TCHAR*, ESide> Names[] = {{TEXT("remastered"), ESide::Remastered},
		{TEXT("classic"), ESide::Classic}, {TEXT("compare"), ESide::Compare}, {TEXT("candidate"), ESide::Candidate}};
	for (const TPair<const TCHAR*, ESide>& Name : Names)
	{
		if (Text.Equals(Name.Key, ESearchCase::IgnoreCase))
		{
			OutSide = Name.Value;
			return true;
		}
	}
	return false;
}

bool AcItemStudio::ParseElement(const FString& Text, FString& OutElement)
{
	if (Text.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		OutElement.Reset();
		return true;
	}
	const EAcWeaponElement Element = FAcWeaponElementRegistry::Shipped().Find(Text);
	if (Element == EAcWeaponElement::None)
	{
		return false;
	}
	OutElement = AcWeaponElement::GetName(Element);
	return true;
}

TArray<FString> AcItemStudio::GetElementNames()
{
	return FAcWeaponElementRegistry::Shipped().GetNames();
}

bool AcItemStudio::ParseMotion(const FString& Text, EMotion& OutMotion)
{
	static const TPair<const TCHAR*, EMotion> Names[] = {{TEXT("none"), EMotion::None}, {TEXT("swing"), EMotion::Swing},
		{TEXT("run"), EMotion::Run}, {TEXT("idle"), EMotion::Idle}};
	for (const TPair<const TCHAR*, EMotion>& Name : Names)
	{
		if (Text.Equals(Name.Key, ESearchCase::IgnoreCase))
		{
			OutMotion = Name.Value;
			return true;
		}
	}
	return false;
}

bool AcItemStudio::ParsePose(const FString& Text, FOptions& InOutOptions)
{
	if (Text.Equals(TEXT("item"), ESearchCase::IgnoreCase))
	{
		InOutOptions.Pose = EPose::Item;
		return true;
	}
	static const TPair<const TCHAR*, double> Names[] = {{TEXT("level"), 0.0}, {TEXT("raised"), 55.0}, {TEXT("down"), -90.0}};
	for (const TPair<const TCHAR*, double>& Name : Names)
	{
		if (Text.Equals(Name.Key, ESearchCase::IgnoreCase))
		{
			InOutOptions.Pose = EPose::World;
			InOutOptions.PosePitch = Name.Value;
			return true;
		}
	}
	return false;
}

/** The latest a motion's first frame may start: the studio simulates its way there in fixed steps, synchronously. */
static constexpr double GAcStudioMaxSeekSeconds = 30.0;

double AcItemStudio::GetFrameSeconds(const FOptions& Options, int32 Index)
{
	return FMath::Clamp(Options.Seek, 0.0, GAcStudioMaxSeekSeconds) +
		Index / FMath::Clamp(Options.FramesPerSecond, 1.0, 120.0);
}

/** Frames a motion's contact sheet holds at most. */
static constexpr int32 GAcStudioMaxFrames = 64;

namespace
{
/** One studio light, placed in the camera's frame in units of the item's radius. */
struct FAcStudioLight
{
	/** Toward the camera, to its right, and up the frame. */
	FVector Offset{FVector::ZeroVector};
	float Intensity = 0.0f;
	FLinearColor Color{FLinearColor::White};
	bool bShadows = false;
};
}

static TArray<FAcStudioLight> AcStudioLights(AcItemStudio::ELighting Lighting)
{
	using AcItemStudio::ELighting;
	switch (Lighting)
	{
	case ELighting::Overcast:
	{
		TArray<FAcStudioLight> Lights;
		for (int32 Index = 0; Index < 6; ++Index)
		{
			const double Angle = Index * UE_TWO_PI / 6.0;
			Lights.Add({FVector(FMath::Cos(Angle) * 3.0, FMath::Sin(Angle) * 3.0, 1.5), 2.5f,
				FLinearColor(0.92f, 0.95f, 1.0f)});
		}
		return Lights;
	}
	case ELighting::Sunset:
		return {{FVector(1.0, 3.0, 0.4), 14.0f, FLinearColor(1.0f, 0.62f, 0.32f), true},
			{FVector(1.5, -2.5, 1.0), 2.0f, FLinearColor(0.45f, 0.55f, 0.9f)}};
	case ELighting::Torch:
		return {{FVector(1.4, -1.0, -0.3), 9.0f, FLinearColor(1.0f, 0.55f, 0.22f), true},
			{FVector(-2.0, 1.5, 1.0), 0.5f, FLinearColor(0.3f, 0.35f, 0.5f)}};
	case ELighting::Stripes:
		return {};  // computed from the surface normals instead (AcStripeImage)
	case ELighting::Studio:
	default:
		return {{FVector(2.5, -1.6, 1.8), 10.0f, FLinearColor(1.0f, 0.96f, 0.9f), true},
			{FVector(2.5, 1.8, 0.4), 4.0f, FLinearColor(0.9f, 0.95f, 1.0f)},
			{FVector(-2.5, 0.6, 2.0), 8.0f, FLinearColor::White}};
	}
}

namespace
{
/** The camera for a shot, in the item's own frame (the studio places the item at GAcItemStudioOrigin). */
struct FAcStudioView
{
	FVector Target{FVector::ZeroVector};
	FVector Eye{FVector::ZeroVector};
	FVector Forward{FVector::ZeroVector};
	FVector Right{FVector::ZeroVector};
	FVector Up{FVector::ZeroVector};
	FRotator Rotation{FRotator::ZeroRotator};
	double Radius = 1.0;
	double Distance = 1.0;
};
}

/** The meshes a shot shows, left to right: Classic, the accepted payload, then the candidate, each a compare has. */
static TArray<AcItemStudio::ESide> AcStudioPanels(const AcItemStudio::FOptions& Options, bool bHasClassic,
	bool bHasPayload, bool bHasCandidate)
{
	using AcItemStudio::ESide;
	if (Options.Side != ESide::Compare)
	{
		return {Options.Side};
	}
	TArray<ESide> Panels;
	if (bHasClassic)
	{
		Panels.Add(ESide::Classic);
	}
	if (bHasPayload)
	{
		Panels.Add(ESide::Remastered);
	}
	if (bHasCandidate)
	{
		Panels.Add(ESide::Candidate);
	}
	return Panels;
}

/** The mesh a side draws: the Classic canonical mesh, or the payload's or candidate's LOD Lod (Classic has only
 *  one). */
static const FAcRuntimeStaticMeshData* AcStudioMeshData(uint32 SetupId, AcItemStudio::ESide Side, int32 Lod,
	const TMap<uint32, uint32>& Textures)
{
	if (Side == AcItemStudio::ESide::Classic)
	{
		return AcItemReplacement::FindClassicMesh(SetupId);
	}
	const FString Directory = AcStudioDirectory(SetupId, Side, Textures);
	return Directory.IsEmpty() ? nullptr : AcItemReplacement::FindPayloadMesh(Directory, Lod);
}

/** The panels side by side, in order. */
static void AcStudioCompose(TArray<FImage>& Shots, FImage& OutImage)
{
	if (Shots.Num() == 1)
	{
		OutImage = MoveTemp(Shots[0]);
		return;
	}
	int32 Width = 0;
	int32 Height = 0;
	for (const FImage& Shot : Shots)
	{
		Width += Shot.SizeX;
		Height = FMath::Max(Height, static_cast<int32>(Shot.SizeY));
	}
	OutImage.Init(Width, Height, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	TArrayView64<FColor> Out = OutImage.AsBGRA8();
	int32 Left = 0;
	for (const FImage& Shot : Shots)
	{
		const TArrayView64<const FColor> In = Shot.AsBGRA8();
		for (int32 Y = 0; Y < static_cast<int32>(Shot.SizeY); ++Y)
		{
			for (int32 X = 0; X < static_cast<int32>(Shot.SizeX); ++X)
			{
				Out[static_cast<int64>(Y) * Width + Left + X] = In[static_cast<int64>(Y) * Shot.SizeX + X];
			}
		}
		Left += Shot.SizeX;
	}
}

static void AcAddBounds(const FAcRuntimeStaticMeshData* Mesh, FBox& InOutBounds)
{
	if (Mesh)
	{
		for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh->Vertices)
		{
			InOutBounds += FVector(Vertex.Position);
		}
	}
}

/** How far the camera stands to frame a sphere of Radius at Options' zoom. */
static double AcStudioDistance(double Radius, const AcItemStudio::FOptions& Options)
{
	return Radius / FMath::Sin(FMath::DegreesToRadians(GAcItemStudioFieldOfView * 0.5)) * 1.05
		/ FMath::Clamp(Options.Zoom, 0.25, 50.0);
}

/**
 * Frame the item: its longest axis runs up the picture, and yaw 0 looks at the face across its thinnest axis (a
 * blade's flat, a shield's front). Up turns with the pitch (the direction the eye moves as pitch grows), so the
 * camera can tumble over the item's ends without flipping.
 */
static FAcStudioView AcStudioFrame(const FBox& Bounds, const AcItemStudio::FOptions& Options)
{
	const FVector Extent = Bounds.GetExtent();
	const int32 LongAxis = Extent.X >= Extent.Y && Extent.X >= Extent.Z ? 0 : Extent.Y >= Extent.Z ? 1 : 2;
	const int32 ThinAxis = Extent.X <= Extent.Y && Extent.X <= Extent.Z ? 0 : Extent.Y <= Extent.Z ? 1 : 2;
	FVector Long{FVector::ZeroVector};
	FVector Thin{FVector::ZeroVector};
	Long[LongAxis] = 1.0;
	Thin[ThinAxis == LongAxis ? (LongAxis + 1) % 3 : ThinAxis] = 1.0;
	const FVector Across = FVector::CrossProduct(Long, Thin);
	const double Yaw = FMath::DegreesToRadians(Options.Yaw);
	const double Pitch = FMath::DegreesToRadians(Options.Pitch);
	const FVector Level = Thin * FMath::Cos(Yaw) + Across * FMath::Sin(Yaw);
	const FVector ToEye = Level * FMath::Cos(Pitch) + Long * FMath::Sin(Pitch);
	FAcStudioView View;
	View.Radius = FMath::Max(1.0, Extent.Size());
	View.Distance = AcStudioDistance(View.Radius, Options);
	View.Target = Bounds.GetCenter();
	if (Options.Focus >= 0.0)
	{
		View.Target += Long * ((FMath::Clamp(Options.Focus, 0.0, 1.0) - 0.5) * 2.0 * Extent[LongAxis]);
	}
	View.Eye = View.Target + ToEye * View.Distance;
	const FMatrix Frame = FRotationMatrix::MakeFromXZ(-ToEye, Long * FMath::Cos(Pitch) - Level * FMath::Sin(Pitch));
	View.Forward = Frame.GetUnitAxis(EAxis::X);
	View.Right = Frame.GetUnitAxis(EAxis::Y);
	View.Up = Frame.GetUnitAxis(EAxis::Z);
	View.Rotation = Frame.Rotator();
	return View;
}

/** A held shot's camera, in the world (about the studio origin): aimed at Target from Options' yaw and pitch as world
 *  angles, upright, so what falls under gravity falls down the picture. */
static FAcStudioView AcStudioWorldFrame(const FVector& Target, double Radius, const AcItemStudio::FOptions& Options)
{
	const FVector ToEye = AcItemStudioMotion::FindEyeDirection(Options.Yaw, Options.Pitch);
	FAcStudioView View;
	View.Radius = FMath::Max(1.0, Radius);
	View.Distance = AcStudioDistance(View.Radius, Options);
	View.Target = Target;
	View.Eye = Target + ToEye * View.Distance;
	const FMatrix Frame = FRotationMatrix::MakeFromXZ(-ToEye, FVector::UpVector);
	View.Forward = Frame.GetUnitAxis(EAxis::X);
	View.Right = Frame.GetUnitAxis(EAxis::Y);
	View.Up = Frame.GetUnitAxis(EAxis::Z);
	View.Rotation = Frame.Rotator();
	return View;
}

/** View turned by Rotation about the studio origin. */
static FAcStudioView AcStudioRotateView(const FAcStudioView& View, const FQuat& Rotation)
{
	FAcStudioView Turned = View;
	Turned.Target = Rotation.RotateVector(View.Target);
	Turned.Eye = Rotation.RotateVector(View.Eye);
	Turned.Forward = Rotation.RotateVector(View.Forward);
	Turned.Right = Rotation.RotateVector(View.Right);
	Turned.Up = Rotation.RotateVector(View.Up);
	Turned.Rotation = (Rotation * View.Rotation.Quaternion()).Rotator();
	return Turned;
}

/**
 * A still shot's camera in the item's own frame, where Pick and the marks work, and OutHold, the rotation that holds
 * the item in the world (identity unless Options hold it). A held item is framed by its own geometry as in its own
 * frame, aimed at its centre or at Focus, from the hand (0) to the striking end (1).
 */
static FAcStudioView AcStudioItemView(const FBox& Bounds, const AcItemStudio::FOptions& Options, FQuat& OutHold)
{
	if (!AcItemStudioMotion::IsHeld(Options))
	{
		OutHold = FQuat::Identity;
		return AcStudioFrame(Bounds, Options);
	}
	FVector Length{FVector::ZeroVector};
	FVector Face{FVector::ZeroVector};
	AcItemStudioMotion::FindAxes(Bounds, Length, Face);
	OutHold = AcItemStudioMotion::FindHoldRotation(Length, Face, Options);
	const FVector Extent = Bounds.GetExtent();
	FVector Target = Bounds.GetCenter();
	if (Options.Focus >= 0.0)
	{
		Target += Length * ((FMath::Clamp(Options.Focus, 0.0, 1.0) - 0.5) * 2.0 * FMath::Abs(Extent | Length));
	}
	return AcStudioRotateView(AcStudioWorldFrame(OutHold.RotateVector(Target), Extent.Size(), Options), OutHold.Inverse());
}

/**
 * A motion's camera, in the world: framing every place the held item's bounds reach over the frames (less what the
 * camera keeps pace with), aimed at their centre.
 */
static FAcStudioView AcStudioMotionFrame(const FBox& Bounds, const FQuat& Hold, const FVector& WorldLength,
	const FVector& WorldFace, const AcItemStudio::FOptions& Options, int32 FrameCount)
{
	constexpr int32 SamplesPerFrame = 4;
	FBox Swept(ForceInit);
	const double First = AcItemStudio::GetFrameSeconds(Options, 0);
	const double Last = AcItemStudio::GetFrameSeconds(Options, FrameCount - 1);
	const int32 Samples = FMath::Max(1, (FrameCount - 1) * SamplesPerFrame);
	for (int32 Sample = 0; Sample <= Samples; ++Sample)
	{
		const AcItemStudioMotion::FMotionPose Pose =
			AcItemStudioMotion::Evaluate(Options, WorldLength, WorldFace,
				FMath::Lerp(First, Last, static_cast<double>(Sample) / Samples));
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Point((Corner & 1) ? Bounds.Max.X : Bounds.Min.X, (Corner & 2) ? Bounds.Max.Y : Bounds.Min.Y,
				(Corner & 4) ? Bounds.Max.Z : Bounds.Min.Z);
			Swept += Pose.Rotation.RotateVector(Hold.RotateVector(Point)) + Pose.Offset - Pose.Follow;
		}
	}
	return AcStudioWorldFrame(Swept.GetCenter(), Swept.GetExtent().Size(), Options);
}

/** Where a point in the item's frame lands in one square panel, 0..1; false behind the camera. */
static bool AcStudioProject(const FAcStudioView& View, const FVector& Point, FVector2D& OutPanelPoint)
{
	const FVector Offset = Point - View.Eye;
	const double Depth = FVector::DotProduct(Offset, View.Forward);
	if (Depth <= KINDA_SMALL_NUMBER)
	{
		return false;
	}
	const double TanHalf = FMath::Tan(FMath::DegreesToRadians(GAcItemStudioFieldOfView * 0.5));
	OutPanelPoint.X = 0.5 + FVector::DotProduct(Offset, View.Right) / (Depth * TanHalf) * 0.5;
	OutPanelPoint.Y = 0.5 - FVector::DotProduct(Offset, View.Up) / (Depth * TanHalf) * 0.5;
	return true;
}

/** Numbered rings at each mark, on every panel: bright on the mesh it was placed on, pale on the others. */
static void AcStudioDrawMarks(FImage& Image, const TArray<AcItemStudio::ESide>& Panels, const FAcStudioView& View,
	const TArray<AcItemStudio::FMark>& Marks)
{
	const int32 Size = static_cast<int32>(Image.SizeY);
	const int32 Ring = FMath::Max(8, Size / 28);
	const int32 Scale = FMath::Max(2, Size / 256);
	for (int32 Number = 0; Number < Marks.Num(); ++Number)
	{
		FVector2D Point{FVector2D::ZeroVector};
		if (!AcStudioProject(View, Marks[Number].Position, Point))
		{
			continue;
		}
		for (int32 Panel = 0; Panel < Panels.Num(); ++Panel)
		{
			const FColor Color = Panels[Panel] == Marks[Number].Side ? FColor(255, 214, 0) : FColor(120, 220, 255);
			const int32 CentreX = Panel * Size + FMath::RoundToInt32(Point.X * Size);
			const int32 CentreY = FMath::RoundToInt32(Point.Y * Size);
			for (int32 Step = 0; Step < Ring * 8; ++Step)
			{
				const double Angle = Step * UE_TWO_PI / (Ring * 8);
				for (int32 Width = -1; Width <= 1; ++Width)
				{
					const double Reach = Ring + Width;
					AcContactSheet::Plot(Image, CentreX + FMath::RoundToInt32(FMath::Cos(Angle) * Reach),
						CentreY + FMath::RoundToInt32(FMath::Sin(Angle) * Reach), Color);
				}
			}
			const int32 Left = CentreX + Ring + 3;
			const int32 Top = CentreY - Ring - 3 * Scale;
			AcContactSheet::DrawNumber(Image, Left + 1, Top + 1, Number + 1, Scale, FColor::Black);
			AcContactSheet::DrawNumber(Image, Left, Top, Number + 1, Scale, Color);
		}
	}
}

bool AcItemStudio::ResolvePalette(const FOptions& Options, FString& OutError, bool& bOutPending)
{
	bOutPending = false;
	if (!AcStudioDrawsWeenie(Options))
	{
		return true;
	}
	const uint32 SetupId = AcItemReplacement::FindItem(Options.Item);
	if (SetupId == 0)
	{
		OutError = FString::Printf(TEXT("'%s' is not a registered item"), *Options.Item);
		return false;
	}
	return AcFindLootPalette(SetupId, Options, OutError, bOutPending) != nullptr;
}

bool AcItemStudio::ListPalettes(const FString& Item, int32 Wcid, TArray<FPaletteChoice>& OutChoices, FString& OutError,
	bool& bOutPending)
{
	bOutPending = false;
	const uint32 SetupId = AcItemReplacement::FindItem(Item);
	if (SetupId == 0)
	{
		OutError = FString::Printf(TEXT("'%s' is not a registered item"), *Item);
		return false;
	}
	const TArray<FPaletteChoice>* Choices = AcFindLootPaletteTemplates(SetupId, Wcid, OutError, bOutPending);
	if (!Choices)
	{
		return false;
	}
	OutChoices = *Choices;
	return true;
}

bool AcItemStudio::Render(UWorld& World, const FOptions& Options, FImage& OutImage, FString& OutError, bool& bOutPending,
	TArray<ESide>* OutPanels, TArray<FImage>* OutFrames)
{
	bOutPending = false;
	OutError.Reset();
	const uint32 SetupId = AcItemReplacement::FindItem(Options.Item);
	if (SetupId == 0)
	{
		OutError = FString::Printf(TEXT("'%s' is not a registered item (a Setup id, or a payload or candidate directory "
			"name)"), *Options.Item);
		return false;
	}
	if (Options.Palette != INDEX_NONE && Options.View == EView::Regions)
	{
		OutError = TEXT("a palette draws the lit, basecolor or normal view; regions shows every palette's ranges");
		return false;
	}
	// A loot palette, or a weenie's texture changes without one.
	const FAcLootPalette* Palette = nullptr;
	if (AcStudioDrawsWeenie(Options))
	{
		Palette = AcFindLootPalette(SetupId, Options, OutError, bOutPending);
		if (!Palette)
		{
			return false;
		}
	}
	// The texture set drawn: the weenie's, else a material payload's (#4293), whose look Classic then takes too.
	const TMap<uint32, uint32> Textures = AcStudioTextures(SetupId, Options);
	FAcLootPalette MaterialLook;
	if (!Palette && !Textures.IsEmpty() && Options.View != EView::Regions)
	{
		MaterialLook.TextureChanges = Textures;
		MaterialLook.Description = FString::Printf(TEXT("Classic in %s's textures"), *Options.Item);
		Palette = &MaterialLook;
	}
	// The authored sides: the accepted payload and the candidate, each drawn when the shot asks for it and it exists.
	const bool bHasPayload = !AcStudioDirectory(SetupId, ESide::Remastered, Textures).IsEmpty();
	const bool bHasCandidate = !AcStudioDirectory(SetupId, ESide::Candidate, Textures).IsEmpty();
	if (Options.Side == ESide::Remastered && !bHasPayload)
	{
		OutError = AcItemReplacement::HasMaterials(SetupId)
			? FString::Printf(TEXT("'%s' has no payload for the textures this weenie draws; it draws Classic in game "
				"(side classic)"), *Options.Item)
			: bHasCandidate
			? FString::Printf(TEXT("'%s' has only a candidate so far (side candidate or compare)"), *Options.Item)
			: FString::Printf(TEXT("'%s' has no payload yet, only its Classic mesh (side classic or compare)"), *Options.Item);
		return false;
	}
	if (Options.Side == ESide::Candidate && !bHasCandidate)
	{
		OutError = FString::Printf(TEXT("'%s' has no candidate (pipeline payload --candidate writes one)"), *Options.Item);
		return false;
	}
	const bool bCompare = Options.Side == ESide::Compare;
	TArray<ESide> Authored;
	if (Options.Side == ESide::Remastered || (bCompare && bHasPayload))
	{
		Authored.Add(ESide::Remastered);
	}
	if (Options.Side == ESide::Candidate || (bCompare && bHasCandidate))
	{
		Authored.Add(ESide::Candidate);
	}
	FAcStudioStage Stage;
	AActor* Owner = World.GetWorldSettings();
	TMap<ESide, UStaticMesh*> Meshes;
	for (const ESide Side : Authored)
	{
		const TCHAR* Name = Side == ESide::Candidate ? TEXT("candidate") : TEXT("Remastered payload");
		UStaticMesh* Mesh = Owner ? AcItemReplacement::FindMesh(*Owner, AcStudioDirectory(SetupId, Side, Textures)) : nullptr;
		if (!Mesh)
		{
			OutError = FString::Printf(TEXT("the %s for 0x%08X did not load (see the log)"), Name, SetupId);
			return false;
		}
		if (!AcStudioMeshData(SetupId, Side, Options.Lod, Textures))
		{
			OutError = FString::Printf(TEXT("the %s of '%s' has no LOD %d (a one-mesh payload has only LOD 0)"), Name,
				*Options.Item, Options.Lod);
			return false;
		}
		Meshes.Add(Side, Mesh);
	}
	if (Options.Side == ESide::Classic || (bCompare && Options.bWithClassic))
	{
		UStaticMesh* ClassicMesh = AcFindClassicMesh(World, SetupId, bOutPending);
		if (bOutPending)
		{
			OutError = TEXT("the Classic mesh is loading");
			return false;
		}
		if (ClassicMesh)
		{
			Meshes.Add(ESide::Classic, ClassicMesh);
		}
		else if (Options.Side == ESide::Classic)
		{
			OutError = TEXT("the Classic mesh is unavailable (is the player's content mounted?)");
			return false;
		}
		else
		{
			OutError = TEXT("Classic mesh unavailable; showing the authored sides only");
		}
	}
	const EShaderPlatform ShaderPlatform = World.Scene ? World.Scene->GetShaderPlatform() : GMaxRHIShaderPlatform;
	TMap<ESide, AStaticMeshActor*> Actors;
	for (const TPair<ESide, UStaticMesh*>& Mesh : Meshes)
	{
		if (!AcPrepareStudioMaterials(*Mesh.Value, ShaderPlatform, OutError))
		{
			return false;
		}
		AStaticMeshActor* Actor = AcSpawnStudioMesh(World, *Mesh.Value, Mesh.Key == ESide::Classic ? 0 : Options.Lod, Stage);
		if (!Actor)
		{
			OutError = TEXT("could not place the item in the studio");
			return false;
		}
		Actors.Add(Mesh.Key, Actor);
	}
	// An alias whose surfaces show other textures than its base's draws them tinted (#3291), as in game; a palette
	// below recolours that look.
	for (const ESide Side : Authored)
	{
		bool bVariantPending = false;
		const TArray<UMaterialInterface*> Variant = AcItemReplacement::FindVariantMaterials(*Owner,
			AcStudioDirectory(SetupId, Side, Textures), SetupId, &bVariantPending);
		if (bVariantPending)
		{
			bOutPending = true;
			OutError = TEXT("the variant's hue map is being prepared");
			return false;
		}
		UStaticMeshComponent* Component = Actors[Side]->GetStaticMeshComponent();
		if (Variant.Num() != Component->GetNumMaterials())
		{
			continue;
		}
		for (int32 Slot = 0; Slot < Variant.Num(); ++Slot)
		{
			if (!AcPrepareStudioMaterial(*Variant[Slot], ShaderPlatform, OutError))
			{
				return false;
			}
			Component->SetMaterial(Slot, Variant[Slot]);
		}
	}
	if (Options.View == EView::Regions)
	{
		FString Note;
		if (!AcApplyRegionMaterials(World, SetupId, Options, Textures, Actors, ShaderPlatform, Stage, OutError, Note,
			bOutPending))
		{
			return false;
		}
		if (!Note.IsEmpty())
		{
			OutError = OutError.IsEmpty() ? Note : OutError + TEXT("; ") + Note;
		}
	}
	if (Palette)
	{
		FString Note;
		if (!AcApplyLootPalette(World, SetupId, *Palette, Actors, ShaderPlatform, Stage, OutError, Note, bOutPending))
		{
			return false;
		}
		Note = Note.IsEmpty() ? Palette->Description : Palette->Description + TEXT("; ") + Note;
		OutError = OutError.IsEmpty() ? Note : OutError + TEXT("; ") + Note;
	}

	// Framed on every shown mesh's vertices (they share the Setup's frame), the same bounds Pick uses.
	TArray<ESide> Panels = AcStudioPanels(Options, Actors.Contains(ESide::Classic), Actors.Contains(ESide::Remastered),
		Actors.Contains(ESide::Candidate));
	if (Panels.IsEmpty())
	{
		OutError = TEXT("nothing to show: the item has neither a payload nor a Classic mesh here");
		return false;
	}
	const bool bMotion = Options.Motion != EMotion::None;
	if (bMotion && Panels.Num() > 1)
	{
		// A motion's contact sheet follows one side.
		Panels = {Panels.Contains(ESide::Remastered) ? ESide::Remastered
			: Panels.Contains(ESide::Candidate) ? ESide::Candidate : ESide::Classic};
	}
	FBox Bounds(ForceInit);
	for (const ESide Panel : Panels)
	{
		// The detail LOD frames every LOD, so switching LOD keeps the camera where it is.
		AcAddBounds(AcStudioMeshData(SetupId, Panel, 0, Textures), Bounds);
	}
	if (!Bounds.IsValid)
	{
		OutError = TEXT("the item's mesh data did not load");
		return false;
	}
	// A held item turns in the world (about its grip, the origin); the camera then works in the world too.
	FQuat Hold{FQuat::Identity};
	const FAcStudioView ItemView = AcStudioItemView(Bounds, Options, Hold);
	FVector Length{FVector::ZeroVector};
	FVector Face{FVector::ZeroVector};
	AcItemStudioMotion::FindAxes(Bounds, Length, Face);
	const FVector WorldLength = Hold.RotateVector(Length);
	const FVector WorldFace = Hold.RotateVector(Face);
	const int32 FrameCount = bMotion ? FMath::Clamp(Options.Frames, 1, GAcStudioMaxFrames) : 1;
	const FAcStudioView View = bMotion ? AcStudioMotionFrame(Bounds, Hold, WorldLength, WorldFace, Options, FrameCount)
		: AcStudioRotateView(ItemView, Hold);
	const auto PlaceAt = [&Actors, &Options, &Hold, &WorldLength, &WorldFace](double Seconds)
	{
		const AcItemStudioMotion::FMotionPose Pose = AcItemStudioMotion::Evaluate(Options, WorldLength, WorldFace, Seconds);
		for (const TPair<ESide, AStaticMeshActor*>& Actor : Actors)
		{
			Actor.Value->SetActorLocationAndRotation(GAcItemStudioOrigin + Pose.Offset, Pose.Rotation * Hold);
		}
	};
	// At the motion's start, before an effect attaches, so its first step does not sweep in from the unheld pose; the
	// warm-up holds it there.
	PlaceAt(0.0);

	TArray<FAcStudioElement> Elements;
	TMap<ESide, UPrimitiveComponent*> Effects;
	if (!Options.Element.IsEmpty())
	{
		AcWeaponElement::FBlade Blade;
		float Strength = 1.0f;
		FLinearColor Tint{FLinearColor::Transparent};
		FString Note;
		FString Error;
		if (!AcSolveStudioBlade(World, SetupId, AcItemReplacement::FindPayload(SetupId), Options.Element, Blade, Strength,
			Tint, Note, Error))
		{
			OutError = Error;
			return false;
		}
		if (Options.Strength >= 0.0)
		{
			Strength = static_cast<float>(FMath::Clamp(Options.Strength, 0.0, 1.0));
		}
		const UNiagaraSystem* System = AcWeaponElement::LoadSystem(AcStudioWeaponElement(Options.Element));
		if (Strength < 1.0f && System && !AcWeaponElement::ReadsStrength(*System))
		{
			Note = (Note.IsEmpty() ? FString() : Note + TEXT("; ")) + FString::Printf(TEXT("the %s system does not read "
				"User.Strength yet, so this draws at full strength (the game keeps such a weapon on its retail card)"),
				AcWeaponElement::GetName(AcStudioWeaponElement(Options.Element)));
		}
		if (Tint.A > 0.0f && System && !AcWeaponElement::ReadsTint(*System))
		{
			Note = (Note.IsEmpty() ? FString() : Note + TEXT("; ")) + FString::Printf(TEXT("the %s system does not read "
				"User.Tint yet, so this draws in its own colour (the game keeps such a weapon on its retail effect)"),
				AcWeaponElement::GetName(AcStudioWeaponElement(Options.Element)));
		}
		if (!Note.IsEmpty())
		{
			OutError = OutError.IsEmpty() ? Note : OutError + TEXT("; ") + Note;
		}
		for (const ESide Panel : Panels)
		{
			FAcStudioElement Element;
			if (!AcAttachStudioElement(*Actors[Panel], Options.Element, Blade, Strength, Tint, ShaderPlatform, Element,
				Error))
			{
				OutError = Error;
				return false;
			}
			Elements.Add(Element);
			Effects.Add(Panel, Element.Component);
		}
		// The steady layers (crystals, the coat, hanging drips) build while the item is still.
		AcAdvanceStudioElements(Elements, FMath::Clamp(Options.WarmUp, 0.0, 30.0), [](double) {});
	}

	// Lights sit in the camera's frame, so a preset lights the item the same way from any angle.
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	TArray<TPair<APointLight*, FVector>> Lights;
	for (const FAcStudioLight& Light : AcStudioLights(Options.Lighting))
	{
		const FVector Location = GAcItemStudioOrigin + View.Target
			+ (-View.Forward * Light.Offset.X + View.Right * Light.Offset.Y + View.Up * Light.Offset.Z) * View.Radius;
		APointLight* Actor = World.SpawnActor<APointLight>(Location, FRotator::ZeroRotator, Parameters);
		UPointLightComponent* Component = Actor ? Actor->PointLightComponent.Get() : nullptr;
		if (!Component)
		{
			continue;
		}
		Stage.Actors.Add(Actor);
		Lights.Emplace(Actor, Location);
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetUseInverseSquaredFalloff(false);
		Component->SetLightFalloffExponent(2.0f);
		Component->SetAttenuationRadius(static_cast<float>(View.Radius * 20.0));
		Component->SetIntensity(Light.Intensity * GAcItemStudioLightScale);
		Component->SetLightColor(Light.Color);
		Component->SetCastShadows(Light.bShadows);
	}

	const FTransform Camera(View.Rotation, GAcItemStudioOrigin + View.Eye);
	FAcStudioCamera StudioCamera;
	if (!AcSpawnStudioCamera(World, Camera, Options, Stage, StudioCamera))
	{
		OutError = TEXT("could not place the studio camera");
		return false;
	}
	TArray<UPrimitiveComponent*> StudioMeshes;
	for (const TPair<ESide, AStaticMeshActor*>& Actor : Actors)
	{
		StudioMeshes.Add(Actor.Value->GetStaticMeshComponent());
	}
	const auto Capture = [&](ESide Panel, FImage& OutShot)
	{
		UPrimitiveComponent* const* Effect = Effects.Find(Panel);
		return AcCaptureStudio(StudioCamera, View.Distance + View.Radius, *Actors[Panel]->GetStaticMeshComponent(),
			StudioMeshes, Options, OutShot, Effect ? *Effect : nullptr);
	};
	if (bMotion)
	{
		// The motion runs on from the warm-up, one fixed step at a time; the camera and its lights keep pace with what
		// the motion carries forward (a run). Simulated is where the effects are, a whole number of steps: each frame
		// steps from there, so they stay within half a step of the frame's time at any frame rate.
		TArray<FImage> Frames;
		double Simulated = 0.0;
		for (int32 Frame = 0; Frame < FrameCount; ++Frame)
		{
			const double At = AcItemStudio::GetFrameSeconds(Options, Frame);
			const double From = Simulated;
			Simulated += AcAdvanceStudioElements(Elements, At - From,
				[&PlaceAt, From](double Step) { PlaceAt(From + Step); });
			PlaceAt(At);
			AcFollowStudioElements(Elements);
			const FVector Follow = AcItemStudioMotion::Evaluate(Options, WorldLength, WorldFace, At).Follow;
			StudioCamera.Capture->SetWorldLocation(Camera.GetLocation() + Follow);
			for (const TPair<APointLight*, FVector>& Light : Lights)
			{
				Light.Key->SetActorLocation(Light.Value + Follow);
			}
			FImage Shot;
			if (!Capture(Panels[0], Shot))
			{
				OutError = TEXT("capture readback failed");
				return false;
			}
			Frames.Add(MoveTemp(Shot));
		}
		const int32 Columns = FMath::CeilToInt32(FMath::Sqrt(static_cast<double>(Frames.Num())));
		AcContactSheet::Tile(Frames, Columns, false, OutImage);
		if (OutFrames)
		{
			*OutFrames = MoveTemp(Frames);
		}
	}
	else
	{
		TArray<FImage> Shots;
		for (const ESide Panel : Panels)
		{
			FImage Shot;
			if (!Capture(Panel, Shot))
			{
				OutError = TEXT("capture readback failed");
				return false;
			}
			Shots.Add(MoveTemp(Shot));
		}
		AcStudioCompose(Shots, OutImage);
		AcStudioDrawMarks(OutImage, Panels, ItemView, Options.Marks);
	}
	if (OutPanels)
	{
		*OutPanels = Panels;
	}
	return true;
}

bool AcItemStudio::Pick(const FOptions& Options, const FVector2D& ImagePoint, TConstArrayView<ESide> Panels, FMark& OutMark)
{
	const uint32 SetupId = AcItemReplacement::FindItem(Options.Item);
	// The layout of the picture that was shown, not a fresh guess: a compare shows each side only when it rendered. A
	// motion's frames have no one camera to pick through.
	if (SetupId == 0 || Panels.IsEmpty() || Options.Motion != EMotion::None || ImagePoint.X < 0.0 || ImagePoint.X >= 1.0 || ImagePoint.Y < 0.0 ||
		ImagePoint.Y > 1.0)
	{
		return false;
	}
	const TMap<uint32, uint32> Textures = AcStudioTextures(SetupId, Options);
	FBox Bounds(ForceInit);
	for (const ESide Panel : Panels)
	{
		AcAddBounds(AcStudioMeshData(SetupId, Panel, 0, Textures), Bounds);
	}
	const int32 Panel = FMath::Clamp(FMath::FloorToInt32(ImagePoint.X * Panels.Num()), 0, Panels.Num() - 1);
	const FAcRuntimeStaticMeshData* Mesh = AcStudioMeshData(SetupId, Panels[Panel], Options.Lod, Textures);
	if (!Mesh || !Bounds.IsValid)
	{
		return false;
	}
	FQuat Hold{FQuat::Identity};
	const FAcStudioView View = AcStudioItemView(Bounds, Options, Hold);
	const double TanHalf = FMath::Tan(FMath::DegreesToRadians(GAcItemStudioFieldOfView * 0.5));
	const double U = (ImagePoint.X * Panels.Num() - Panel) * 2.0 - 1.0;
	const double V = 1.0 - ImagePoint.Y * 2.0;
	const FVector Ray = (View.Forward + View.Right * (U * TanHalf) + View.Up * (V * TanHalf)).GetSafeNormal();
	// The nearest triangle the ray crosses (Moller-Trumbore), whichever way it faces.
	double Nearest = TNumericLimits<double>::Max();
	for (int32 Corner = 0; Corner + 2 < Mesh->Indices.Num(); Corner += 3)
	{
		const FAcRuntimeStaticMeshVertex& A = Mesh->Vertices[Mesh->Indices[Corner]];
		const FAcRuntimeStaticMeshVertex& B = Mesh->Vertices[Mesh->Indices[Corner + 1]];
		const FAcRuntimeStaticMeshVertex& C = Mesh->Vertices[Mesh->Indices[Corner + 2]];
		const FVector EdgeB = FVector(B.Position) - FVector(A.Position);
		const FVector EdgeC = FVector(C.Position) - FVector(A.Position);
		const FVector Across = FVector::CrossProduct(Ray, EdgeC);
		const double Determinant = FVector::DotProduct(EdgeB, Across);
		if (FMath::Abs(Determinant) < 1.0e-12)
		{
			continue;
		}
		const FVector FromA = View.Eye - FVector(A.Position);
		const double WeightB = FVector::DotProduct(FromA, Across) / Determinant;
		const FVector Back = FVector::CrossProduct(FromA, EdgeB);
		const double WeightC = FVector::DotProduct(Ray, Back) / Determinant;
		const double Along = FVector::DotProduct(EdgeC, Back) / Determinant;
		if (WeightB < 0.0 || WeightC < 0.0 || WeightB + WeightC > 1.0 || Along <= 0.0 || Along >= Nearest)
		{
			continue;
		}
		Nearest = Along;
		OutMark.Side = Panels[Panel];
		OutMark.Position = View.Eye + Ray * Along;
		OutMark.Normal = FVector::CrossProduct(EdgeB, EdgeC).GetSafeNormal();
		OutMark.Triangle = Corner / 3;
		const FVector2f Uv = A.Uv * static_cast<float>(1.0 - WeightB - WeightC) + B.Uv * static_cast<float>(WeightB)
			+ C.Uv * static_cast<float>(WeightC);
		OutMark.Uv = FVector2D(Uv.X, Uv.Y);
	}
	return Nearest < TNumericLimits<double>::Max();
}

int32 AcItemStudio::FindMark(const FOptions& Options, const FVector2D& ImagePoint, TConstArrayView<ESide> Panels)
{
	const uint32 SetupId = AcItemReplacement::FindItem(Options.Item);
	if (SetupId == 0 || Panels.IsEmpty() || Options.Marks.IsEmpty() || Options.Motion != EMotion::None || ImagePoint.X < 0.0 || ImagePoint.X > 1.0 ||
		ImagePoint.Y < 0.0 || ImagePoint.Y > 1.0)
	{
		return INDEX_NONE;
	}
	const TMap<uint32, uint32> Textures = AcStudioTextures(SetupId, Options);
	FBox Bounds(ForceInit);
	for (const ESide Panel : Panels)
	{
		AcAddBounds(AcStudioMeshData(SetupId, Panel, 0, Textures), Bounds);
	}
	if (!Bounds.IsValid)
	{
		return INDEX_NONE;
	}
	FQuat Hold{FQuat::Identity};
	const FAcStudioView View = AcStudioItemView(Bounds, Options, Hold);
	// In units of one panel's height; a ring is drawn at 1/28 of it.
	const FVector2D Point(ImagePoint.X * Panels.Num(), ImagePoint.Y);
	double Best = 1.6 / 28.0;
	int32 Found = INDEX_NONE;
	for (int32 Number = 0; Number < Options.Marks.Num(); ++Number)
	{
		FVector2D Projected{FVector2D::ZeroVector};
		if (!AcStudioProject(View, Options.Marks[Number].Position, Projected))
		{
			continue;
		}
		for (int32 Panel = 0; Panel < Panels.Num(); ++Panel)
		{
			const double Distance = FVector2D::Distance(Point, FVector2D(Panel + Projected.X, Projected.Y));
			if (Distance < Best)
			{
				Best = Distance;
				Found = Number;
			}
		}
	}
	return Found;
}

static TSharedRef<FJsonValueArray> AcStudioJsonVector(const FVector& Value)
{
	TArray<TSharedPtr<FJsonValue>> Array;
	Array.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Value.X * 1000.0) / 1000.0));
	Array.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Value.Y * 1000.0) / 1000.0));
	Array.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Value.Z * 1000.0) / 1000.0));
	return MakeShared<FJsonValueArray>(Array);
}

FString AcItemStudio::SaveMarks(const FOptions& Options, const FString& PngPath)
{
	const uint32 SetupId = AcItemReplacement::FindItem(Options.Item);
	const TMap<uint32, uint32> Textures = AcStudioTextures(SetupId, Options);
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("item"), Options.Item);
	Root->SetStringField(TEXT("setup_id"), FString::Printf(TEXT("0x%08X"), SetupId));
	Root->SetStringField(TEXT("shot"), PngPath);
	for (const ESide Side : {ESide::Remastered, ESide::Candidate})
	{
		const FString Directory = AcStudioDirectory(SetupId, Side, Textures);
		if (!Directory.IsEmpty())
		{
			Root->SetStringField(Side == ESide::Candidate ? TEXT("candidate_mesh") : TEXT("payload_mesh"),
				FPaths::Combine(Directory, TEXT("mesh.json")));
		}
	}
	Root->SetNumberField(TEXT("lod"), Options.Lod);
	Root->SetStringField(TEXT("frame"), TEXT("the Setup frame in centimetres: a Remastered mark's position and triangle "
		"index refer to the payload's mesh.json, the lods entry numbered lod when it has two (triangle = indices / 3), a "
		"candidate mark's to the candidate's mesh.json likewise; a Classic mark's to the Classic Setup mesh"));
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (int32 Number = 0; Number < Options.Marks.Num(); ++Number)
	{
		const FMark& Mark = Options.Marks[Number];
		TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("mark"), Number + 1);
		Row->SetStringField(TEXT("side"), Mark.Side == ESide::Classic ? TEXT("classic")
			: Mark.Side == ESide::Candidate ? TEXT("candidate") : TEXT("remastered"));
		Row->SetNumberField(TEXT("triangle"), Mark.Triangle);
		Row->SetField(TEXT("position"), AcStudioJsonVector(Mark.Position));
		Row->SetField(TEXT("normal"), AcStudioJsonVector(Mark.Normal));
		TArray<TSharedPtr<FJsonValue>> Uv;
		Uv.Add(MakeShared<FJsonValueNumber>(Mark.Uv.X));
		Uv.Add(MakeShared<FJsonValueNumber>(Mark.Uv.Y));
		Row->SetArrayField(TEXT("uv"), Uv);
		const FAcRuntimeStaticMeshData* Mesh = AcStudioMeshData(SetupId, Mark.Side, Options.Lod, Textures);
		if (Mesh && Mark.Triangle >= 0 && Mark.Triangle * 3 + 2 < Mesh->Indices.Num())
		{
			TArray<TSharedPtr<FJsonValue>> Corners;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				Corners.Add(AcStudioJsonVector(FVector(Mesh->Vertices[Mesh->Indices[Mark.Triangle * 3 + Corner]].Position)));
			}
			Row->SetArrayField(TEXT("corners"), Corners);
		}
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Root->SetArrayField(TEXT("marks"), Rows);
	FString Text;
	FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
	const FString Path = FPaths::ChangeExtension(PngPath, TEXT("")) + TEXT(".marks.json");
	return FFileHelper::SaveStringToFile(Text, *Path) ? Path : FString();
}

FString AcItemStudio::Save(const FImage& Image, const FString& Stem)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ScreenShotDir(), TEXT("ItemStudio")));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Path = FPaths::Combine(Directory, AcScreenshot::SanitizeFileStem(Stem) + TEXT(".png"));
	return FImageUtils::SaveImageByExtension(*Path, Image) ? Path : FString();
}

FString AcItemStudio::DefaultStem(const FOptions& Options)
{
	static const TCHAR* const Lightings[] = {TEXT("studio"), TEXT("overcast"), TEXT("sunset"), TEXT("torch"), TEXT("stripes")};
	static const TCHAR* const Views[] = {TEXT("lit"), TEXT("basecolor"), TEXT("normal"), TEXT("regions")};
	static const TCHAR* const Sides[] = {TEXT("remastered"), TEXT("classic"), TEXT("compare"), TEXT("candidate")};
	FString Stem = FString::Printf(TEXT("%s_%s_%s_%s_%d_%d"), *Options.Item, Sides[static_cast<int32>(Options.Side)],
		Lightings[static_cast<int32>(Options.Lighting)], Views[static_cast<int32>(Options.View)],
		FMath::RoundToInt32(Options.Yaw), FMath::RoundToInt32(Options.Pitch));
	if (Options.Zoom != 1.0)
	{
		Stem += FString::Printf(TEXT("_z%g"), Options.Zoom);
	}
	if (Options.Focus >= 0.0)
	{
		Stem += FString::Printf(TEXT("_f%g"), Options.Focus);
	}
	if (Options.Lod != 0)
	{
		Stem += FString::Printf(TEXT("_lod%d"), Options.Lod);
	}
	if (Options.Palette != INDEX_NONE)
	{
		Stem += FString::Printf(TEXT("_p%d"), Options.Palette);
		if (Options.Shade >= 0.0)
		{
			// Full precision: two shades either side of a band boundary are different palettes.
			Stem += FString::Printf(TEXT("_s%.17g"), Options.Shade);
		}
	}
	if (Options.Wcid > 0 && AcStudioDrawsWeenie(Options))
	{
		Stem += FString::Printf(TEXT("_w%d"), Options.Wcid);
	}
	static const TCHAR* const Motions[] = {TEXT(""), TEXT("swing"), TEXT("run"), TEXT("idle")};
	if (!Options.Element.IsEmpty())
	{
		Stem += FString::Printf(TEXT("_%s"), *Options.Element);
		if (Options.Strength >= 0.0)
		{
			Stem += FString::Printf(TEXT("_s%d"), FMath::RoundToInt32(FMath::Clamp(Options.Strength, 0.0, 1.0) * 100.0));
		}
	}
	if (AcItemStudioMotion::IsHeld(Options))
	{
		Stem += FString::Printf(TEXT("_held%d"), FMath::RoundToInt32(Options.PosePitch));
		if (Options.PoseRoll != 0.0)
		{
			Stem += FString::Printf(TEXT("_r%d"), FMath::RoundToInt32(Options.PoseRoll));
		}
	}
	if (Options.Motion != EMotion::None)
	{
		Stem += FString::Printf(TEXT("_%s_n%d_fps%g"), Motions[static_cast<int32>(Options.Motion)], Options.Frames,
			Options.FramesPerSecond);
		if (Options.Seek > 0.0)
		{
			Stem += FString::Printf(TEXT("_t%g"), Options.Seek);
		}
	}
	return Stem;
}

TArray<FString> AcItemStudio::ListItemNames(const FString& Batch)
{
	TArray<FString> Names;
	for (const AcItemReplacement::FRegisteredItem& Item : AcItemReplacement::ListItems())
	{
		if (Batch.IsEmpty() || (Batch == CandidatesBatch ? Item.bHasCandidate : Item.Batch == Batch))
		{
			Names.Add(Item.Slug);
		}
	}
	return Names;
}

TArray<FString> AcItemStudio::ListBatches()
{
	TArray<FString> Batches;
	bool bAnyCandidate = false;
	for (const AcItemReplacement::FRegisteredItem& Item : AcItemReplacement::ListItems())
	{
		if (!Item.Batch.IsEmpty())
		{
			Batches.AddUnique(Item.Batch);
		}
		bAnyCandidate |= Item.bHasCandidate;
	}
	Batches.Sort();
	if (bAnyCandidate)
	{
		Batches.Add(CandidatesBatch);
	}
	return Batches;
}

FString AcItemStudio::DescribeItems()
{
	FString Text;
	for (const AcItemReplacement::FRegisteredItem& Item : AcItemReplacement::ListItems())
	{
		Text += FString::Printf(TEXT("%s 0x%08X%s\n"), *Item.Slug, Item.SetupId,
			Item.bHasCandidate ? TEXT(" (candidate)") : TEXT(""));
	}
	return Text;
}

static FAutoConsoleCommandWithWorldAndArgs ItemStudioCommand(
	TEXT("ac.ItemStudio"),
	TEXT("A registered item alone under studio lights, written under Saved/Screenshots/ItemStudio. "
		"Args: <slug|0xSetup|list> [studio|overcast|sunset|torch|stripes] [lit|basecolor|normal|regions] "
		"[compare|remastered|classic|candidate] [yaw=N] [pitch=N] [zoom=N] [focus=0..1] [exposure=EV] [lod=0|1] "
		"[palette=N [shade=0..1]] [wcid=N (alone: its texture changes)] [element=fire|frost|acid|lightning|nether|blood|piercing|slashing|blunt|quiddity|noble|paradox|stormwood|hollow|soulbound|mouryou|singularity [strength=0..1]] "
		"[pose=item|level|raised|down] "
		"[pose_pitch=N] [pose_roll=N] [warmup=s] [motion=swing|run|idle [frames=N] [fps=N] [seek=s] [arc=deg] "
		"[speed=N]]. Run again if the Classic mesh was loading or the palette composing."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World || Args.IsEmpty())
		{
			return;
		}
		if (Args[0] == TEXT("list"))
		{
			UE_LOG(LogAcBridge, Display, TEXT("ac.ItemStudio items:\n%s"), *AcItemStudio::DescribeItems());
			return;
		}
		AcItemStudio::FOptions Options;
		Options.Item = Args[0];
		for (int32 Index = 1; Index < Args.Num(); ++Index)
		{
			const FString& Arg = Args[Index];
			FString Key, Value;
			if (!Arg.Split(TEXT("="), &Key, &Value))
			{
				if (!AcItemStudio::ParseLighting(Arg, Options.Lighting) && !AcItemStudio::ParseView(Arg, Options.View))
				{
					AcItemStudio::ParseSide(Arg, Options.Side);
				}
			}
			else if (Key == TEXT("element") || Key == TEXT("motion") || Key == TEXT("pose"))
			{
				const bool bParsed = Key == TEXT("element") ? AcItemStudio::ParseElement(Value, Options.Element)
					: Key == TEXT("motion") ? AcItemStudio::ParseMotion(Value, Options.Motion)
					: AcItemStudio::ParsePose(Value, Options);
				if (!bParsed)
				{
					UE_LOG(LogAcBridge, Warning, TEXT("ac.ItemStudio: unknown %s '%s'"), *Key, *Value);
					return;
				}
			}
			else if (Key == TEXT("lod") || Key == TEXT("palette") || Key == TEXT("wcid") || Key == TEXT("frames"))
			{
				int32& Field = Key == TEXT("lod") ? Options.Lod : Key == TEXT("palette") ? Options.Palette
					: Key == TEXT("wcid") ? Options.Wcid : Options.Frames;
				Field = FCString::Atoi(*Value);
			}
			else
			{
				if (Key == TEXT("pose_pitch") || Key == TEXT("pose_roll"))
				{
					Options.Pose = AcItemStudio::EPose::World;
				}
				double& Field = Key == TEXT("yaw") ? Options.Yaw : Key == TEXT("pitch") ? Options.Pitch
					: Key == TEXT("zoom") ? Options.Zoom : Key == TEXT("exposure") ? Options.Exposure
					: Key == TEXT("shade") ? Options.Shade : Key == TEXT("pose_pitch") ? Options.PosePitch
					: Key == TEXT("pose_roll") ? Options.PoseRoll : Key == TEXT("warmup") ? Options.WarmUp
					: Key == TEXT("fps") ? Options.FramesPerSecond : Key == TEXT("seek") ? Options.Seek
					: Key == TEXT("arc") ? Options.Arc : Key == TEXT("speed") ? Options.Speed
					: Key == TEXT("strength") ? Options.Strength : Options.Focus;
				Field = FCString::Atod(*Value);
			}
		}
		FImage Image;
		FString Error;
		bool bPending = false;
		if (!AcItemStudio::Render(*World, Options, Image, Error, bPending))
		{
			UE_LOG(LogAcBridge, Warning, TEXT("ac.ItemStudio: %s%s"), *Error, bPending ? TEXT("; run it again") : TEXT(""));
			return;
		}
		UE_LOG(LogAcBridge, Display, TEXT("ac.ItemStudio: %s%s%s"), *AcItemStudio::Save(Image, AcItemStudio::DefaultStem(Options)),
			Error.IsEmpty() ? TEXT("") : TEXT(" -- "), *Error);
	}));
