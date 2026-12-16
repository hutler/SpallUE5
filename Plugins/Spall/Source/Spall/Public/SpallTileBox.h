#pragma once

// The box an untouched tile is drawn with (tasks/optimization_plan.md O2; O2a is the spike that proves it): a static mesh
// built at run time, so an untouched tile can be drawn and collided by an instance instead of a mesh of its own.

#include "CoreMinimal.h"

class UObject;
class UStaticMesh;

namespace Spall
{
	/**
	 * A WidthCm x HeightCm box (a tile, or a whole untouched sheet), ThicknessCm deep, in panel-local axes (x = u, z = v; the front face at y = 0 facing +y, the
	 * back face at y = -ThicknessCm facing -y). Its faces carry exactly the UVs BuildTile gives a tile whose lower-left
	 * corner sits at (U0Cm, V0Cm): (u / UVScaleCm, 1 - v / UVScaleCm), reduced by whole multiples of UVPeriod, so an
	 * instance meets a mesh tile without a seam. UVPeriod 2 is right for textures that wrap and for textures that mirror
	 * (the shipped looks mirror: the O2a spike found that reducing by 1 shows a mirrored texture on every other repeat);
	 * 0 keeps the exact UVs (right for any material, but no two tile positions share a box). The tangent is +x with a positive binormal sign, as the procedural mesh's default.
	 * Material slot 0 ("Faces") the two faces, slot 1 ("Sides") the four sides, which stand in for the rims (their UVs are
	 * approximate). Simple box collision, used for complex queries too. Built with the fast path, which non-editor builds
	 * require (UStaticMesh::FBuildMeshDescriptionsParams::bFastBuild).
	 */
	SPALL_API UStaticMesh* BuildTileBox(UObject* Outer, double WidthCm, double HeightCm, double ThicknessCm, double UVScaleCm, double U0Cm, double V0Cm, double UVPeriod = 2.0);

	/** The UV a tile at Origin starts with, reduced by whole multiples of UVPeriod: (Origin / UVScaleCm) mod UVPeriod
	 *  (UVPeriod 0: not reduced). Tiles with equal phases (and thickness) share one box. */
	SPALL_API double TileUVPhase(double OriginCm, double UVScaleCm, double UVPeriod = 2.0);
}
