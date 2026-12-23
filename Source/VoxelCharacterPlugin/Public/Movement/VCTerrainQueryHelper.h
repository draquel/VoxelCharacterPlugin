// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/VCTypes.h"
#include "VoxelWaterLevels.h"
#include "VoxelWorldModeTypes.h"

class UVoxelChunkManager;
class UVoxelWorldConfiguration;

/** The water over a position, as a view or an effect at the surface needs it (FVCTerrainQueryHelper::SampleWaterSurface). */
struct FVCWaterSurfaceSample
{
	/** The position's voxel is water (edits included), or it lies within the reach above the surface over water */
	bool bWater = false;

	/** Depth of the position under the surface, uu: positive below, negative above (the sea's own sign) */
	double Depth = 0.0;

	/** The surface's up at the position: +Z on a plane, radial on a planet */
	FVector Up = FVector::UpVector;

	/** @return True when the position is in water and under the surface */
	bool IsSubmerged() const { return bWater && Depth > 0.0; }

	/** @return The point of the surface straight over or under a position sampled at Location */
	FVector SurfacePoint(const FVector& Location) const { return Location + Up * Depth; }
};

/**
 * Static utility class for voxel world queries used by the character system.
 *
 * Provides helpers for terrain context lookups, coordinate conversion,
 * and voxel material queries. All methods are static and thread-safe
 * for game-thread use.
 */
class VOXELCHARACTERPLUGIN_API FVCTerrainQueryHelper
{
public:
	/**
	 * Query full terrain context at a world position.
	 * Populates surface type, friction, water state, and chunk coordinate. The water depth is the water levels'
	 * (UVoxelChunkManager::GetWaterLevels): along the radius on a planet (spherical SP-E1).
	 *
	 * @param World World context
	 * @param Location World-space position to query (typically character feet)
	 * @param Up Local up at Location: the surface material is sampled a little below it along -Up (radial on a planet)
	 * @return Terrain context with all fields populated
	 */
	static FVCTerrainContext QueryTerrainContext(const UWorld* World, const FVector& Location, const FVector& Up = FVector::UpVector);

	/**
	 * Check if a world position is underwater: in a water-flagged voxel, edits included (a flooded dig is water, G86), with
	 * its depth below the water's surface over it (UVoxelChunkManager::GetWaterLevels: the sea's plane, or its sphere on
	 * a planet, SP-E1). A steep stretch of a river reach (FVoxelWaterSample::bSteep: a brook down a ravine's wall, D238)
	 * is not water here: nothing swims in it.
	 *
	 * @param World World context
	 * @param Location World-space position
	 * @param OutWaterDepth Depth below water surface (0 if above)
	 * @return True if position is in water
	 */
	static bool IsPositionUnderwater(const UWorld* World, const FVector& Location, float& OutWaterDepth);

	/**
	 * The water over a position, for a view or an effect that needs the surface itself (the water plan's W1): the sea's
	 * depth and up there, and whether water is there. Under the surface that is the position's own voxel (a dry cave under
	 * sea level is not water; a flooded dig is, G86). Up to ReachAbove over the surface it is the voxel just under the
	 * surface below the position, so a camera or a splash a little above the water still knows it is over water: the
	 * voxel that holds the water line is flagged top to bottom, and the flag alone would call a point above the line
	 * under water. A steep stretch of a river reach (FVoxelWaterSample::bSteep, D238) is not water at any depth: it
	 * lifts no item and no body.
	 *
	 * @param World World context
	 * @param Location World-space position
	 * @param ReachAbove How far above the surface the position may be and still count as at the water, uu
	 * @param OutSample Receives the depth, the up and whether water is there (bWater false: the rest is still the water surface's)
	 * @return True when a body of water covers the position's column (the water levels' sample) and there is a chunk manager
	 */
	static bool SampleWaterSurface(const UWorld* World, const FVector& Location, float ReachAbove, FVCWaterSurfaceSample& OutSample);

	/**
	 * The chunks a pawn's terrain wait needs collision in before it is placed (AVCCharacterBase::InitiateChunkBasedWait):
	 * ChunkRadius chunks either way across local up at the pawn's own chunk layer, in the tangent frame at the pawn (on a
	 * heightmap world the X/Y grid around its chunk; on a planet the surface crosses chunk layers diagonally, spherical
	 * SP-F4), and the chunk half a chunk under it along local down: a pawn in the lower half of its chunk may stand on the
	 * layer below, in every kind of world (G84).
	 *
	 * @param ChunkMgr The world's chunk manager (its configuration, frames and chunk grid)
	 * @param Location The pawn's location, on the surface
	 * @param ChunkRadius Chunks either way across local up (AVCCharacterBase::TerrainWaitChunkRadius)
	 * @return The chunk coordinates, each once
	 */
	static TArray<FIntVector> GetTerrainWaitChunks(const UVoxelChunkManager& ChunkMgr, const FVector& Location, int32 ChunkRadius);

	/**
	 * Find a valid spawn position on terrain above water level.
	 *
	 * Uses the voxel world mode's deterministic terrain height query (pure math
	 * from noise parameters) — does not require chunks to be loaded.
	 * If the given position is over water, performs a spiral search outward
	 * at chunk-sized intervals to find the nearest above-water terrain.
	 * Only points inside the world's bounds count (an island's R + falloff): a position outside
	 * searches from the nearest point a chunk inside the edge (world modes review WM-I3).
	 * On a planet the search is by direction (spherical SP-F4, FindPlanetSpawnPoint): the terrain along the direction
	 * from the centre to NearPosition, then rings of directions around it; OutPosition is then the surface point itself.
	 * With bSearchWholeWorld the search goes on past MaxSearchRadius: on a planet to its far side
	 * (FindPlanetSpawnPointAtScale, spherical Phase 6, WM-BP11, G36: a big planet's open sea can lie hundreds of km
	 * across), on a heightmap world in widening rings to the island's bounds or a few hundred chunks on a plane
	 * (FindPlaneSpawnPointAtScale, world modes review WM-MP10: a seed whose spawn is open sea, an island whose radius
	 * shrank). A spawn there would otherwise wait for land that never comes.
	 *
	 * @param World World context
	 * @param NearPosition Desired spawn position (world space)
	 * @param OutPosition Output: valid terrain position with safe Z margin
	 * @param MaxSearchRadius Maximum search radius in world units (default 50000)
	 * @param bSearchWholeWorld Search the rest of the world when there is no land within MaxSearchRadius
	 * @return True if a valid position was found
	 */
	static bool FindSpawnablePosition(
		const UWorld* World,
		const FVector& NearPosition,
		FVector& OutPosition,
		float MaxSearchRadius = 50000.f,
		bool bSearchWholeWorld = false);

	/**
	 * Whether a hit component is the ground a pawn is placed on at a spawn, not what stands on it (G480). False for a
	 * null component, a component that carries the scatter's tag (a tree, a rock, a collision or trunk capsule:
	 * UVoxelScatterRenderer::GetScatterComponentTag), a skeletal mesh component (a dead body's mesh) and any component a
	 * pawn owns. True otherwise: the terrain's collision, and a structure's floor, instanced or not (a dungeon's tiles, a
	 * POI's pad), so a player who dies on a platform comes back on it.
	 *
	 * @param Component The component a ground trace hit
	 * @return True when a pawn may stand on it at a spawn
	 */
	static bool IsSpawnGround(const UPrimitiveComponent* Component);

	/**
	 * The spawn's ground trace: from Start to End on the world-static channel with pawns ignored, a sphere sweep when
	 * SweepRadius is above zero and a line otherwise, repeated with each hit that IsSpawnGround refuses added to the
	 * ignored components (a tree stood on the way, a body lay at the spot: the first hit is not always the ground, G480).
	 * Each skipped component is logged. A miss, or MaxSkips skipped components in a row, is false: the caller's own miss
	 * path runs.
	 *
	 * @param World World context
	 * @param Start Trace start (above the spawn)
	 * @param End Trace end (below it)
	 * @param SweepRadius Radius of the sweep's sphere; zero or less for a line trace
	 * @param OutHit Receives the ground hit when the result is true
	 * @param MaxSkips Most components skipped before giving up
	 * @param IgnoredActor An actor the trace never meets (the pawn being placed), or null
	 * @param bTraceComplex Trace against the complex collision (the debug settle's)
	 * @return True when a hit on spawn ground was found
	 */
	static bool TraceSpawnGround(const UWorld* World, const FVector& Start, const FVector& End, float SweepRadius, FHitResult& OutHit,
		int32 MaxSkips = 8, const AActor* IgnoredActor = nullptr, bool bTraceComplex = false);

	/**
	 * Pure: the near spawn search on a heightmap world (the planet's FindPlanetSpawnPoint on a plane; code review CR2, VCP-17):
	 * rings Step apart around Start, eight compass directions a ring (square rings: a diagonal sample lies a ring's radius
	 * along each axis), out to MaxSearchRadius; the first sample inside Bounds whose generated surface is dry wins. The start
	 * itself is the caller's to test.
	 *
	 * @param Start The start, in world XY
	 * @param Step The ring spacing (a chunk)
	 * @param MaxSearchRadius The farthest ring (world units)
	 * @param Bounds The world's bounds (a sample outside them is skipped)
	 * @param SurfaceHeightAt The generated surface height at a world (X, Y) (UVoxelChunkManager::GetGeneratedSurfaceHeight)
	 * @param Sea The sea (disabled: everything is dry)
	 * @param OutPosition Receives the surface point found
	 * @param OutRing Receives the ring it was found on
	 * @return True if dry land was found
	 */
	static bool FindPlaneSpawnPoint(const FVector2D& Start, float Step, float MaxSearchRadius, const FVoxelWorldBounds& Bounds,
		TFunctionRef<float(float X, float Y)> SurfaceHeightAt, const FVoxelWaterLevels& Water, FVector& OutPosition, int32& OutRing);

	/**
	 * Pure: the spawn search on a heightmap world past the ring search (world modes review WM-MP10; the plane's
	 * FindPlanetSpawnPointAtScale). Rings around Start from FirstRadius outward, each a quarter of its radius past the
	 * last (at least StepSize), with as many bearings as fit at that spacing (8 to 128), out to MaxRadius or MaxSamples
	 * surface samples: the nearest land is found to within about a quarter of its distance. A sample outside Bounds is
	 * skipped, and a ring with no sample inside them ends the search (an island fully covered).
	 *
	 * @param Start The start, in world XY
	 * @param FirstRadius The first ring's radius (where the ring search's rings ended)
	 * @param StepSize The least ring spacing (a chunk)
	 * @param MaxRadius The farthest ring
	 * @param Bounds The world's bounds (an unbounded plane contains everything)
	 * @param SurfaceHeightAt The generated surface height at a world (X, Y) (UVoxelChunkManager::GetGeneratedSurfaceHeight)
	 * @param Sea The sea (disabled: everything is dry)
	 * @param OutPosition Receives the surface point found
	 * @param OutDistance Receives its distance from Start
	 * @param MaxSamples Most surface samples to take
	 * @return True if dry land was found
	 */
	static bool FindPlaneSpawnPointAtScale(const FVector2D& Start, double FirstRadius, double StepSize, double MaxRadius,
		const FVoxelWorldBounds& Bounds, TFunctionRef<float(double X, double Y)> SurfaceHeightAt, const FVoxelWaterLevels& Water,
		FVector& OutPosition, double& OutDistance, int32 MaxSamples = 4096);

	/**
	 * Pure: the spawn search on a planet (spherical SP-F4). The terrain surface along StartDirection, when it is above the
	 * sea; else rings of directions around it, StepArc of arc apart along the datum sphere, in 8 bearings each (the ring
	 * sequence FindPlaneSpawnPoint walks in X and Y), out to MaxSearchArc.
	 *
	 * @param Centre Planet centre
	 * @param Radius Datum radius (arc lengths are measured on it)
	 * @param StartDirection Unit direction from the centre to start from
	 * @param StepArc Ring spacing (world units of arc)
	 * @param MaxSearchArc Farthest ring (world units of arc)
	 * @param SurfaceAt The terrain surface point along a unit direction (UVoxelChunkManager::GetGeneratedSurfacePoint)
	 * @param Sea The sea (disabled: every direction is dry)
	 * @param OutPosition Receives the surface point found
	 * @param OutRing Receives the ring it was found on (0 = the start)
	 * @return True if dry land was found
	 */
	static bool FindPlanetSpawnPoint(const FVector& Centre, double Radius, const FVector& StartDirection, double StepArc,
		double MaxSearchArc, TFunctionRef<FVector(const FVector& Direction)> SurfaceAt, const FVoxelWaterLevels& Water,
		FVector& OutPosition, int32& OutRing);

	/**
	 * Pure: the spawn search on a planet of any size (spherical Phase 6, WM-BP11, G36). Past FirstArc rings of directions
	 * a quarter of their angle apart, at most 3.5 degrees, each ring's bearings as far apart (8 to 128), out to the
	 * antipode: the nearest land is found to within about a quarter of its distance, and land wider than about 5 degrees
	 * (85 km on a 1,000 km planet) is never missed, in at most MaxSamples surface samples (4,090 to the antipode of a
	 * 1,000 km planet). FindPlanetSpawnPoint covers the rings up to FirstArc.
	 *
	 * @param Centre Planet centre
	 * @param Radius Datum radius (arc lengths are measured on it)
	 * @param StartDirection Unit direction from the centre to start from
	 * @param FirstArc The first ring's arc (world units of arc), where FindPlanetSpawnPoint's rings ended
	 * @param SurfaceAt The terrain surface point along a unit direction
	 * @param Sea The sea (disabled: every direction is dry)
	 * @param OutPosition Receives the surface point found
	 * @param OutArc Receives its arc from the start (world units, on the datum)
	 * @param MaxSamples Most surface samples to take
	 * @return True if dry land was found
	 */
	static bool FindPlanetSpawnPointAtScale(const FVector& Centre, double Radius, const FVector& StartDirection, double FirstArc,
		TFunctionRef<FVector(const FVector& Direction)> SurfaceAt, const FVoxelWaterLevels& Water, FVector& OutPosition, double& OutArc,
		int32 MaxSamples = 4096);
};
