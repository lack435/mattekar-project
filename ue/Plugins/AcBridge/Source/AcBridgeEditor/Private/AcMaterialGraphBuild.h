#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "AcMaterialGraphBuild.generated.h"

class UMaterial;

/**
 * Lets an editor Python builder edit a material graph without recompiling it at every step.
 *
 * A notified edit to a material expression (set_editor_property's default) runs the
 * expression's own PostEditChange, then the material's: a shader compile of whatever graph
 * exists so far plus a render-state rebuild of every component in every world, a live PIE
 * scene included (#2522, #2547). The engine skips only that outer material step while the
 * material is flagged as the material editor's preview, so a builder that holds the flag keeps
 * every expression's own derived state (sampler types, collection parameter ids) and compiles
 * once when it clears the flag. ue/Tools/material_graph_edit.batch() is the Python side.
 */
UCLASS()
class UAcMaterialGraphBuild final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Sets whether expression edits on Material defer the material's recompile and returns the
	 * previous setting, so nested builders restore what they found. The caller recompiles the
	 * material once after clearing it. False with no effect for a null material.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Materials")
	static bool SetDefersGraphRecompile(UMaterial* Material, bool bDefer);
};
