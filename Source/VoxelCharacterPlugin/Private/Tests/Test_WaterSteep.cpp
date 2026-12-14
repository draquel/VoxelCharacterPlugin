// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Core/VCCharacterBase.h"
#include "Effects/VCWaterSurfaceBridge.h"
#include "Movement/VCMovementComponent.h"
#include "Movement/VCTerrainQueryHelper.h"
#include "Subsystems/CGFWaterSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Testing/VoxelTestChunkWorld.h"
#include "VoxelChunkManager.h"
#include "VoxelData.h"
#include "VoxelWaterLevels.h"
#include "VoxelWorldConfiguration.h"

#if WITH_INTERACTION_PLUGIN
#include "Actors/WorldItem.h"
#include "Subsystems/WorldItemPoolSubsystem.h"
#endif

// ---------------------------------------------------------------------------
// A steep stretch of a river reach (FVoxelWaterSample::bSteep: its surface falls along it more steeply than
// FVoxelWaterReach::SteepSlope, the water on a ravine's wall; D238) is not water to the game layer: nothing swims in it,
// it carries no one and it lifts nothing. Water that is not steep is as before.
//
// - VoxelCharacter.Water.Steep.Rule: the current's pure rule gives a steep reach's sample no current, the same sample
//   not steep its flow.
// - VoxelCharacter.Water.Steep.Plane: a streamed plane with two river reaches laid over its ground, their columns
//   holding flagged water: one falling 0.5 a unit, one falling 2. In the gentle one a position is under water, a pawn
//   put in it swimming still swims, the current is the reach's flow and the framework's sample is water (and an item
//   dropped there floats). In the steep one the position is not under water, a pawn put in it swimming stops swimming,
//   there is no current and the framework's sample is not water (and an item dropped there does not float).
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCWaterSteep_Rule, "VoxelCharacter.Water.Steep.Rule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FVCWaterSteep_Rule::RunTest(const FString& Parameters)
{
	const FVector Flow(60.0, 0.0, -120.0);
	FVoxelWaterSample River;
	River.bWater = true;
	River.Kind = EVoxelWaterBodyKind::Reach;
	River.BodyId = 7;
	River.Depth = 50.0;
	River.Flow = Flow;
	TestTrue(TEXT("Not steep: the reach's flow"), UVCMovementComponent::ComputeSwimCurrent(River, 1.0f, 90.0f).Equals(Flow, 1.0e-6));
	River.bSteep = true;
	TestTrue(TEXT("Steep: no current"), UVCMovementComponent::ComputeSwimCurrent(River, 1.0f, 90.0f).IsZero());
	return true;
}

namespace VCWaterSteepTest
{
	constexpr float FlowSpeed = 150.0f;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCWaterSteep_Plane, "VoxelCharacter.Water.Steep.Plane",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FVCWaterSteep_Plane::RunTest(const FString& Parameters)
{
	using namespace VCWaterSteepTest;
	VoxelTesting::FTestChunkWorld W;
	W.Create(TEXT("VCWaterSteepPlane"), /*bInitializeActorsForPlay=*/true);
	if (AWorldSettings* WorldSettings = W.World->GetWorldSettings())
	{
		WorldSettings->NotifyBeginPlay();
	}
	W.ConfigureSmallPlane();
	W.Config->WaterLevel = -3000.0f;
	W.Config->bEnableWaterLevel = true;
	W.StartManager();
	UVoxelChunkManager* Manager = W.Manager;
	const FVoxelWaterFrame Frame = Manager->GetWaterLevels().GetFrame();

	// Two reaches running east, 400 uu long and 300 to each side, 1,500 apart across: the gentle one falls 200 over its
	// length (0.5 a unit), the steep one 800 (2 a unit). Each one's surface stays over the highest ground of its footprint
	// (by 200 at its lower end), so every column of it holds water.
	const FVector Site = Manager->GetGeneratedSurfacePoint(FVector(2300.0, -1700.0, 0.0));
	const double HalfLength = 200.0, HalfWidth = 300.0;
	auto GroundAt = [Manager](double X, double Y) { return Manager->GetGeneratedSurfacePoint(FVector(X, Y, 0.0)).Z; };
	auto LayReach = [&](uint32 Id, double Y, double Fall)
	{
		double Highest = -TNumericLimits<double>::Max();
		for (double Along = -HalfLength - HalfWidth; Along <= HalfLength + HalfWidth; Along += 50.0)
		{
			for (double Across = -HalfWidth; Across <= HalfWidth; Across += 50.0)
			{
				Highest = FMath::Max(Highest, GroundAt(Site.X + Along, Y + Across));
			}
		}
		const double Lowest = Highest + 200.0; // the surface at the reach's lower end
		TArray<FVoxelWaterReachVertex> Vertices;
		for (double Along = -HalfLength; Along <= HalfLength; Along += 50.0)
		{
			const double Level = Lowest + Fall * (HalfLength - Along) / (2.0 * HalfLength);
			Vertices.Add(FVoxelWaterReachVertex(FVector(Site.X + Along, Y, 0.0), Level - 100.0, Level, HalfWidth));
		}
		Manager->AddWaterBody(FVoxelWaterBody::MakeReach(Id, FVoxelWaterReach::Make(MoveTemp(Vertices), false, FlowSpeed, /*bInSteepMarked=*/ true), Frame));
		return Lowest + 0.5 * Fall; // the surface at the reach's middle
	};
	const double GentleY = Site.Y, SteepY = Site.Y + 1500.0;
	const double GentleLevel = LayReach(31, GentleY, 200.0);
	const double SteepLevel = LayReach(32, SteepY, 800.0);

	W.SetViewer(FVector(Site.X, 0.5 * (GentleY + SteepY), FMath::Max(GentleLevel, SteepLevel) + 300.0));
	TestTrue(TEXT("the world settles"), W.Settle());

	// Where the pawn is put: 120 under each reach's surface at its middle.
	const double SwimDepth = 120.0;
	const FVector InGentle(Site.X, GentleY, GentleLevel - SwimDepth);
	const FVector InSteep(Site.X, SteepY, SteepLevel - SwimDepth);
	FVoxelWaterSample GentleSample, SteepSample;
	if (!TestTrue(TEXT("both reaches' columns hold flagged water and the samples are each reach's, the steep one marked (non-vacuous)"),
		Manager->GetVoxelAt(InGentle).HasWaterFlag() && Manager->GetVoxelAt(InSteep).HasWaterFlag()
		&& Manager->SampleWater(InGentle, GentleSample) && GentleSample.BodyId == 31 && !GentleSample.bSteep
		&& Manager->SampleWater(InSteep, SteepSample) && SteepSample.BodyId == 32 && SteepSample.bSteep
		&& FMath::IsNearlyEqual(SteepSample.Depth, SwimDepth, 0.5)))
	{
		W.Stop();
		return true;
	}

	// The swim's entry test.
	float GentleDepth = 0.f, SteepDepth = 0.f;
	TestTrue(TEXT("in the gentle reach the position is under water, at its depth"),
		FVCTerrainQueryHelper::IsPositionUnderwater(W.World, InGentle, GentleDepth) && FMath::IsNearlyEqual(GentleDepth, static_cast<float>(SwimDepth), 0.5f));
	TestFalse(TEXT("in the steep reach the position is not under water"), FVCTerrainQueryHelper::IsPositionUnderwater(W.World, InSteep, SteepDepth));

	// A pawn put in each, swimming, with no input: a third of a second of ticks.
	const FTransform Transform(InGentle);
	AVCCharacterBase* Character = W.World->SpawnActorDeferred<AVCCharacterBase>(AVCCharacterBase::StaticClass(), Transform,
		nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (Character)
	{
		Character->bWaitForTerrain = false;
		Character->FinishSpawning(Transform);
	}
	UVCMovementComponent* Move = Character ? Cast<UVCMovementComponent>(Character->GetCharacterMovement()) : nullptr;
	if (!TestNotNull(TEXT("a pawn spawns"), Move))
	{
		W.Stop();
		return true;
	}
	Move->bRunPhysicsWithNoController = true;
	Move->WindPushFactor = 0.f; // the world's weather is not this test's
	auto Swim = [&](const FVector& From)
	{
		Character->SetActorLocation(From, false, nullptr, ETeleportType::TeleportPhysics);
		Move->Velocity = FVector::ZeroVector;
		Move->SetMovementMode(MOVE_Swimming);
		for (int32 Frame60 = 0; Frame60 < 20; ++Frame60)
		{
			Move->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
		}
		return Move->IsSwimming();
	};
	TestTrue(TEXT("a pawn in the gentle reach swims on"), Swim(InGentle));
	TestFalse(TEXT("a pawn in the steep reach does not swim"), Swim(InSteep));

	// The current.
	TestTrue(TEXT("in the gentle reach the current is the reach's speed"),
		FMath::IsNearlyEqual(Move->GetSwimCurrentAt(InGentle).Size(), static_cast<double>(FlowSpeed), 0.01));
	TestTrue(TEXT("in the steep reach there is no current"), Move->GetSwimCurrentAt(InSteep).IsZero());
	Character->Destroy();

	// The lift: the framework's water sample (what a dropped item floats by) and the character's own (a dead body's).
	FVCWaterSurfaceSample Own;
	TestTrue(TEXT("the character's own sample in the gentle reach is water"),
		FVCTerrainQueryHelper::SampleWaterSurface(W.World, InGentle, 500.0f, Own) && Own.bWater);
	FVCTerrainQueryHelper::SampleWaterSurface(W.World, InSteep, 500.0f, Own);
	TestFalse(TEXT("the character's own sample in the steep reach is not water"), Own.bWater);
	UVCWaterSurfaceBridge* Bridge = W.World->GetSubsystem<UVCWaterSurfaceBridge>();
	UCGFWaterSubsystem* Water = W.World->GetSubsystem<UCGFWaterSubsystem>();
	if (TestNotNull(TEXT("the world has the bridge"), Bridge) && TestNotNull(TEXT("the world has the framework's water subsystem"), Water)
		&& TestTrue(TEXT("the bridge registers"), Bridge->Register() && Water->HasProvider()))
	{
		FCGFWaterSurfaceSample Sample;
		TestTrue(TEXT("the framework's sample in the gentle reach is water"), Water->SampleWaterSurface(InGentle, 500.0f, Sample) && Sample.bWater);
		Water->SampleWaterSurface(InSteep, 500.0f, Sample);
		TestFalse(TEXT("the framework's sample in the steep reach is not water"), Sample.bWater);

#if WITH_INTERACTION_PLUGIN
		if (UWorldItemPoolSubsystem* Pool = W.World->GetSubsystem<UWorldItemPoolSubsystem>())
		{
			AWorldItem* OnGentle = Pool->SpawnWorldItem(FItemInstance(), InGentle);
			AWorldItem* OnSteep = Pool->SpawnWorldItem(FItemInstance(), InSteep);
			if (TestNotNull(TEXT("an item from the pool on each"), OnGentle) && TestNotNull(TEXT("... and the other"), OnSteep))
			{
				TestTrue(TEXT("an item dropped in the gentle reach floats"), OnGentle->IsFloating());
				TestFalse(TEXT("an item dropped in the steep reach does not float"), OnSteep->IsFloating());
			}
			if (OnGentle)
			{
				Pool->ReturnWorldItem(OnGentle);
			}
			if (OnSteep)
			{
				Pool->ReturnWorldItem(OnSteep);
			}
		}
#endif // WITH_INTERACTION_PLUGIN
	}
	W.Stop();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
