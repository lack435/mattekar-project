#pragma once

// Pre-mount identity validation for the content bootstrap, split out of
// MattekarContentBootstrap.cpp: the installed Base manifest/envelope/policies, one Local
// active or backup pointer (install record, bootstrap receipt, envelope and catalog binding)
// and its ancestry chain. Stateless -- the core TU owns the leases, mounts and snapshot and
// decides what a failure means. Namespace MattekarContentBootstrapPrivate, as the record
// toolkit, so the names cannot collide with the amalgamated parser clone.

#include "Containers/UnrealString.h"

#include "MattekarContentBootstrapTypes.h"

namespace MattekarContentBootstrapPrivate
{
	// Validate the installed Base rendition identity; OutContentId is its base_content_id.
	bool ValidateBaseIdentity(FString& OutContentId, FString& OutError);

	// Validate one Local pointer and the install set it names. With bValidatePayloads false
	// (ancestry links) only the records and receipt are checked, not the set's artifacts.
	bool ValidatePointer(const FString& LocalRoot, const FString& PointerPath,
		MattekarContentBootstrapPrivate::FActive& OutActive, MattekarContentBootstrapPrivate::FInstall& OutInstall, FString& OutSetRoot, FString& OutError,
		bool bValidatePayloads = true);

	// Walk Start's previous-pointer chain (backup, then History) and validate each link. A valid
	// History/<id>-<generation>.retired.json terminal ends the walk (the set was retired).
	bool ValidateAncestry(const FString& LocalRoot, const MattekarContentBootstrapPrivate::FActive& Start,
		bool bStartIsActive, FString& OutError);
}
