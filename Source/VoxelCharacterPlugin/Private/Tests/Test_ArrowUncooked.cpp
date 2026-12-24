// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Combat/VCArrowProjectile.h"
#include "Combat/VCArrowMovementComponent.h"
#include "HAL/IConsoleManager.h"
#include "Testing/VoxelTestChunkWorld.h"
#include "Testing/VoxelTestScopedCVar.h"
#include "VoxelCaveConfiguration.h"
#include "VoxelCaveEntrances.h"
#include "VoxelChunkManager.h"
#include "VoxelCollisionManager.h"
#include "VoxelRelief3D.h"
#include "VoxelSurfaceQuery.h"
#include "VoxelTerrainShapeConfiguration.h"
#include "VoxelWorldConfiguration.h"
#include "Engine/World.h"

// ---------------------------------------------------------------------------
// The arrow past the cooked collision (terrain variety T2b, D233): UVCArrowMovementComponent::StopInUncookedGround.
// - VoxelCharacter.Combat.Arrow.EntryPoint: the pure bisection (FindEntryPoint) on a sphere of ground: 4 bisections leave
//   the answer in air on the path within a sixteenth of the path of the sphere's surface; a path whose start is in ground
//   returns its start; the bisection count is honoured.
// - VoxelCharacter.Combat.Arrow.UncookedRelief: on a plane with the 3D relief (amplitude 300, wavelength 1000, 2 octaves,
//   no mask, no slope weight, no suppression under the sea; chunks of 32 voxels of 50 uu) and a collision manager with no
//   chunk loaded (so no collision is cooked anywhere), found by search over the columns of a 100 uu grid: an arrow flown one
//   tick horizontally into a knoll's face over the height stops in air at the face (within a sixteenth of the tick's path
//   of the entry, the tick's start on the path); an arrow flown down a hollow the relief carved under the height flies on;
//   with voxel.Relief.ReadersOnHeight at 1 (restored on every exit path) the same arrows act as before the relief rule:
//   the knoll's arrow is not stopped (it is over the height), the hollow's stops at the height.
// - VoxelCharacter.Combat.Arrow.ThinRoof: on the same relief world, a horizontal path of 800 uu (16 voxels) found by
//   search that enters a knoll's crest and leaves it again before its end, both ends in air: the arrow flown along it in
//   one tick stops, in air, within a voxel of the path's first entry (the path is sampled a voxel at a time, so ground
//   thinner than the tick's travel is not flown through).
// - VoxelCharacter.Combat.Arrow.UncookedPlain: on a plane with no relief the arrow that goes below the surface stops at
//   GetGeneratedSurfacePoint, bit for bit, as it did before the relief rule.
// - VoxelCharacter.Combat.Arrow.UncookedCaveEntrance: on the same plain plane with caves on (the cave configuration's
//   default layers) and cave entrances on (cells of 5,000, probability 0.25, a descent of 45 degrees, tunnels of at most
//   3,000), no relief and no collision cooked, over the sites ListCaveEntrances gives in 80 by 80 km about the origin
//   (each site's cells stored by EnsureCaveEntranceCells): an arrow flown one tick from the air over a mouth to a point
//   on the tube's axis in its first segment (under the generated height, air by IsUnderGeneratedGround) flies on; an arrow
//   flown from that point into the rock beside the tube (R + 3V from the axis) stops on its path within 2V of the field's
//   entry; on open ground more than MaxLength + 2,000 from every mouth an arrow down through the surface stops within 2V
//   of the generated height; and on the same world with the entrances off the arrow into the mouth stops at the height.
//   Vacuous under 5 sites checked for each of the mouth, the wall and the open ground.
// No test covered StopInUncookedGround before these.
// ---------------------------------------------------------------------------

#define VC_ARROWUNCOOKED_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace VCArrowUncookedTest
{
	const TCHAR* const ReadersOnHeightCVar = TEXT("voxel.Relief.ReadersOnHeight");

	/** One substep of the arrow's movement (its MaxSimulationTimeStep) */
	constexpr float ArrowStep = 1.f / 60.f;

	/** A plane with a collision manager and nothing loaded; with bRelief the 3D relief of the header's settings */
	void ConfigurePlane(VoxelTesting::FTestChunkWorld& W, bool bRelief)
	{
		W.ConfigureSmallPlane();
		W.Config->bGenerateCollision = true;
		if (bRelief)
		{
			UVoxelTerrainShapeConfiguration* Asset = NewObject<UVoxelTerrainShapeConfiguration>(W.Config);
			FVoxelRelief3DSettings& S = Asset->Settings.Relief3D;
			S.bEnabled = true;
			S.Amplitude = 300.0f;
			S.Wavelength = 1000.0f;
			S.Octaves = 2;
			S.Bias = 0.0f;
			S.bRegionMask = false;
			S.bSlopeWeight = false;
			S.bSuppressUnderSea = false;
			W.Config->TerrainShapeConfiguration = Asset;
		}
	}

	/**
	 * The plain plane (no relief) with caves on, the cave configuration's default layers, and cave entrances on or off:
	 * cells of 5,000, probability 0.25, a descent of 45 degrees, tunnels of at most 3,000 (the other settings their defaults)
	 */
	void ConfigureCaveEntrancePlane(VoxelTesting::FTestChunkWorld& W, bool bEntrances)
	{
		ConfigurePlane(W, /*bRelief=*/false);
		UVoxelCaveConfiguration* Caves = NewObject<UVoxelCaveConfiguration>(W.Config);
		Caves->bEnableCaves = true;
		Caves->BiomeOverrides.Empty();
		Caves->UnderwaterMinDepth = 0.0f;
		Caves->Entrances = FVoxelCaveEntranceSettings();
		Caves->Entrances.bEnableEntrances = bEntrances;
		Caves->Entrances.CellSize = 5000.0f;
		Caves->Entrances.Probability = 0.25f;
		Caves->Entrances.DescentAngle = 45.0f;
		Caves->Entrances.MaxLength = 3000.0f;
		W.Config->bEnableCaves = true;
		W.Config->CaveConfiguration = Caves;
	}

	/** Spawns an arrow at a point with a velocity that takes it Delta in one substep (a tick of ArrowStep) */
	AVCArrowProjectile* SpawnArrowMoving(UWorld* World, const FVector& Start, const FVector& Delta)
	{
		const FTransform Transform(Start);
		AVCArrowProjectile* Arrow = World->SpawnActorDeferred<AVCArrowProjectile>(AVCArrowProjectile::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Arrow)
		{
			return nullptr;
		}
		Arrow->FinishSpawning(Transform);
		// The flight measures the stop: the weather would push it aside
		Arrow->GetArrowMovement()->WindResponse = 0.f;
		Arrow->GetArrowMovement()->Velocity = Delta / ArrowStep;
		Arrow->GetArrowMovement()->UpdateComponentVelocity();
		return Arrow;
	}

	/** Ticks the arrow's movement once by hand; @return Whether the arrow still flies */
	bool TickOnce(AVCArrowProjectile* Arrow)
	{
		Arrow->GetArrowMovement()->TickComponent(ArrowStep, LEVELTICK_All, nullptr);
		return Arrow->GetArrowMovement()->UpdatedComponent != nullptr;
	}

	/** A path from air into ground and a path through a hollow, found by search */
	struct FRelief
	{
		FVector KnollStart = FVector::ZeroVector;
		FVector KnollEnd = FVector::ZeroVector;
		FVector HollowStart = FVector::ZeroVector;
		FVector HollowEnd = FVector::ZeroVector;
		bool bKnoll = false;
		bool bHollow = false;
		FString Where;
	};

	/**
	 * Searches the columns of a 100 uu grid over 6,000 uu for: a knoll (the top over the height by 120 uu or more) with
	 * a horizontal path of 800 uu into its face, at a height over the height there, along which the generated ground
	 * starts after one air-to-ground change and stays; and a hollow (the top under the height by 200 uu or more) with a
	 * 50 uu path down it, over the top and under the height.
	 */
	FRelief FindPaths(const UVoxelChunkManager& Manager)
	{
		FRelief Out;
		for (int32 J = -30; J <= 30 && !(Out.bKnoll && Out.bHollow); ++J)
		{
			for (int32 I = -30; I <= 30 && !(Out.bKnoll && Out.bHollow); ++I)
			{
				const double X = I * 100.0;
				const double Y = J * 100.0;
				const FVoxelReliefTop Top = Manager.GetGeneratedReliefTop(X, Y);
				if (!Out.bHollow && Top.Z <= Top.Height - 200.0f)
				{
					Out.HollowStart = FVector(X, Y, Top.Z + 150.0);
					Out.HollowEnd = FVector(X, Y, Top.Z + 100.0);
					Out.bHollow = true;
				}
				if (Out.bKnoll || Top.Z < Top.Height + 120.0f)
				{
					continue;
				}
				for (double Z = Top.Height + 60.0; Z < Top.Z - 50.0 && !Out.bKnoll; Z += 25.0)
				{
					const FVector P(X, Y, Z);
					if (!Manager.IsUnderGeneratedGround(P) || Z < Manager.GetGeneratedHeightPoint(P).Z + 50.0)
					{
						continue;
					}
					for (int32 Dir = 0; Dir < 8 && !Out.bKnoll; ++Dir)
					{
						const FVector Heading(FMath::Cos(Dir * UE_PI / 4.0), FMath::Sin(Dir * UE_PI / 4.0), 0.0);
						const FVector A = P - Heading * 800.0;
						bool bGround = false;
						int32 Changes = 0;
						for (int32 Sample = 0; Sample <= 64; ++Sample)
						{
							const bool bUnder = Manager.IsUnderGeneratedGround(FMath::Lerp(A, P, Sample / 64.0));
							Changes += (Sample > 0 && bUnder != bGround) ? 1 : 0;
							bGround = bUnder;
						}
						if (Changes == 1 && bGround && !Manager.IsUnderGeneratedGround(A))
						{
							Out.KnollStart = A;
							Out.KnollEnd = P;
							Out.bKnoll = true;
							Out.Where = FString::Printf(TEXT("knoll column (%.0f, %.0f): height %.1f, top %.1f, path from %s to %s"), X, Y, Top.Height, Top.Z, *A.ToCompactString(), *P.ToCompactString());
						}
					}
				}
			}
		}
		return Out;
	}

	/** A tick's path that starts and ends in air and crosses generated ground between, and its first entry */
	struct FThinPath
	{
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		FVector Entry = FVector::ZeroVector;
		bool bFound = false;
		FString Where;
	};

	/**
	 * Searches the columns of a 100 uu grid over 6,000 uu for a horizontal path of 800 uu centred on a point 25 to 150 uu
	 * under the column's relief top, along which (64 samples) the generated ground is entered once and left once, over a
	 * run of 100 uu or more, with both ends in air: a knoll's crest thinner than the path. The entry is found by 30
	 * bisections between the last sample in air and the first in ground.
	 */
	FThinPath FindThinPath(const UVoxelChunkManager& Manager)
	{
		FThinPath Out;
		constexpr int32 Samples = 64;
		for (int32 J = -30; J <= 30 && !Out.bFound; ++J)
		{
			for (int32 I = -30; I <= 30 && !Out.bFound; ++I)
			{
				const double X = I * 100.0;
				const double Y = J * 100.0;
				const FVoxelReliefTop Top = Manager.GetGeneratedReliefTop(X, Y);
				if (Top.Amplitude <= 0.0f)
				{
					continue;
				}
				for (double Depth = 25.0; Depth <= 150.0 && !Out.bFound; Depth += 25.0)
				{
					const FVector P(X, Y, Top.Z - Depth);
					for (int32 Dir = 0; Dir < 8 && !Out.bFound; ++Dir)
					{
						const FVector Heading(FMath::Cos(Dir * UE_PI / 4.0), FMath::Sin(Dir * UE_PI / 4.0), 0.0);
						const FVector A = P - Heading * 400.0;
						const FVector B = P + Heading * 400.0;
						bool bPrevious = false;
						int32 Changes = 0, GroundSamples = 0, FirstGround = INDEX_NONE;
						for (int32 Sample = 0; Sample <= Samples; ++Sample)
						{
							const bool bUnder = Manager.IsUnderGeneratedGround(FMath::Lerp(A, B, Sample / static_cast<double>(Samples)));
							Changes += (Sample > 0 && bUnder != bPrevious) ? 1 : 0;
							GroundSamples += bUnder ? 1 : 0;
							FirstGround = (bUnder && FirstGround == INDEX_NONE) ? Sample : FirstGround;
							bPrevious = bUnder;
						}
						const bool bStartAir = !Manager.IsUnderGeneratedGround(A);
						if (Changes == 2 && bStartAir && !bPrevious && GroundSamples * 800.0 / Samples >= 100.0 && FirstGround > 0)
						{
							const auto Ground = [&Manager](const FVector& Point) { return Manager.IsUnderGeneratedGround(Point); };
							Out.Start = A;
							Out.End = B;
							Out.Entry = UVCArrowMovementComponent::FindEntryPoint(Ground, FMath::Lerp(A, B, (FirstGround - 1) / static_cast<double>(Samples)),
								FMath::Lerp(A, B, FirstGround / static_cast<double>(Samples)), 30);
							Out.bFound = true;
							Out.Where = FString::Printf(TEXT("column (%.0f, %.0f): height %.1f, top %.1f, path from %s to %s, %d of %d samples in ground"),
								X, Y, Top.Height, Top.Z, *A.ToCompactString(), *B.ToCompactString(), GroundSamples, Samples + 1);
						}
					}
				}
			}
		}
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCArrowUncooked_EntryPoint, "VoxelCharacter.Combat.Arrow.EntryPoint", VC_ARROWUNCOOKED_FLAGS)
bool FVCArrowUncooked_EntryPoint::RunTest(const FString& Parameters)
{
	// Ground: a sphere of radius 500 at the origin
	const auto InSphere = [](const FVector& P) { return P.SizeSquared() < 500.0 * 500.0; };
	const FVector Start(-2000.0, 0.0, 0.0);
	const FVector End(0.0, 0.0, 0.0);
	const double PathLength = FVector::Dist(Start, End);
	const FVector Entry = UVCArrowMovementComponent::FindEntryPoint(InSphere, Start, End);
	TestFalse(TEXT("the answer is in air"), InSphere(Entry));
	TestTrue(TEXT("the answer is on the path"), FMath::Abs(Entry.Y) < UE_KINDA_SMALL_NUMBER && FMath::Abs(Entry.Z) < UE_KINDA_SMALL_NUMBER && Entry.X >= Start.X && Entry.X <= End.X);
	const double SurfaceX = -500.0;
	TestTrue(FString::Printf(TEXT("within a sixteenth of the path of the surface (at X %.1f, the surface at %.1f)"), Entry.X, SurfaceX),
		Entry.X <= SurfaceX && SurfaceX - Entry.X <= PathLength / 16.0);
	TestTrue(TEXT("the next sixteenth of the path from the answer is in ground"), InSphere(Entry + (End - Start) / 16.0));

	const FVector Coarse = UVCArrowMovementComponent::FindEntryPoint(InSphere, Start, End, 1);
	TestEqual(TEXT("one bisection halves the path once (the middle is in air)"), Coarse, FVector(-1000.0, 0.0, 0.0));
	const FVector Fine = UVCArrowMovementComponent::FindEntryPoint(InSphere, Start, End, 12);
	TestTrue(TEXT("twelve bisections land within a path over 4096 of the surface"), Fine.X <= SurfaceX && SurfaceX - Fine.X <= PathLength / 4096.0 + UE_KINDA_SMALL_NUMBER);

	const FVector InsideStart(0.0, 0.0, 0.0);
	TestEqual(TEXT("a path that starts in ground returns its start"), UVCArrowMovementComponent::FindEntryPoint(InSphere, InsideStart, FVector(100.0, 0.0, 0.0)), InsideStart);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCArrowUncooked_Relief, "VoxelCharacter.Combat.Arrow.UncookedRelief", VC_ARROWUNCOOKED_FLAGS)
bool FVCArrowUncooked_Relief::RunTest(const FString& Parameters)
{
	using namespace VCArrowUncookedTest;

	VoxelTesting::FScopedCVar Reading(ReadersOnHeightCVar, 0);
	VoxelTesting::FTestChunkWorld W;
	W.Create(TEXT("VCArrowUncookedRelief"), /*bInitializeActorsForPlay=*/true);
	ConfigurePlane(W, /*bRelief=*/true);
	W.StartManager();
	UVoxelChunkManager& Manager = *W.Manager;
	if (!TestTrue(TEXT("the generated rung reads the relief"), Manager.HasGeneratedRelief())
		|| !TestNotNull(TEXT("a collision manager"), Manager.GetCollisionManager()))
	{
		return false;
	}
	const FRelief Paths = FindPaths(Manager);
	AddInfo(FString::Printf(TEXT("relief amplitude 300, wavelength 1000, 2 octaves, no mask, no slope weight; searched the 100 uu grid over +-3,000: knoll %d (%s); hollow %d (path %s to %s)"),
		Paths.bKnoll ? 1 : 0, *Paths.Where, Paths.bHollow ? 1 : 0, *Paths.HollowStart.ToCompactString(), *Paths.HollowEnd.ToCompactString()));
	if (!TestTrue(TEXT("found a knoll's face"), Paths.bKnoll) | !TestTrue(TEXT("found a hollow under the height"), Paths.bHollow))
	{
		return false;
	}
	TestFalse(TEXT("no collision is cooked at the knoll"), Manager.GetCollisionManager()->HasCollision(Manager.WorldToChunkCoord(Paths.KnollEnd)));
	TestFalse(TEXT("no collision is cooked at the hollow"), Manager.GetCollisionManager()->HasCollision(Manager.WorldToChunkCoord(Paths.HollowEnd)));

	// The entry the path has, by fine bisection
	const auto Ground = [&Manager](const FVector& P) { return Manager.IsUnderGeneratedGround(P); };
	const FVector Boundary = UVCArrowMovementComponent::FindEntryPoint(Ground, Paths.KnollStart, Paths.KnollEnd, 30);
	const double PathLength = FVector::Dist(Paths.KnollStart, Paths.KnollEnd);

	// ---- The relief rule: a knoll's face stops the arrow in air at the face; a hollow lets it fly on
	{
		AVCArrowProjectile* Arrow = SpawnArrowMoving(W.World, Paths.KnollStart, Paths.KnollEnd - Paths.KnollStart);
		if (!TestNotNull(TEXT("the knoll's arrow spawns"), Arrow))
		{
			return false;
		}
		const bool bFlying = TickOnce(Arrow);
		const FVector Stop = Arrow->GetActorLocation();
		TestFalse(TEXT("the arrow into the knoll's face stops"), bFlying);
		TestFalse(FString::Printf(TEXT("it stops in air at %s"), *Stop.ToCompactString()), Manager.IsUnderGeneratedGround(Stop));
		TestTrue(FString::Printf(TEXT("it stops within a sixteenth of the tick's path (%.1f) of the entry: %.1f from %s"), PathLength / 16.0 + 1.0,
			FVector::Dist(Stop, Boundary), *Boundary.ToCompactString()), FVector::Dist(Stop, Boundary) <= PathLength / 16.0 + 1.0);
		TestTrue(TEXT("on the tick's path, before the entry"), FMath::PointDistToSegment(Stop, Paths.KnollStart, Paths.KnollEnd) < 1.0 && FVector::Dist(Stop, Paths.KnollStart) <= FVector::Dist(Boundary, Paths.KnollStart) + 1.0);
		Arrow->Destroy();
	}
	{
		AVCArrowProjectile* Arrow = SpawnArrowMoving(W.World, Paths.HollowStart, Paths.HollowEnd - Paths.HollowStart);
		if (!TestNotNull(TEXT("the hollow's arrow spawns"), Arrow))
		{
			return false;
		}
		const bool bFlying = TickOnce(Arrow);
		TestTrue(FString::Printf(TEXT("the arrow down the hollow, under the height, flies on (at %s)"), *Arrow->GetActorLocation().ToCompactString()), bFlying);
		Arrow->Destroy();
	}

	// ---- The switch at 1: the readers answer with the height and so does the arrow, as before the relief rule
	{
		VoxelTesting::FScopedCVar OnHeight(ReadersOnHeightCVar, 1);
		TestFalse(TEXT("the switch at 1: the generated rung does not read the relief"), Manager.HasGeneratedRelief());
		AVCArrowProjectile* Knoll = SpawnArrowMoving(W.World, Paths.KnollStart, Paths.KnollEnd - Paths.KnollStart);
		AVCArrowProjectile* Hollow = SpawnArrowMoving(W.World, Paths.HollowStart, Paths.HollowEnd - Paths.HollowStart);
		if (!TestNotNull(TEXT("the switch at 1: both arrows spawn"), Knoll) || !TestNotNull(TEXT("the switch at 1: the hollow's arrow"), Hollow))
		{
			return false;
		}
		TestTrue(TEXT("the switch at 1: the knoll's arrow, over the height, is not stopped"), TickOnce(Knoll));
		TestFalse(TEXT("the switch at 1: the hollow's arrow, under the height, stops"), TickOnce(Hollow));
		const FVector Stop = Hollow->GetActorLocation();
		TestEqual(TEXT("the switch at 1: it stops at the height"), Stop.Z, Manager.GetGeneratedHeightPoint(Stop).Z);
		Knoll->Destroy();
		Hollow->Destroy();
	}
	W.Stop();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCArrowUncooked_ThinRoof, "VoxelCharacter.Combat.Arrow.ThinRoof", VC_ARROWUNCOOKED_FLAGS)
bool FVCArrowUncooked_ThinRoof::RunTest(const FString& Parameters)
{
	using namespace VCArrowUncookedTest;

	VoxelTesting::FScopedCVar Reading(ReadersOnHeightCVar, 0);
	VoxelTesting::FTestChunkWorld W;
	W.Create(TEXT("VCArrowUncookedThinRoof"), /*bInitializeActorsForPlay=*/true);
	ConfigurePlane(W, /*bRelief=*/true);
	W.StartManager();
	UVoxelChunkManager& Manager = *W.Manager;
	if (!TestTrue(TEXT("the generated rung reads the relief"), Manager.HasGeneratedRelief())
		|| !TestNotNull(TEXT("a collision manager"), Manager.GetCollisionManager()))
	{
		return false;
	}
	const double VoxelSize = W.Config->VoxelSize;
	const FThinPath Path = FindThinPath(Manager);
	AddInfo(FString::Printf(TEXT("relief amplitude 300, wavelength 1000, 2 octaves, no mask, no slope weight, voxels of %.0f; searched the 100 uu grid over +-3,000: found %d (%s); first entry %s"),
		VoxelSize, Path.bFound ? 1 : 0, *Path.Where, *Path.Entry.ToCompactString()));
	if (!TestTrue(TEXT("found a path through a crest with both ends in air"), Path.bFound))
	{
		return false;
	}
	TestFalse(TEXT("no collision is cooked at the path's end"), Manager.GetCollisionManager()->HasCollision(Manager.WorldToChunkCoord(Path.End)));

	AVCArrowProjectile* Arrow = SpawnArrowMoving(W.World, Path.Start, Path.End - Path.Start);
	if (!TestNotNull(TEXT("the arrow spawns"), Arrow))
	{
		return false;
	}
	const bool bFlying = TickOnce(Arrow);
	const FVector Stop = Arrow->GetActorLocation();
	TestFalse(FString::Printf(TEXT("the arrow through the crest stops, though its tick ends in air (at %s)"), *Stop.ToCompactString()), bFlying);
	TestFalse(FString::Printf(TEXT("it stops in air at %s"), *Stop.ToCompactString()), Manager.IsUnderGeneratedGround(Stop));
	TestTrue(FString::Printf(TEXT("it stops within a voxel of the path's first entry: %.1f from %s"), FVector::Dist(Stop, Path.Entry), *Path.Entry.ToCompactString()),
		FVector::Dist(Stop, Path.Entry) <= VoxelSize);
	Arrow->Destroy();
	W.Stop();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCArrowUncooked_Plain,"VoxelCharacter.Combat.Arrow.UncookedPlain", VC_ARROWUNCOOKED_FLAGS)
bool FVCArrowUncooked_Plain::RunTest(const FString& Parameters)
{
	using namespace VCArrowUncookedTest;

	VoxelTesting::FTestChunkWorld W;
	W.Create(TEXT("VCArrowUncookedPlain"), /*bInitializeActorsForPlay=*/true);
	ConfigurePlane(W, /*bRelief=*/false);
	W.StartManager();
	UVoxelChunkManager& Manager = *W.Manager;
	if (!TestFalse(TEXT("no relief on the plain plane"), Manager.HasGeneratedRelief())
		|| !TestNotNull(TEXT("a collision manager"), Manager.GetCollisionManager()))
	{
		return false;
	}
	int32 Stopped = 0, AtSurface = 0, Flown = 0;
	for (int32 Index = 0; Index < 20; ++Index)
	{
		const double X = -900.0 + Index * 90.0;
		const double Y = 300.0 - Index * 40.0;
		const double Height = Manager.GetGeneratedSurfacePoint(FVector(X, Y, 0.0)).Z;
		// Down through the surface in one tick: from 100 over it to 100 under it
		AVCArrowProjectile* Arrow = SpawnArrowMoving(W.World, FVector(X, Y, Height + 100.0), FVector(0.0, 0.0, -200.0));
		if (!Arrow)
		{
			AddError(TEXT("the arrow did not spawn"));
			return false;
		}
		const bool bFlying = TickOnce(Arrow);
		Stopped += bFlying ? 0 : 1;
		const FVector Stop = Arrow->GetActorLocation();
		AtSurface += (!bFlying && Stop == Manager.GetGeneratedSurfacePoint(Stop)) ? 1 : 0;
		Flown += 1;
		Arrow->Destroy();
	}
	AddInfo(FString::Printf(TEXT("%d arrows down through the surface: %d stopped, %d at GetGeneratedSurfacePoint bit for bit"), Flown, Stopped, AtSurface));
	TestEqual(TEXT("every arrow below the surface stops"), Stopped, Flown);
	TestEqual(TEXT("every one stops at GetGeneratedSurfacePoint, bit for bit"), AtSurface, Flown);
	W.Stop();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCArrowUncooked_CaveEntrance, "VoxelCharacter.Combat.Arrow.UncookedCaveEntrance", VC_ARROWUNCOOKED_FLAGS)
bool FVCArrowUncooked_CaveEntrance::RunTest(const FString& Parameters)
{
	using namespace VCArrowUncookedTest;

	VoxelTesting::FTestChunkWorld W;
	W.Create(TEXT("VCArrowUncookedCaveEntrance"), /*bInitializeActorsForPlay=*/true);
	ConfigureCaveEntrancePlane(W, /*bEntrances=*/true);
	W.StartManager();
	// The control: the same world with the entrances off
	VoxelTesting::FTestChunkWorld Off;
	Off.Create(TEXT("VCArrowUncookedCaveEntranceOff"), /*bInitializeActorsForPlay=*/true);
	ConfigureCaveEntrancePlane(Off, /*bEntrances=*/false);
	Off.StartManager();
	UVoxelChunkManager& Manager = *W.Manager;
	UVoxelChunkManager& OffManager = *Off.Manager;
	const TSharedPtr<const FVoxelCaveEntrances> Store = Manager.GetCaveEntrances();
	if (!TestFalse(TEXT("no relief on the plain plane"), Manager.HasGeneratedRelief())
		|| !TestTrue(TEXT("the world has a cave entrances store"), Store.IsValid())
		|| !TestFalse(TEXT("the control world has none"), OffManager.GetCaveEntrances().IsValid())
		|| !TestNotNull(TEXT("a collision manager"), Manager.GetCollisionManager())
		|| !TestNotNull(TEXT("the control's collision manager"), OffManager.GetCollisionManager()))
	{
		return false;
	}
	const UVoxelCollisionManager& Collision = *Manager.GetCollisionManager();
	const FVoxelCaveEntranceSettings& Settings = Store->GetSettings();
	const double V = W.Config->VoxelSize;
	const double R = 0.5 * Settings.Width;
	const FBox2D Window(FVector2D(-40000.0), FVector2D(40000.0));
	TArray<FVoxelCaveEntranceSite> Sites;
	Manager.ListCaveEntrances(Window, Sites);
	const auto Ground = [&Manager](const FVector& P) { return Manager.IsUnderGeneratedGround(P); };

	int32 Cooked = 0;
	int32 MouthChecked = 0, MouthSkipped = 0, MouthStopped = 0;
	int32 ControlStopped = 0, ControlAtHeight = 0;
	int32 WallChecked = 0, WallSkipped = 0, WallFlew = 0, WallFar = 0;
	for (const FVoxelCaveEntranceSite& Site : Sites)
	{
		if (Site.Points.Num() < 2)
		{
			++MouthSkipped;
			continue;
		}
		// The tube's cells are stored where its points are read
		Manager.EnsureCaveEntranceCells(Site.Bounds.ExpandBy(R + 2.0 * V));
		// A point on the axis in the first segment, under the generated height and in the tube's air; the start in the
		// air over the mouth
		const FVector Axis = FMath::Lerp(Site.Points[0], Site.Points[1], 0.9);
		const FVector Start = Site.Points[0] + FVector(0.0, 0.0, R);
		if (Axis.Z >= Manager.GetGeneratedSurfacePoint(Axis).Z || Ground(Axis)
			|| Start.Z <= Manager.GetGeneratedSurfacePoint(Start).Z || Ground(Start))
		{
			++MouthSkipped;
			continue;
		}
		Cooked += Collision.HasCollision(Manager.WorldToChunkCoord(Axis)) ? 1 : 0;

		// ---- Into the mouth: the arrow flies on
		++MouthChecked;
		{
			AVCArrowProjectile* Arrow = SpawnArrowMoving(W.World, Start, Axis - Start);
			if (!TestNotNull(TEXT("the mouth's arrow spawns"), Arrow))
			{
				return false;
			}
			if (!TickOnce(Arrow))
			{
				if (++MouthStopped <= 10)
				{
					AddError(FString::Printf(TEXT("cell (%d, %d): the arrow from %s into the mouth to %s on the tube's axis stopped at %s"),
						Site.Cell.X, Site.Cell.Y, *Start.ToCompactString(), *Axis.ToCompactString(), *Arrow->GetActorLocation().ToCompactString()));
				}
			}
			Arrow->Destroy();
		}

		// ---- The control: with the entrances off the same arrow stops at the height
		{
			AVCArrowProjectile* Arrow = SpawnArrowMoving(Off.World, Start, Axis - Start);
			if (!TestNotNull(TEXT("the control's arrow spawns"), Arrow))
			{
				return false;
			}
			const bool bFlying = TickOnce(Arrow);
			const FVector Stop = Arrow->GetActorLocation();
			ControlStopped += bFlying ? 0 : 1;
			ControlAtHeight += (!bFlying && Stop.Z == OffManager.GetGeneratedSurfacePoint(Stop).Z) ? 1 : 0;
			Arrow->Destroy();
		}

		// ---- Into the wall: from the axis point across the tube into the rock R + 3V out
		const FVector Along = (Site.Points[1] - Site.Points[0]).GetSafeNormal2D();
		const FVector Across(-Along.Y, Along.X, 0.0);
		FVector Rock = FVector::ZeroVector;
		bool bRock = false;
		for (const double Side : { 1.0, -1.0 })
		{
			const FVector Q = Axis + Across * Side * (R + 3.0 * V);
			if (!bRock && Ground(Q))
			{
				Rock = Q;
				bRock = true;
			}
		}
		if (!bRock)
		{
			++WallSkipped;
			continue;
		}
		// The field's entry: the first solid sample of 64, then a fine bisection from the sample before it
		constexpr int32 Samples = 64;
		int32 FirstSolid = Samples;
		for (int32 Sample = 1; Sample <= Samples; ++Sample)
		{
			if (Ground(FMath::Lerp(Axis, Rock, Sample / static_cast<double>(Samples))))
			{
				FirstSolid = Sample;
				break;
			}
		}
		const FVector Entry = UVCArrowMovementComponent::FindEntryPoint(Ground, FMath::Lerp(Axis, Rock, (FirstSolid - 1) / static_cast<double>(Samples)),
			FMath::Lerp(Axis, Rock, FirstSolid / static_cast<double>(Samples)), 30);
		++WallChecked;
		{
			AVCArrowProjectile* Arrow = SpawnArrowMoving(W.World, Axis, Rock - Axis);
			if (!TestNotNull(TEXT("the wall's arrow spawns"), Arrow))
			{
				return false;
			}
			const bool bFlying = TickOnce(Arrow);
			const FVector Stop = Arrow->GetActorLocation();
			if (bFlying)
			{
				if (++WallFlew <= 10)
				{
					AddError(FString::Printf(TEXT("cell (%d, %d): the arrow from %s into the rock at %s flew on"), Site.Cell.X, Site.Cell.Y, *Axis.ToCompactString(), *Rock.ToCompactString()));
				}
			}
			else if ((FMath::PointDistToSegment(Stop, Axis, Rock) >= 1.0 || FVector::Dist(Stop, Entry) > 2.0 * V) && ++WallFar <= 10)
			{
				AddError(FString::Printf(TEXT("cell (%d, %d): the arrow into the rock stopped at %s, %.1f from the path and %.1f from the field's entry %s (the generated height there %.1f)"),
					Site.Cell.X, Site.Cell.Y, *Stop.ToCompactString(), FMath::PointDistToSegment(Stop, Axis, Rock), FVector::Dist(Stop, Entry), *Entry.ToCompactString(),
					Manager.GetGeneratedSurfacePoint(Stop).Z));
			}
			Arrow->Destroy();
		}
	}

	// ---- Open ground on the same world: more than MaxLength + 2,000 from every listed mouth, the stop within 2V of the height
	const double Clearance = Settings.MaxLength + 2000.0;
	int32 OpenChecked = 0, OpenSkipped = 0, OpenFar = 0;
	for (double Y = -35000.0; Y <= 35000.0 && OpenChecked < 20; Y += 2500.0)
	{
		for (double X = -35000.0; X <= 35000.0 && OpenChecked < 20; X += 2500.0)
		{
			const bool bNearMouth = Sites.ContainsByPredicate([X, Y, Clearance](const FVoxelCaveEntranceSite& Site)
			{
				return FVector2D::Distance(FVector2D(Site.Mouth.X, Site.Mouth.Y), FVector2D(X, Y)) <= Clearance;
			});
			if (bNearMouth)
			{
				continue;
			}
			const double Height = Manager.GetGeneratedSurfacePoint(FVector(X, Y, 0.0)).Z;
			const FVector End(X, Y, Height - 100.0);
			if (!Ground(End))
			{
				++OpenSkipped; // a cave opens there
				continue;
			}
			++OpenChecked;
			AVCArrowProjectile* Arrow = SpawnArrowMoving(W.World, FVector(X, Y, Height + 100.0), FVector(0.0, 0.0, -200.0));
			if (!TestNotNull(TEXT("the open ground's arrow spawns"), Arrow))
			{
				return false;
			}
			const bool bFlying = TickOnce(Arrow);
			const FVector Stop = Arrow->GetActorLocation();
			if ((bFlying || FMath::Abs(Stop.Z - Height) > 2.0 * V) && ++OpenFar <= 10)
			{
				AddError(FString::Printf(TEXT("open ground (%.0f, %.0f): the arrow down through the surface %s at %s, the height %.1f"), X, Y,
					bFlying ? TEXT("flew on") : TEXT("stopped"), *Stop.ToCompactString(), Height));
			}
			Arrow->Destroy();
		}
	}

	AddInfo(FString::Printf(TEXT("cave entrances: cells of %.0f, width %.0f, longest %.0f, voxels of %.0f; %d sites in the window; mouth: %d checked, %d skipped, %d stopped, %d with collision cooked; control (entrances off): %d stopped, %d at the height; wall: %d checked, %d skipped (no rock beside), %d flew on, %d away from the entry; open ground: %d checked, %d skipped (a cave), %d away from the height"),
		Settings.CellSize, Settings.Width, Settings.MaxLength, V, Sites.Num(), MouthChecked, MouthSkipped, MouthStopped, Cooked, ControlStopped, ControlAtHeight,
		WallChecked, WallSkipped, WallFlew, WallFar, OpenChecked, OpenSkipped, OpenFar));
	TestTrue(TEXT("not vacuous: 5 mouths checked"), MouthChecked >= 5);
	TestTrue(TEXT("not vacuous: 5 walls checked"), WallChecked >= 5);
	TestTrue(TEXT("not vacuous: 5 points of open ground checked"), OpenChecked >= 5);
	TestEqual(TEXT("no collision is cooked at the mouths"), Cooked, 0);
	TestEqual(TEXT("arrows into a mouth stopped"), MouthStopped, 0);
	TestEqual(TEXT("the control: every arrow into a mouth stops with the entrances off"), ControlStopped, MouthChecked);
	TestEqual(TEXT("the control: each at the height, bit for bit"), ControlAtHeight, MouthChecked);
	TestEqual(TEXT("arrows into the rock that flew on"), WallFlew, 0);
	TestEqual(TEXT("arrows into the rock stopped off the path or more than 2V from the field's entry"), WallFar, 0);
	TestEqual(TEXT("arrows on open ground stopped more than 2V from the height (or not at all)"), OpenFar, 0);
	Off.Stop();
	W.Stop();
	return true;
}

#endif // WITH_AUTOMATION_TESTS
