#include "AcOriginalViewDatSource.h"

#include "AcBridgeReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcOriginalViewUiLayout.h"
#include "Misc/Paths.h"

AcOriginalView::FDatSource AcOriginalView::FDatSource::Resolve(const FAcBridgeReader* Reader)
{
	if (Reader && Reader->IsNative())
	{
		return Select(true, Reader->FindNativeDatDirectory(), {});
	}
	static const FString Retail = FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
	return Select(false, nullptr, Retail);
}

AcOriginalView::FDatSource AcOriginalView::FDatSource::Select(bool bNative, const FString* NativeDirectory,
	const FString& RetailDirectory)
{
	if (bNative)
	{
		return {NativeDirectory ? *NativeDirectory : FString{}, true};
	}
	return {RetailDirectory, false};
}

bool AcOriginalView::FDatSource::Open(AcCore::FDatContainer& Container, const TCHAR* Filename) const
{
	if (Directory.IsEmpty())
	{
		return false;
	}
	const std::filesystem::path Path(*(Directory / Filename));
	return bNative ? Container.Open(Path) : Container.OpenInstalled(Path);
}

bool AcOriginalView::FDatSourceTracker::Refresh(const FDatSource& Source, bool bReloadOnPortalRecords)
{
	const bool bSourceChanged = !Current.IsSet() || Current.GetValue() != Source;
	bool bInvalidate = bSourceChanged;
	if (Source.bNative)
	{
		// All overlay activations bump the portal generation. Indoor visibility tracks streamed cell IDs itself.
		constexpr AcCore::EDatOverlayFile File = AcCore::EDatOverlayFile::Portal;
		const uint64 Generation = AcCore::GetDatOverlayGeneration(File);
		if (!bSourceChanged && Generation != PortalGeneration)
		{
			const AcCore::FDatOverlayChanges Changes = AcCore::CollectDatOverlayChanges(File, PortalGeneration);
			bInvalidate = Changes.bReset || (bReloadOnPortalRecords && !Changes.Ids.empty());
			PortalGeneration = Changes.Generation;
		}
		else
		{
			PortalGeneration = Generation;
		}
	}
	if (bSourceChanged)
	{
		Current = Source;
	}
	return bInvalidate;
}
