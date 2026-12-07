#include "AcOriginalViewUiAppearance.h"

#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiItemSlot.h"
#include "Styling/CoreStyle.h"

namespace
{
	class FStockOriginalViewUiAppearance final : public IAcOriginalViewUiAppearance
	{
	public:
		FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem&, EAcOriginalViewItemArtUse) const override
		{
			const bool bHighContrast = AcUiPresentation::IsHighContrast();
			const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
			FAcUiItemArt Art;
			Art.BackdropColor = FMath::Lerp(Theme.Get(TEXT("color.panelInset"), bHighContrast),
				Theme.Get(TEXT("color.textMuted"), bHighContrast), 0.3f);
			return Art;
		}

		FSlateFontInfo ResolveFont(FName, const FSlateFontInfo& StockFont) const override
		{
			FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), StockFont.Size);
			Font.OutlineSettings = StockFont.OutlineSettings;
			Font.LetterSpacing = StockFont.LetterSpacing;
			return Font;
		}
	};
}

TSharedPtr<IAcOriginalViewRetailWindow> IAcOriginalViewUiAppearance::CreateRetailWindow(uint32, uint32) const
{
	return nullptr;
}

TSharedPtr<IAcOriginalViewRetailWindow> IAcOriginalViewUiAppearance::CreateRetailWindowFrame(uint32, uint32) const
{
	return nullptr;
}

TSharedRef<const IAcOriginalViewUiAppearance> IAcOriginalViewUiAppearance::GetDefault()
{
	static const TSharedRef<const IAcOriginalViewUiAppearance> Appearance = MakeShared<FStockOriginalViewUiAppearance>();
	return Appearance;
}
