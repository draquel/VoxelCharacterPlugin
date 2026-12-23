// Copyright Daniel Raquel. All Rights Reserved.

#include "Movement/VCTerrainQueryHelper.h"
#include "Movement/VCMovementComponent.h"
#include "VoxelChunkManager.h"
#include "VoxelWaterLevels.h"
#include "VoxelWorldConfiguration.h"
#include "VoxelCoordinates.h"
#include "VoxelData.h"
#include "VoxelMaterialRegistry.h"
#include "IVoxelWorldMode.h"
#include "VoxelCharacterPlugin.h"
#include "VoxelScatterRenderer.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Pawn.h"

// ---------------------------------------------------------------------------
// Query Terrain Context
// ---------------------------------------------------------------------------

FVCTerrainContext FVCTerrainQueryHelper::QueryTerrainContext(const UWorld* World, const FVector& Location, const FVector& Up)
{
	FVCTerrainContext Context;

	UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(World);
	if (!ChunkMgr)
	{
		return Context;
	}

	const UVoxelWorldConfiguration* Config = ChunkMgr->GetConfiguration();
	if (!Config)
	{
		return Context;
	}

	// Get voxel data at feet position (sample slightly below, along local down, to catch surface). The voxel as it is, edits
	// included: a placed block's material, a dug floor (G86).
	const FVector SamplePos = Location - Up * 10.f;
	const FVoxelData VoxelAtFeet = ChunkMgr->GetVoxelAt(SamplePos);

	// Material and surface type
	Context.VoxelMaterialID = VoxelAtFeet.MaterialID;
	// The material's surface class in the world's table: its atlas's, so a material the atlas adds (a road) has its own (G247)
	Context.SurfaceType = UVCMovementComponent::MaterialIDToSurfaceType(VoxelAtFeet.MaterialID, ChunkMgr->GetMaterialTable());
	Context.FrictionMultiplier = UVCMovementComponent::GetSurfaceFriction(Context.SurfaceType);

	// Surface hardness based on material
	switch (Context.SurfaceType)
	{
	case EVCSurfaceType::Stone:
	case EVCSurfaceType::Metal:
		Context.SurfaceHardness = 1.0f;
		break;
	case EVCSurfaceType::Dirt:
	case EVCSurfaceType::Grass:
		Context.SurfaceHardness = 0.5f;
		break;
	case EVCSurfaceType::Sand:
	case EVCSurfaceType::Snow:
		Context.SurfaceHardness = 0.3f;
		break;
	case EVCSurfaceType::Mud:
		Context.SurfaceHardness = 0.2f;
		break;
	default:
		Context.SurfaceHardness = 1.0f;
		break;
	}

	// Water state: the voxel water flag at the position and its depth under the water's surface (IsPositionUnderwater;
	// SP-E1: the sea's plane generation floods, G19, or its sphere on a planet).
	float WaterDepth = 0.f;
	if (IsPositionUnderwater(World, Location, WaterDepth))
	{
		Context.bIsUnderwater = true;
		Context.WaterDepth = WaterDepth;
	}

	// Chunk coordinate
	const FVector RelativePos = Location - Config->WorldOrigin;
	Context.CurrentChunkCoord = FVoxelCoordinates::WorldToChunk(
		RelativePos, Config->ChunkSize, Config->VoxelSize);

	return Context;
}

// ---------------------------------------------------------------------------
// Water Check
// ---------------------------------------------------------------------------

bool FVCTerrainQueryHelper::IsPositionUnderwater(const UWorld* World, const FVector& Location, float& OutWaterDepth)
{
	OutWaterDepth = 0.f;

	UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(World);
	if (!ChunkMgr)
	{
		return false;
	}

	// No sea, no lake and no river reach: nothing to be under.
	if (!ChunkMgr->GetConfiguration() || !(ChunkMgr->GetWaterLevels().HasWater() || ChunkMgr->HasWaterBodies()))
	{
		return false;
	}

	// The voxel with its edits (G86): a flood an edit caused (a dig under the sea) sets its flags in the edit layer (G58, G59),
	// so the generated voxel there still reads dry rock.
	const FVoxelData VoxelAtLocation = ChunkMgr->GetVoxelAt(Location);
	if (VoxelAtLocation.HasWaterFlag())
	{
		// The body over the position and the depth under it: the sea, a lake or a river reach (the chunk manager's point
		// gather). A steep stretch of a reach (a brook down a ravine's wall, FVoxelWaterSample::bSteep, D238) is no water
		// to swim in: the swimmer leaves it as it would dry ground.
		FVoxelWaterSample Over;
		ChunkMgr->SampleWater(Location, Over);
		if (Over.bSteep)
		{
			return false;
		}
		OutWaterDepth = FMath::Max(0.0, Over.Depth);
		return true;
	}

	return false;
}

bool FVCTerrainQueryHelper::SampleWaterSurface(const UWorld* World, const FVector& Location, float ReachAbove, FVCWaterSurfaceSample& OutSample)
{
	OutSample = FVCWaterSurfaceSample();

	// The water over the position: the world's sample there (the body's surface, the depth under it, its up), the sea, a
	// lake or a river reach (UVoxelChunkManager::SampleWater).
	UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(World);
	FVoxelWaterSample Over;
	if (!ChunkMgr || !ChunkMgr->GetConfiguration() || !ChunkMgr->SampleWater(Location, Over))
	{
		return false;
	}

	OutSample.Depth = Over.Depth;
	OutSample.Up = Over.SurfaceNormal;
	if (Over.bSteep)
	{
		// A steep stretch of a reach (a brook down a ravine's wall, D238) lifts nothing and is no surface to stand a view
		// or an effect at: not water.
		return true;
	}
	if (OutSample.Depth > 0.0)
	{
		// Under the water's level: water where the voxel says so (not in rock, not in a dry cave).
		OutSample.bWater = ChunkMgr->GetVoxelAt(Location).HasWaterFlag();
	}
	else if (OutSample.Depth > -static_cast<double>(ReachAbove))
	{
		// A little above it: over water when the voxel just under the surface below is water.
		OutSample.bWater = ChunkMgr->GetVoxelAt(Location + OutSample.Up * (OutSample.Depth - 1.0)).HasWaterFlag();
	}
	return true;
}

// ---------------------------------------------------------------------------
// Terrain Wait Chunks
// ---------------------------------------------------------------------------

TArray<FIntVector> FVCTerrainQueryHelper::GetTerrainWaitChunks(const UVoxelChunkManager& ChunkMgr, const FVector& Location, int32 ChunkRadius)
{
	TArray<FIntVector> Chunks;
	const UVoxelWorldConfiguration* Config = ChunkMgr.GetConfiguration();
	if (!Config)
	{
		return Chunks;
	}
	// One loop for every up (code review CR2, VCP-18): on a heightmap world up is +Z and the frame is the world's X and Y.
	const FVector Up = ChunkMgr.GetUpVectorAt(Location);
	const FVector T2 = FVector::CrossProduct(Up, FMath::Abs(Up.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector).GetSafeNormal();
	const FVector T1 = FVector::CrossProduct(T2, Up);
	const float ChunkWorldSize = Config->GetChunkWorldSize();
	for (int32 DX = -ChunkRadius; DX <= ChunkRadius; ++DX)
	{
		for (int32 DY = -ChunkRadius; DY <= ChunkRadius; ++DY)
		{
			Chunks.AddUnique(ChunkMgr.WorldToChunkCoord(Location + (T1 * DX + T2 * DY) * ChunkWorldSize));
		}
	}
	// The chunk under the feet along local down: the ground of a pawn in the lower half of its chunk may lie in the layer
	// below (G84: a heightmap pawn waited for its own layer only and could be released before that chunk had collision).
	Chunks.AddUnique(ChunkMgr.WorldToChunkCoord(Location - Up * (0.5f * ChunkWorldSize)));
	return Chunks;
}

// ---------------------------------------------------------------------------
// Find Spawnable Position
// ---------------------------------------------------------------------------

namespace
{
	/**
	 * The near spawn search's rings (code review CR2, VCP-17): rings 1 to MaxRings outward from the start, eight bearings a
	 * ring, the first dry sample wins. TryAt(Ring, Bearing, OutSurface) samples the surface there and says whether it is dry
	 * land. Each kind of world keeps its sample geometry: the heightmap search's rings are squares a chunk apart in X and Y
	 * (the eight compass directions, a diagonal a chunk along each axis), the planet's circles of arc on the datum sphere.
	 */
	template <typename TTryFn>
	bool FirstDryInRings(int32 MaxRings, const TTryFn& TryAt, FVector& OutPosition, int32& OutRing)
	{
		for (int32 Ring = 1; Ring <= MaxRings; ++Ring)
		{
			for (int32 Bearing = 0; Bearing < 8; ++Bearing)
			{
				FVector Surface;
				if (TryAt(Ring, Bearing, Surface))
				{
					OutPosition = Surface;
					OutRing = Ring;
					return true;
				}
			}
		}
		return false;
	}
}

bool FVCTerrainQueryHelper::FindSpawnablePosition(
	const UWorld* World,
	const FVector& NearPosition,
	FVector& OutPosition,
	float MaxSearchRadius,
	bool bSearchWholeWorld)
{
	UVoxelChunkManager* ChunkMgr = UVoxelChunkManager::Find(World);
	if (!ChunkMgr)
	{
		return false;
	}

	const UVoxelWorldConfiguration* Config = ChunkMgr->GetConfiguration();
	if (!Config)
	{
		return false;
	}

	// The search's elapsed time, in microseconds, ends each result line below (the relief readers' cost is checked against it)
	const double StartSeconds = FPlatformTime::Seconds();
	auto ElapsedUs = [StartSeconds]() { return (FPlatformTime::Seconds() - StartSeconds) * 1.0e6; };

	const float ChunkWorldSize = Config->ChunkSize * Config->VoxelSize;
	// Terrain heights are world Z, so the water surface is too: the sea at its level, where generation floods, wherever
	// WorldOrigin is (G19; the nav, swim and NPC code read the same water levels); its sphere on a planet, SP-E1. With a
	// lake or a river reach in the world, the levels gathered over the search (the bodies at hand: a search may cover
	// the whole world, and the world's start has the bodies around it worked out), so a spawn point is dry of those too.
	const FVoxelWaterLevels Water = ChunkMgr->HasWaterBodies()
		? ChunkMgr->GatherWaterLevels(bSearchWholeWorld ? FVoxelWaterLevels::WholeWorld()
			: FBox::BuildAABB(NearPosition, FVector(static_cast<double>(MaxSearchRadius) + ChunkWorldSize)), EVoxelConditioningGather::Ready)
		: ChunkMgr->GetWaterLevels();

	// Only points inside the world can host a spawn (world modes review WM-I3, KI8): past an island's R + falloff
	// generation writes a flat floor (dry with water off) and then nothing, so a pawn placed there waits for terrain that
	// never comes. A start outside searches from the nearest point a chunk inside the edge instead.
	const FVoxelWorldBounds Bounds = ChunkMgr->GetWorldBounds();

	// A planet: by direction from the centre (spherical SP-F4), the generated surface along it (GetGeneratedSurfacePoint:
	// noise, continentalness and the POI pads' conditioning, what generation makes; SP-B10), dry above the sea sphere.
	if (Bounds.Shape == EVoxelWorldBoundsShape::Shell)
	{
		const FVector Centre = Bounds.Center;
		FVector StartDirection = (NearPosition - Centre).GetSafeNormal();
		if (StartDirection.IsNearlyZero())
		{
			StartDirection = (ChunkMgr->GetSpawnPosition() - Centre).GetSafeNormal();
		}
		const double Radius = Config->WorldRadius;
		auto SurfaceAt = [ChunkMgr, &Centre, Radius](const FVector& Direction)
		{
			return ChunkMgr->GetGeneratedSurfacePoint(Centre + Direction * Radius);
		};
		int32 Ring = 0;
		if (FindPlanetSpawnPoint(Centre, Radius, StartDirection, ChunkWorldSize, MaxSearchRadius, SurfaceAt, Water, OutPosition, Ring))
		{
			UE_LOG(LogVoxelCharacter, Log,
				TEXT("FindSpawnablePosition: planet surface at (%.0f, %.0f, %.0f), altitude %.0f, ring %d (%.0f of arc from the start), %.0f us."),
				OutPosition.X, OutPosition.Y, OutPosition.Z, ChunkMgr->GetAltitudeAt(OutPosition), Ring, Ring * ChunkWorldSize, ElapsedUs());
			return true;
		}
		// The rest of the planet (WM-BP11, G36): a big planet's open sea can lie hundreds of km across.
		double Arc = 0.0;
		if (bSearchWholeWorld && FindPlanetSpawnPointAtScale(Centre, Radius, StartDirection, FMath::Max(static_cast<double>(MaxSearchRadius), static_cast<double>(ChunkWorldSize)),
			SurfaceAt, Water, OutPosition, Arc))
		{
			UE_LOG(LogVoxelCharacter, Log,
				TEXT("FindSpawnablePosition: no land within %.0f of arc; the nearest land found on the planet at (%.0f, %.0f, %.0f), altitude %.0f, %.0f of arc from the start, %.0f us."),
				MaxSearchRadius, OutPosition.X, OutPosition.Y, OutPosition.Z, ChunkMgr->GetAltitudeAt(OutPosition), Arc, ElapsedUs());
			return true;
		}
		UE_LOG(LogVoxelCharacter, Warning,
			TEXT("FindSpawnablePosition: no land above the sea within %.0f of arc of direction (%.3f, %.3f, %.3f) on the planet, %.0f us."),
			MaxSearchRadius, StartDirection.X, StartDirection.Y, StartDirection.Z, ElapsedUs());
		return false;
	}

	FVector Start = NearPosition;
	if (!Bounds.ContainsXY(Start.X, Start.Y))
	{
		const FVector2D Inside = Bounds.ClampXY(Start.X, Start.Y, ChunkWorldSize);
		Start = FVector(Inside.X, Inside.Y, NearPosition.Z);
		UE_LOG(LogVoxelCharacter, Log,
			TEXT("FindSpawnablePosition: (%.0f, %.0f) is outside the world; searching from (%.0f, %.0f), inside its edge."),
			NearPosition.X, NearPosition.Y, Start.X, Start.Y);
	}

	// Helper: query terrain height and check if above water. GetGeneratedSurfacePoint is the
	// canonical analytic surface (continentalness AND terrain-conditioning zones): the raw
	// IVoxelWorldMode::GetTerrainHeightAt misses POI-pad flattening, so spawns/settles on
	// conditioner-FILLED ground landed below the real surface (inside the fill) and fell/traced
	// into whatever lay beneath.
	auto IsAboveWater = [&](float X, float Y, float& OutTerrainHeight) -> bool
	{
		if (!Bounds.ContainsXY(X, Y))
		{
			OutTerrainHeight = 0.f;
			return false;
		}
		OutTerrainHeight = ChunkMgr->GetGeneratedSurfacePoint(FVector(X, Y, 0.0)).Z;
		return Water.GetDepth(FVector(X, Y, OutTerrainHeight)) < 0.0; // above the water, or no water over it
	};

	// Try the requested position first
	float TerrainHeight = 0.f;
	if (IsAboveWater(Start.X, Start.Y, TerrainHeight))
	{
		OutPosition = FVector(Start.X, Start.Y, TerrainHeight);
		UE_LOG(LogVoxelCharacter, Log,
			TEXT("FindSpawnablePosition: Position (%.0f, %.0f) is above water at Z=%.0f, %.0f us"),
			Start.X, Start.Y, TerrainHeight, ElapsedUs());
		return true;
	}

	UE_LOG(LogVoxelCharacter, Log,
		TEXT("FindSpawnablePosition: Position (%.0f, %.0f) is underwater (terrain Z=%.0f, water=%.0f). Searching outward..."),
		Start.X, Start.Y, TerrainHeight, TerrainHeight + Water.GetDepth(FVector(Start.X, Start.Y, TerrainHeight)));

	// Rings a chunk apart in the eight compass directions (FindPlaneSpawnPoint; the planet's FindPlanetSpawnPoint walks the
	// same sequence on its sphere).
	const float Step = ChunkWorldSize;
	auto HeightAtF = [ChunkMgr](float X, float Y) { return static_cast<float>(ChunkMgr->GetGeneratedSurfacePoint(FVector(X, Y, 0.0)).Z); };
	int32 Ring = 0;
	if (FindPlaneSpawnPoint(FVector2D(Start.X, Start.Y), Step, MaxSearchRadius, Bounds, HeightAtF, Water, OutPosition, Ring))
	{
		UE_LOG(LogVoxelCharacter, Log,
			TEXT("FindSpawnablePosition: Found land at (%.0f, %.0f) Z=%.0f, ring %d (%.0f units away), %.0f us"),
			OutPosition.X, OutPosition.Y, OutPosition.Z, Ring, Ring * Step, ElapsedUs());
		return true;
	}
	// The rest of the world (world modes review WM-MP10; the plane's G36): widening rings to the island's bounds, or a few
	// hundred chunks out on a plane, so a seed whose spawn is open sea, or an island whose radius shrank, still lands.
	if (bSearchWholeWorld)
	{
		double MaxRadius = 512.0 * ChunkWorldSize;
		if (Bounds.IsBounded())
		{
			const FBox2D Box = Bounds.GetBox2D();
			const FVector2D Start2D(Start.X, Start.Y);
			MaxRadius = 0.0;
			for (const FVector2D& Corner : { Box.Min, Box.Max, FVector2D(Box.Min.X, Box.Max.Y), FVector2D(Box.Max.X, Box.Min.Y) })
			{
				MaxRadius = FMath::Max(MaxRadius, FVector2D::Distance(Start2D, Corner));
			}
		}
		auto HeightAt = [ChunkMgr](double X, double Y) { return static_cast<float>(ChunkMgr->GetGeneratedSurfacePoint(FVector(X, Y, 0.0)).Z); };
		double Distance = 0.0;
		if (FindPlaneSpawnPointAtScale(FVector2D(Start.X, Start.Y), FMath::Max(static_cast<double>(MaxSearchRadius), static_cast<double>(Step)), Step,
			MaxRadius, Bounds, HeightAt, Water, OutPosition, Distance))
		{
			UE_LOG(LogVoxelCharacter, Log,
				TEXT("FindSpawnablePosition: no land within %.0f of (%.0f, %.0f); the nearest land found at (%.0f, %.0f) Z=%.0f, %.0f away, %.0f us."),
				MaxSearchRadius, Start.X, Start.Y, OutPosition.X, OutPosition.Y, OutPosition.Z, Distance, ElapsedUs());
			return true;
		}
	}

	UE_LOG(LogVoxelCharacter, Warning,
		TEXT("FindSpawnablePosition: No land found within %.0f units of (%.0f, %.0f)%s, %.0f us"),
		MaxSearchRadius, Start.X, Start.Y, bSearchWholeWorld ? TEXT(", nor in the rest of the world searched") : TEXT(""), ElapsedUs());
	return false;
}

bool FVCTerrainQueryHelper::FindPlaneSpawnPoint(const FVector2D& Start, float Step, float MaxSearchRadius, const FVoxelWorldBounds& Bounds,
	TFunctionRef<float(float X, float Y)> SurfaceHeightAt, const FVoxelWaterLevels& Water, FVector& OutPosition, int32& OutRing)
{
	OutRing = 0;
	// The eight compass directions, a chunk per ring along each axis (square rings; the sample arithmetic in float, as the
	// search has always run it).
	static const FVector2D Directions[] =
	{
		FVector2D( 1,  0), FVector2D( 1,  1), FVector2D( 0,  1), FVector2D(-1,  1),
		FVector2D(-1,  0), FVector2D(-1, -1), FVector2D( 0, -1), FVector2D( 1, -1)
	};
	const int32 MaxRings = FMath::CeilToInt(MaxSearchRadius / Step);
	return FirstDryInRings(MaxRings, [&](int32 Ring, int32 Bearing, FVector& OutSurface)
	{
		const float Radius = Ring * Step;
		const float SampleX = Start.X + Directions[Bearing].X * Radius;
		const float SampleY = Start.Y + Directions[Bearing].Y * Radius;
		if (!Bounds.ContainsXY(SampleX, SampleY))
		{
			return false;
		}
		const float Height = SurfaceHeightAt(SampleX, SampleY);
		if (Water.GetDepth(FVector(SampleX, SampleY, Height)) >= 0.0)
		{
			return false;
		}
		OutSurface = FVector(SampleX, SampleY, Height);
		return true;
	}, OutPosition, OutRing);
}

bool FVCTerrainQueryHelper::FindPlaneSpawnPointAtScale(const FVector2D& Start, double FirstRadius, double StepSize, double MaxRadius,
	const FVoxelWorldBounds& Bounds, TFunctionRef<float(double X, double Y)> SurfaceHeightAt, const FVoxelWaterLevels& Water,
	FVector& OutPosition, double& OutDistance, int32 MaxSamples)
{
	OutDistance = 0.0;
	if (FirstRadius <= 0.0 || StepSize <= 0.0 || MaxRadius < FirstRadius)
	{
		return false;
	}
	// Rings a quarter of their radius apart, at least a step (so the search is bounded in samples, as the planet's is in
	// angle), each ring's bearings as far apart as the rings.
	constexpr double Growth = 0.25;
	int32 Samples = 0;
	double Radius = FirstRadius;
	while (Radius <= MaxRadius && Samples < MaxSamples)
	{
		const double Spacing = FMath::Max(Radius * Growth, StepSize);
		const int32 Bearings = FMath::Clamp(FMath::CeilToInt32(UE_DOUBLE_TWO_PI * Radius / Spacing), 8, 128);
		bool bAnyInside = false;
		for (int32 Bearing = 0; Bearing < Bearings && Samples < MaxSamples; ++Bearing)
		{
			const double B = Bearing * (UE_DOUBLE_TWO_PI / Bearings);
			const double X = Start.X + Radius * FMath::Cos(B);
			const double Y = Start.Y + Radius * FMath::Sin(B);
			if (!Bounds.ContainsXY(X, Y))
			{
				continue;
			}
			bAnyInside = true;
			++Samples;
			const float Height = SurfaceHeightAt(X, Y);
			if (Water.GetDepth(FVector(X, Y, Height)) < 0.0)
			{
				OutPosition = FVector(X, Y, Height);
				OutDistance = Radius;
				return true;
			}
		}
		if (!bAnyInside)
		{
			break; // the ring lies wholly outside the world: nothing farther is inside it either
		}
		Radius += Spacing;
	}
	return false;
}

bool FVCTerrainQueryHelper::FindPlanetSpawnPoint(const FVector& Centre, double Radius, const FVector& StartDirection, double StepArc,
	double MaxSearchArc, TFunctionRef<FVector(const FVector& Direction)> SurfaceAt, const FVoxelWaterLevels& Water,
	FVector& OutPosition, int32& OutRing)
{
	OutRing = 0;
	const FVector D = StartDirection.GetSafeNormal();
	if (D.IsNearlyZero() || Radius <= 0.0)
	{
		return false;
	}
	auto IsDry = [&Water](const FVector& Surface)
	{
		return Water.GetDepth(Surface) < 0.0; // above the water, or no water over it
	};
	const FVector Here = SurfaceAt(D);
	if (IsDry(Here))
	{
		OutPosition = Here;
		return true;
	}

	// A tangent frame at the start: bearings are measured from T1 toward T2.
	const FVector T1 = FVector::CrossProduct(FMath::Abs(D.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector, D).GetSafeNormal();
	const FVector T2 = FVector::CrossProduct(D, T1);
	const double Step = FMath::Max(StepArc, 1.0);
	const int32 MaxRings = FMath::Max(1, FMath::CeilToInt32(MaxSearchArc / Step));
	return FirstDryInRings(MaxRings, [&](int32 Ring, int32 Bearing, FVector& OutSurface)
	{
		const double Angle = FMath::Min(Ring * Step / Radius, UE_DOUBLE_PI);
		const double B = Bearing * (UE_DOUBLE_PI / 4.0);
		const FVector Direction = (D * FMath::Cos(Angle) + (T1 * FMath::Cos(B) + T2 * FMath::Sin(B)) * FMath::Sin(Angle)).GetSafeNormal();
		const FVector Surface = SurfaceAt(Direction);
		if (!IsDry(Surface))
		{
			return false;
		}
		OutSurface = Surface;
		return true;
	}, OutPosition, OutRing);
}

bool FVCTerrainQueryHelper::FindPlanetSpawnPointAtScale(const FVector& Centre, double Radius, const FVector& StartDirection, double FirstArc,
	TFunctionRef<FVector(const FVector& Direction)> SurfaceAt, const FVoxelWaterLevels& Water, FVector& OutPosition, double& OutArc,
	int32 MaxSamples)
{
	OutArc = 0.0;
	const FVector D = StartDirection.GetSafeNormal();
	if (D.IsNearlyZero() || Radius <= 0.0 || FirstArc <= 0.0)
	{
		return false;
	}
	auto IsDry = [&Water](const FVector& Surface)
	{
		return Water.GetDepth(Surface) < 0.0; // above the water, or no water over it
	};
	// A tangent frame at the start, as FindPlanetSpawnPoint's.
	const FVector T1 = FVector::CrossProduct(FMath::Abs(D.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector, D).GetSafeNormal();
	const FVector T2 = FVector::CrossProduct(D, T1);
	// Rings a quarter of their angle apart, at most 3.5 degrees (so land wider than about 5 degrees is never missed: 85 km
	// on a 1,000 km planet), each ring's bearings as far apart as the rings.
	constexpr double Growth = 0.25;
	const double MaxSpacing = FMath::DegreesToRadians(3.5);
	int32 Samples = 0;
	double Angle = FirstArc / Radius;
	while (Samples < MaxSamples)
	{
		const double RingAngle = FMath::Min(Angle, UE_DOUBLE_PI);
		const double Spacing = FMath::Clamp(RingAngle * Growth, 1.0e-9, MaxSpacing);
		const int32 Bearings = FMath::Clamp(FMath::CeilToInt32(UE_DOUBLE_TWO_PI * FMath::Sin(RingAngle) / Spacing), 8, 128);
		for (int32 Bearing = 0; Bearing < Bearings && Samples < MaxSamples; ++Bearing, ++Samples)
		{
			const double B = Bearing * (UE_DOUBLE_TWO_PI / Bearings);
			const FVector Direction = (D * FMath::Cos(RingAngle) + (T1 * FMath::Cos(B) + T2 * FMath::Sin(B)) * FMath::Sin(RingAngle)).GetSafeNormal();
			const FVector Surface = SurfaceAt(Direction);
			if (IsDry(Surface))
			{
				OutPosition = Surface;
				OutArc = RingAngle * Radius;
				return true;
			}
		}
		if (RingAngle >= UE_DOUBLE_PI)
		{
			break;
		}
		Angle += Spacing;
	}
	return false;
}

bool FVCTerrainQueryHelper::IsSpawnGround(const UPrimitiveComponent* Component)
{
	if (!Component || Component->IsA<USkeletalMeshComponent>())
	{
		return false;
	}
	if (Cast<APawn>(Component->GetOwner()))
	{
		return false;
	}
	// The scatter's collision: its renderer tags every component it makes (a structure's instanced floor has no tag)
	return !Component->ComponentTags.Contains(UVoxelScatterRenderer::GetScatterComponentTag());
}

bool FVCTerrainQueryHelper::TraceSpawnGround(const UWorld* World, const FVector& Start, const FVector& End, float SweepRadius, FHitResult& OutHit,
	int32 MaxSkips, const AActor* IgnoredActor, bool bTraceComplex)
{
	if (!World)
	{
		return false;
	}
	FCollisionQueryParams Params(FName(TEXT("SpawnGround")), bTraceComplex);
	if (IgnoredActor)
	{
		Params.AddIgnoredActor(IgnoredActor);
	}
	// The ground, never another pawn (G244); and not what stands on it, found below by component (G480)
	FCollisionResponseParams IgnorePawns;
	IgnorePawns.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);

	for (int32 Skipped = 0; ; ++Skipped)
	{
		FHitResult Hit;
		const bool bHit = SweepRadius > 0.f
			? World->SweepSingleByChannel(Hit, Start, End, FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(SweepRadius), Params, IgnorePawns)
			: World->LineTraceSingleByChannel(Hit, Start, End, ECC_WorldStatic, Params, IgnorePawns);
		if (!bHit)
		{
			return false;
		}
		if (IsSpawnGround(Hit.GetComponent()))
		{
			OutHit = Hit;
			return true;
		}
		UE_LOG(LogVoxelCharacter, Log, TEXT("TraceSpawnGround: skipped %s (owner %s) at Z=%.0f: not the ground (G480)"),
			Hit.GetComponent() ? *Hit.GetComponent()->GetName() : TEXT("null"),
			Hit.GetActor() ? *Hit.GetActor()->GetName() : TEXT("none"), Hit.ImpactPoint.Z);
		if (Skipped >= MaxSkips || !Hit.GetComponent())
		{
			return false;
		}
		Params.AddIgnoredComponent(Hit.GetComponent());
	}
}
