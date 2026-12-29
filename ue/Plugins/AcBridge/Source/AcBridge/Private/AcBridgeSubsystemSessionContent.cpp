#include "AcBridgeSubsystem.h"

#include "AcAssetLibrary.h"
#include "AcAudioDomain.h"
#include "AcBoundMeshCorpus.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCharacterSceneDomain.h"
#include "AcCore/AcDatOverlay.h"
#include "AcPreWorldArt.h"
#include "AcPreparedOverlay.h"
#include "AcWorldStreamer.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MattekarContentBootstrap.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarMapSubsystem.h"
#include "MattekarRenditionSubsystem.h"

bool UAcBridgeSubsystem::SelectSessionContent(const FString& DatDirectory, bool bUseNativeOverlay, FString& OutError)
{
	const std::filesystem::path Overlay = bUseNativeOverlay ? AcCore::GetActiveDatOverlayDirectory() :
		std::filesystem::path();
#if PLATFORM_WINDOWS
	const FString OverlayDirectory(Overlay.c_str());
#else
	const FString OverlayDirectory(UTF8_TO_TCHAR(Overlay.c_str()));
#endif
	bool bChanged = false;
	const auto IsEarlierSlotUsable = [&DatDirectory](const FString& SlotRoot)
	{
		// Its land and models are checked one by one as they are drawn.
		FAcPreparedOverlay Prepared;
		return Prepared.Load(SlotRoot) && Prepared.IsUsableWithLaterRecords(DatDirectory);
	};
	if (!FMattekarContentBootstrap::SelectSessionSource(DatDirectory, OverlayDirectory, IsEarlierSlotUsable, bChanged, OutError))
	{
		return false;
	}
	if (UAcWorldStreamer* WorldStreaming = GetDomain<UAcWorldStreamer>())
	{
		WorldStreaming->LoadPreparedOverlay(FMattekarContentBootstrap::GetSnapshot().LocalRoot, DatDirectory);
	}
	if (!bChanged)
	{
		return true;
	}

	// Refresh the DAT-backed readers before notifying rendition participants of the new catalog.
	AcBoundMeshCorpus::Reload();
	UAcAssetLibrary* Assets = GetDomain<UAcAssetLibrary>();
	UAcCharacterPresentationDomain* Characters = GetDomain<UAcCharacterPresentationDomain>();
	UAcAudioDomain* Audio = GetDomain<UAcAudioDomain>();
	if (Audio)
	{
		Audio->Deinitialize();
	}
	if (Characters)
	{
		Characters->Deinitialize();
	}
	if (Assets)
	{
		Assets->Deinitialize();
		Assets->Initialize(*this);
	}
	if (Characters)
	{
		Characters->Initialize(*this);
	}
	if (UAcCharacterSceneDomain* Scene = GetDomain<UAcCharacterSceneDomain>())
	{
		// The place behind the server list was built from the other data: it goes, and starts again from this one (#9989).
		Scene->Hide();
	}
	if (UAcWorldStreamer* WorldStreaming = GetDomain<UAcWorldStreamer>())
	{
		WorldStreaming->ReloadLocalWorldData();
	}
	if (Audio)
	{
		Audio->Initialize(*this);
	}
	if (UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr)
	{
		if (UMattekarMapSubsystem* Map = GameInstance->GetSubsystem<UMattekarMapSubsystem>())
		{
			Map->RefreshWorldSource();
		}
		if (UAcPreWorldArtSubsystem* Art = GameInstance->GetSubsystem<UAcPreWorldArtSubsystem>())
		{
			Art->ReloadLocalArt();
		}
		if (UMattekarCursorSubsystem* Cursor = GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Cursor->ReloadLocalArt();
		}
		if (UMattekarRenditionSubsystem* Rendition = GameInstance->GetSubsystem<UMattekarRenditionSubsystem>())
		{
			Rendition->RefreshInstalledLocalSource();
		}
	}
	return true;
}
