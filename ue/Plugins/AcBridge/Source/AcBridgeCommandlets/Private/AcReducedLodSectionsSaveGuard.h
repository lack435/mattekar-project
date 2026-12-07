#pragma once

/**
 * Issue #4519: an editor save of a /Game/Mattekar/Rendition static mesh whose reduced LODs drop or
 * reorder LOD0's sections (AcReducedLodSections) is refused, whichever importer or editor action
 * wrote it. UE's reducer deletes small sections at low fractions, and dozens of importers call it
 * directly; the save-time validator only reports after the bad mesh is on disk, which an importer
 * run does not surface. Refusing the save makes save_asset fail with the rule's message instead.
 * The same guard refuses a mesh that builds high-precision tangents without saying why
 * (AcAuthoredMeshTangents, #4995): the delegate is single-cast, so one guard carries both rules.
 *
 * FCoreUObjectDelegates::IsPackageOKToSaveDelegate is single-cast and the editor engine binds it,
 * so the guard chains to the binding it replaces (as Concert's lock manager does) and restores it.
 */
namespace AcReducedLodSectionsSaveGuard
{
	void Install();
	void Uninstall();
}
