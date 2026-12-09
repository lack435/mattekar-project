#include "AcLegacyViewDomain.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcOriginalViewRetailArt.h"

TSharedRef<const IAcOriginalViewUiAppearance> AcOriginalView::FUiAppearanceCache::Resolve(const FDatSource& Source)
{
	if (DatSource.Refresh(Source, /*bReloadOnPortalRecords=*/false))
	{
		Appearance = LoadUiAppearance(Source);
	}
	return Appearance.ToSharedRef();
}

TSharedPtr<const IAcOriginalViewUiAppearance> UAcLegacyViewDomain::GetNativeUiPreviewAppearance() const
{
	if (UiPreviewAppearance)
	{
		return UiPreviewAppearance;
	}
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	if (!Reader || !Reader->IsNative())
	{
		return IAcOriginalViewUiAppearance::GetRetail();
	}
	if (!NativeUiArt)
	{
		NativeUiArt = MakeShared<AcOriginalView::FUiAppearanceCache>();
	}
	return NativeUiArt->Resolve(AcOriginalView::FDatSource::Resolve(Reader));
}

void UAcLegacyViewDomain::SetNativeUiPreviewAppearance(TSharedPtr<const IAcOriginalViewUiAppearance> Appearance)
{
	UiPreviewAppearance = MoveTemp(Appearance);
}
