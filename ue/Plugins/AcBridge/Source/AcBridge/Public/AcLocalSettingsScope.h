#pragma once

#include "CoreMinimal.h"

struct ACBRIDGE_API FAcLocalAccountScope
{
	FString Token;
	FString Section;
	FString Diagnostic;
	bool bLocalDefault = false;
	bool bWritable = false;
};

struct ACBRIDGE_API FAcLocalInventoryScope
{
	FString Token;
	FString Diagnostic;
	bool bWritable = false;
};

namespace AcLocalSettingsScope
{
	ACBRIDGE_API bool IsValidV1Token(const FString& Token);
	ACBRIDGE_API bool IsValidInventoryToken(const FString& Token);
	ACBRIDGE_API FString DeriveInventoryCharacterScope(
		const FString& AccountToken, uint32 PlayerGuid);
	ACBRIDGE_API FAcLocalAccountScope ResolveAccountScope();
	/**
	 * ADR 0054: the lobby's login set this process's account scope (MATTEKAR_ACCOUNT_SCOPE, which a launcher
	 * start inherits instead). Every later ResolveAccountScope reads it; OnAccountScopeChanged then lets a
	 * store that resolved the scope once at startup (the input bindings, the map's markers) load it again.
	 */
	ACBRIDGE_API void SetAccountScope(const FString& Token);
	ACBRIDGE_API FSimpleMulticastDelegate& OnAccountScopeChanged();
	/** Resolve the character scope for the exact client publishing shared memory.
	 *  The live-client lease carries only opaque hashes; identity fields and secrets
	 *  never enter the editor. */
	ACBRIDGE_API FAcLocalInventoryScope ResolveInventoryScope(
		uint32 ExpectedWriterPid, uint32 PlayerGuid);
	/** The live-client lease ResolveInventoryScope reads: beside AC_ACCOUNTS_FILE (else ~/.mattekar), one per
	 *  bridge instance as stack/credential_store.py names it (#4718). Empty when no home directory resolves. */
	ACBRIDGE_API FString ActiveClientLeasePath();
	FString AccountsIndexPath();
}
