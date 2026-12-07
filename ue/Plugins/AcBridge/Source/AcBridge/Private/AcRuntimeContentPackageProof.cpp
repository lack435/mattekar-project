#include "AcRuntimeContentPackageProof.h"
#include "AcRuntimeContentRouteProof.h"
#include "AcUiZBands.h"

#include "AcBridgeLog.h"
#include "AcRuntimeContentArchiveProof.h"
#include "AcScreenshot.h"
#include "MattekarRenditionSubsystem.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Optional.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"

#if WITH_DEV_AUTOMATION_TESTS
static FString RuntimeContentArchivePath;
static uint32 RuntimeContentSourceId = 0;
static bool bRuntimeContentStaticMesh = false;
static bool bRuntimeContentMaterialBindings = false;
static bool bRuntimeContentRigidAnimation = false;
static bool bRuntimeContentSound = false;
static uint32 RuntimeContentMotionKey = 0;
static int32 RuntimeContentWaitFrames = 0;
static FString RuntimeContentScreenshotStem;
static FString RuntimeContentScreenshotPath;
static FString RuntimeContentReferenceBgraPath;
static bool bRuntimeContentWaitingForWarmup = false;
static bool bRuntimeContentWaitingForScreenshot = false;
static bool bRenditionBaseProof = false;
static bool bRenditionBaseLoadStarted = false;
static FString RenditionBaseObjectPath;
static FString RenditionBaseProviderIdentity;
static uint64 RenditionBaseCatalogEpoch = 0;
static TUniquePtr<FStreamableManager> RenditionBaseStreamableManager;
static TSharedPtr<FStreamableHandle> RenditionBaseLoadHandle;
static TStrongObjectPtr<UTexture2D> RenditionBaseTexture;
static FSlateBrush RenditionBaseBrush;
static TSharedPtr<SWidget> RenditionBaseWidget;

static TOptional<bool> TickRuntimeContentWarmup()
{
	if (bRuntimeContentWaitingForWarmup)
	{
		if (++RuntimeContentWaitFrames < 120)
		{
			return true;
		}
		UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
			? GEngine->GameViewport->GetWorld() : nullptr;
		if (bRenditionBaseProof)
		{
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RENDITION_BASE_RENDER_STATE texture=%d widget=%d"),
				RenditionBaseTexture.IsValid() ? 1 : 0,
				RenditionBaseWidget.IsValid() ? 1 : 0);
		}
		int32 Components = 0;
		int32 Registered = 0;
		int32 Visible = 0;
		int32 SceneProxies = 0;
		FString ViewTarget = TEXT("none");
		if (World != nullptr)
		{
			if (APlayerController* Controller = World->GetFirstPlayerController())
			{
				ViewTarget = GetNameSafe(Controller->GetViewTarget());
			}
			for (TActorIterator<AActor> Iterator(World); Iterator; ++Iterator)
			{
				if (!Iterator->ActorHasTag(TEXT("AcRuntimeContentProof"))) continue;
				TInlineComponentArray<UStaticMeshComponent*> MeshComponents(*Iterator);
				Components += MeshComponents.Num();
				for (UStaticMeshComponent* Component : MeshComponents)
				{
					Registered += Component->IsRegistered() ? 1 : 0;
					Visible += Component->IsVisible() ? 1 : 0;
					SceneProxies += Component->GetSceneProxy() != nullptr ? 1 : 0;
				}
			}
		}
		UE_LOG(LogAcRuntimeContent, Display,
			TEXT("MATTEKAR_RUNTIME_CONTENT_RENDER_STATE components=%d registered=%d ")
			TEXT("visible=%d scene_proxies=%d view_target=%s"),
			Components, Registered, Visible, SceneProxies, *ViewTarget);
		const AcScreenshot::FMode* Mode = AcScreenshot::FindMode(
			bRenditionBaseProof ? TEXT("ui") : TEXT("viewport"));
		if (Mode == nullptr)
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("MATTEKAR_RUNTIME_CONTENT_SCREENSHOT FAIL reason=mode"));
			FPlatformMisc::RequestExit(false);
			return false;
		}
		RuntimeContentScreenshotPath = AcScreenshot::Request(
			*Mode, RuntimeContentScreenshotStem);
		IFileManager::Get().Delete(*RuntimeContentScreenshotPath, false, true, true);
		RuntimeContentWaitFrames = 0;
		bRuntimeContentWaitingForWarmup = false;
		bRuntimeContentWaitingForScreenshot = true;
		return true;
	}
	return {};
}

static TOptional<bool> TickRuntimeContentScreenshot()
{
	if (bRuntimeContentWaitingForScreenshot)
	{
		if (IFileManager::Get().FileSize(*RuntimeContentScreenshotPath) > 0)
		{
			if (bRenditionBaseProof)
			{
				UE_LOG(LogAcRuntimeContent, Display,
					TEXT("MATTEKAR_RENDITION_BASE_SCREENSHOT PASS path=%s"),
					*RuntimeContentScreenshotPath);
			}
			else
			{
				UE_LOG(LogAcRuntimeContent, Display,
					TEXT("MATTEKAR_RUNTIME_CONTENT_SCREENSHOT PASS path=%s"),
					*RuntimeContentScreenshotPath);
			}
			FPlatformMisc::RequestExit(false);
			return false;
		}
		if (++RuntimeContentWaitFrames < 300)
		{
			return true;
		}
		UE_LOG(LogAcRuntimeContent, Error,
			TEXT("MATTEKAR_RUNTIME_CONTENT_SCREENSHOT FAIL reason=timeout path=%s"),
			*RuntimeContentScreenshotPath);
		FPlatformMisc::RequestExit(false);
		return false;
	}
	if (GIsEditor || IsRunningCommandlet() ||
		AcRuntimeContentPackageProofPrivate::RuntimeContentHasEditorData != 0)
	{
		UE_LOG(LogAcRuntimeContent, Error,
			TEXT("MATTEKAR_RUNTIME_CONTENT_PACKAGE FAIL reason=not-packaged ")
			TEXT("is_editor=%d is_commandlet=%d has_editor_data=%d"),
			GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0,
			AcRuntimeContentPackageProofPrivate::RuntimeContentHasEditorData);
		FPlatformMisc::RequestExit(false);
		return false;
	}
	if (GEngine == nullptr || GEngine->GameViewport == nullptr ||
		GEngine->GameViewport->GetWorld() == nullptr)
	{
		if (++RuntimeContentWaitFrames < 1800)
		{
			return true;
		}
		UE_LOG(LogAcRuntimeContent, Error,
			TEXT("MATTEKAR_RUNTIME_CONTENT_PACKAGE FAIL reason=viewport-timeout"));
		FPlatformMisc::RequestExit(false);
		return false;
	}
	return {};
}

namespace AcRuntimeContentPackageProofPrivate
{
	FTSTicker::FDelegateHandle RuntimeContentProofTicker;

	bool TickRuntimeContentProof(float)
	{
		if (const TOptional<bool> RouteResult = TickRouteProofs(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickRuntimeContentWarmup(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickRuntimeContentScreenshot(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}

		if (bRenditionBaseProof)
		{
			if (!bRenditionBaseLoadStarted)
			{
				UGameInstance* GameInstance = GEngine->GameViewport->GetGameInstance();
				UMattekarRenditionSubsystem* Rendition = GameInstance
					? GameInstance->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
				if (!Rendition)
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("MATTEKAR_RENDITION_BASE_PACKAGE FAIL reason=no-subsystem"));
					FPlatformMisc::RequestExit(false);
					return false;
				}
				const FMattekarRenditionStatusSnapshot& Status =
					Rendition->GetStatusSnapshotRef();
				bool bBaseAccepted = false;
				bool bNonBaseAccepted = false;
				for (const FMattekarRenditionPackStatus& Pack : Status.Packs)
				{
					bBaseAccepted |= Pack.Role == EMattekarRenditionPackRole::Base &&
						Pack.State == EMattekarRenditionPackState::Accepted &&
						Pack.PackId == TEXT("mattekar-p2-base");
					bNonBaseAccepted |= Pack.Role != EMattekarRenditionPackRole::Base &&
						Pack.State == EMattekarRenditionPackState::Accepted;
				}
				FMattekarRenditionAssetResolution Resolution;
				const bool bResolved = Rendition->ResolvePreWorldArt(
					TEXT("99bdd901d0cee7954c0cb39d29ac8e9e13a208d682ba37db221c72bd43842c0e"),
					EMattekarRenditionChoiceV1::Classic, Resolution);
				if (!bBaseAccepted || bNonBaseAccepted || !bResolved ||
					Resolution.PackId != TEXT("mattekar-p2-base") ||
					Resolution.ObjectPath !=
						TEXT("/Game/Mattekar/Rendition/BaseProof/T_P2BaseMap.T_P2BaseMap"))
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("MATTEKAR_RENDITION_BASE_PACKAGE FAIL reason=resolution ")
						TEXT("base=%d non_base=%d resolved=%d pack=%s path=%s"),
						bBaseAccepted ? 1 : 0, bNonBaseAccepted ? 1 : 0, bResolved ? 1 : 0,
						*Resolution.PackId, *Resolution.ObjectPath);
					FPlatformMisc::RequestExit(false);
					return false;
				}
				RenditionBaseObjectPath = Resolution.ObjectPath;
				RenditionBaseProviderIdentity = Resolution.ProviderCandidateId;
				RenditionBaseCatalogEpoch = Resolution.CatalogEpoch;
				RenditionBaseStreamableManager = MakeUnique<FStreamableManager>();
				RenditionBaseLoadHandle = RenditionBaseStreamableManager->RequestAsyncLoad(
					FSoftObjectPath(RenditionBaseObjectPath));
				bRenditionBaseLoadStarted = true;
				RuntimeContentWaitFrames = 0;
				return true;
			}
			if (!RenditionBaseLoadHandle.IsValid() ||
				!RenditionBaseLoadHandle->HasLoadCompleted())
			{
				if (++RuntimeContentWaitFrames < 1800)
				{
					return true;
				}
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RENDITION_BASE_PACKAGE FAIL reason=load-timeout"));
				FPlatformMisc::RequestExit(false);
				return false;
			}
			RenditionBaseTexture.Reset(Cast<UTexture2D>(
				RenditionBaseLoadHandle->GetLoadedAsset()));
			if (!RenditionBaseTexture.IsValid())
			{
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RENDITION_BASE_PACKAGE FAIL reason=wrong-class"));
				FPlatformMisc::RequestExit(false);
				return false;
			}
			RenditionBaseBrush.SetResourceObject(RenditionBaseTexture.Get());
			RenditionBaseBrush.ImageSize = FVector2D(512.0f, 512.0f);
			RenditionBaseWidget = SNew(SBox)
				.WidthOverride(512.0f)
				.HeightOverride(512.0f)
				[
					SNew(SImage).Image(&RenditionBaseBrush)
				];
			GEngine->GameViewport->AddViewportWidgetContent(
				RenditionBaseWidget.ToSharedRef(), AcUiZBands::RenditionProof);
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RENDITION_BASE_PACKAGE PASS pack=mattekar-p2-base ")
				TEXT("provider=%s epoch=%lld object=%s"),
				*RenditionBaseProviderIdentity,
				static_cast<long long>(RenditionBaseCatalogEpoch), *RenditionBaseObjectPath);
			RuntimeContentScreenshotStem = TEXT("rendition_base_proof");
			RuntimeContentWaitFrames = 0;
			bRuntimeContentWaitingForWarmup = true;
			return true;
		}
		FString Result;
		const bool bPassed = bRuntimeContentRigidAnimation
			? RunAcRuntimeRigidAnimationProof(
				RuntimeContentArchivePath, RuntimeContentSourceId,
				RuntimeContentMotionKey, Result, GEngine->GameViewport->GetWorld())
			: bRuntimeContentMaterialBindings
			? RunAcRuntimeBoundStaticMeshProof(
				RuntimeContentArchivePath, RuntimeContentSourceId,
				Result, GEngine->GameViewport->GetWorld())
			: bRuntimeContentStaticMesh
			? RunAcRuntimeStaticMeshProof(
				RuntimeContentArchivePath, RuntimeContentSourceId, Result,
				/*CookedAssetPath=*/nullptr, GEngine->GameViewport->GetWorld())
			: bRuntimeContentSound
			? RunAcRuntimeSoundProof(
				RuntimeContentArchivePath, RuntimeContentSourceId, Result)
			: RunAcRuntimeTextureProof(
				RuntimeContentArchivePath, RuntimeContentSourceId, Result,
				GEngine->GameViewport->GetWorld(),
				RuntimeContentReferenceBgraPath.IsEmpty()
					? nullptr : &RuntimeContentReferenceBgraPath);
		UE_LOG(LogAcRuntimeContent, Display,
			TEXT("MATTEKAR_RUNTIME_CONTENT_PACKAGE %s is_editor=%d ")
			TEXT("is_commandlet=%d has_editor_data=%d"),
			*Result, GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0,
			RuntimeContentHasEditorData);
		if (!bPassed)
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("MATTEKAR_RUNTIME_CONTENT_PACKAGE FAIL reason=runtime-proof"));
		}
		else if (!RuntimeContentScreenshotStem.IsEmpty())
		{
			RuntimeContentWaitFrames = 0;
			bRuntimeContentWaitingForWarmup = true;
			return true;
		}
		FPlatformMisc::RequestExit(false);
		return false;
	}
}
#endif

void AcRuntimeContentPackageProof::StartupIfRequested()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (AcRuntimeContentPackageProofPrivate::StartRouteProofIfRequested())
	{
		return;
	}
	bRenditionBaseProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarRenditionBaseProof"));
	if (bRenditionBaseProof)
	{
		AcRuntimeContentPackageProofPrivate::RuntimeContentProofTicker =
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(
				&AcRuntimeContentPackageProofPrivate::TickRuntimeContentProof));
		return;
	}
	if (!FParse::Value(FCommandLine::Get(),
		TEXT("AcRuntimeContentArchive="), RuntimeContentArchivePath))
	{
		return;
	}
	FString SourceText;
	if (!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentSourceId="), SourceText))
	{
		UE_LOG(LogAcRuntimeContent, Error,
			TEXT("MATTEKAR_RUNTIME_CONTENT_PACKAGE FAIL reason=missing-source-id"));
		FPlatformMisc::RequestExit(false);
		return;
	}
	SourceText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	RuntimeContentSourceId = static_cast<uint32>(
		FCString::Strtoui64(*SourceText, nullptr, 16));
	bRuntimeContentStaticMesh =
		FParse::Param(FCommandLine::Get(), TEXT("AcRuntimeContentStaticMesh"));
	bRuntimeContentMaterialBindings =
		FParse::Param(FCommandLine::Get(), TEXT("AcRuntimeContentMaterialBindings"));
	bRuntimeContentRigidAnimation =
		FParse::Param(FCommandLine::Get(), TEXT("AcRuntimeContentRigidAnimation"));
	bRuntimeContentSound =
		FParse::Param(FCommandLine::Get(), TEXT("AcRuntimeContentSound"));
	FParse::Value(FCommandLine::Get(),
		TEXT("AcRuntimeContentScreenshot="), RuntimeContentScreenshotStem);
	FParse::Value(FCommandLine::Get(),
		TEXT("AcRuntimeContentReferenceBgra="), RuntimeContentReferenceBgraPath);
	if (bRuntimeContentRigidAnimation)
	{
		FString MotionText;
		if (!FParse::Value(FCommandLine::Get(),
			TEXT("AcRuntimeContentMotionKey="), MotionText))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("MATTEKAR_RUNTIME_CONTENT_PACKAGE FAIL reason=missing-motion-key"));
			FPlatformMisc::RequestExit(false);
			return;
		}
		MotionText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
		RuntimeContentMotionKey = static_cast<uint32>(
			FCString::Strtoui64(*MotionText, nullptr, 16));
	}
	AcRuntimeContentPackageProofPrivate::RuntimeContentProofTicker =
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(
			&AcRuntimeContentPackageProofPrivate::TickRuntimeContentProof));
#endif
}

void AcRuntimeContentPackageProof::Shutdown()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (AcRuntimeContentPackageProofPrivate::RuntimeContentProofTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(
			AcRuntimeContentPackageProofPrivate::RuntimeContentProofTicker);
		AcRuntimeContentPackageProofPrivate::RuntimeContentProofTicker.Reset();
	}
	if (GEngine && GEngine->GameViewport && RenditionBaseWidget.IsValid())
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(RenditionBaseWidget.ToSharedRef());
	}
	RenditionBaseWidget.Reset();
	RenditionBaseTexture.Reset();
	RenditionBaseLoadHandle.Reset();
	RenditionBaseStreamableManager.Reset();
#endif
}
