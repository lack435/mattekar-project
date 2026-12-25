#pragma once

class UStaticMesh;

namespace AcEqualMeshVertices
{
	/**
	 * Merge the vertices of a built mesh that hold the same bytes (#9584). The builder compares normals and tangents as
	 * floats before the vertex buffer packs them to a byte an axis, so corners a recipe left a rounding error apart become
	 * separate vertices that are drawn alike: the Tomb of the Dead paving held twice the vertices it draws.
	 *
	 * Every level becomes a source model holding exactly the triangles it draws today, bytes included. A reduced level must
	 * be kept that way too, since reducing the merged level again would cut it differently.
	 * Does nothing, and returns false, unless that saves vertices worth a new save.
	 */
	bool Merge(UStaticMesh& Mesh);
}
