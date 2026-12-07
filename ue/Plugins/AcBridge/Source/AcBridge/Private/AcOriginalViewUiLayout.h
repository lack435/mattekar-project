#pragma once

#include "AcCore/AcUiLayoutDat.h"
#include "Async/Future.h"
#include "Misc/Optional.h"
#include "Containers/UnrealString.h"

/** The player's DAT directory: the checkout's dat folder in the editor, the installed one otherwise. */
FString FindOriginalViewDatDirectory(const FString& ProjectDirectory);

/** One asynchronously loaded DAT layout, owned by its native panel domain. */
class FAcOriginalViewUiLayout final
{
public:
	explicit FAcOriginalViewUiLayout(uint32 LayoutId);
	const AcCore::FUiLayoutDat* GetLayout();

private:
	TFuture<TOptional<AcCore::FUiLayoutDat>> Pending;
	TOptional<AcCore::FUiLayoutDat> Layout;
};
