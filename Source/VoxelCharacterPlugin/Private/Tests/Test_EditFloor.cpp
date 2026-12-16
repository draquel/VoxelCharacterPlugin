// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Core/VCCharacterBase.h"
#include "Core/VCPlayerController.h"
#include "Camera/VCCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "VoxelChunkManager.h"
#include "VoxelEditManager.h"
#include "VoxelWorldConfiguration.h"
#include "Testing/VoxelTestChunkWorld.h"
#include "Tests/VCBlockBreakTestListener.h"

// ---------------------------------------------------------------------------
// A player's edit under the world's floor (D228). On a smooth plane with an underground depth of 200 m:
// AVCPlayerController::IsVoxelUnderWorldFloor is true for the voxel whose centre is just under the world's MinZ and false
// for the one over it; false everywhere at a depth of 0 and on a block world given the same depth. A server request (a
// dig, a place) for a voxel under the floor writes no edit and reports one blocked edit; one over the floor is applied.
// The character's dig and place presses on a target under the floor raise one blocked notice and write nothing.
// Headless the client and the server are one machine (the server RPC runs locally), so a press refused before it is sent
// and one refused by the server look the same here: both are asserted as "nothing written, one notice".
// ---------------------------------------------------------------------------

namespace VCEditFloorTestHelpers
{
	/** A small CPU plane (smooth or cubic) at an underground depth, its chunk manager started, nothing streamed. */
	struct FFloorWorld
	{
		VoxelTesting::FTestChunkWorld W;
		AVCCharacterBase* Character = nullptr;
		AVCPlayerController* PC = nullptr;
		UVCBlockBreakTestListener* Listener = nullptr;

		void Start(const TCHAR* Name, float DepthMetres, bool bCubic)
		{
			W.Create(Name);
			// Actors initialised for play: AActor::ProcessEvent drops the RPCs this path makes in a world whose actors are not.
			W.World->InitializeActorsForPlay(FURL());
			W.ConfigureSmallPlane();
			W.Config->MeshingMode = bCubic ? EMeshingMode::Cubic : EMeshingMode::DualContouring;
			W.Config->UndergroundDepth = DepthMetres;
			W.StartManager();
		}

		/** The voxel size, uu. */
		double VoxelSize() const { return W.Config->VoxelSize; }

		/** The voxel whose centre is the highest one under the world's MinZ (in the column X = Y = 0). */
		FIntVector VoxelJustUnderMinZ() const
		{
			const double V = VoxelSize();
			const double MinZ = W.Manager->GetWorldBounds().MinZ - W.Config->WorldOrigin.Z;
			return FIntVector(0, 0, FMath::CeilToInt(MinZ / V - 0.5) - 1);
		}

		/** A player character at Location with its controller, and a listener on its blocked notice. */
		void SpawnPlayer(const FVector& Location)
		{
			const FTransform Stand(Location);
			Character = W.World->SpawnActorDeferred<AVCCharacterBase>(AVCCharacterBase::StaticClass(), Stand, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			Character->bWaitForTerrain = false;
			Character->FinishSpawning(Stand);
			PC = W.World->SpawnActor<AVCPlayerController>();
			Character->Controller = PC;
			PC->SetPawn(Character);
			Listener = NewObject<UVCBlockBreakTestListener>();
			Listener->AddToRoot();
			PC->OnVoxelEditBlocked.AddDynamic(Listener, &UVCBlockBreakTestListener::HandleEditBlocked);
		}

		/** A blocking cube over a voxel's cell, so a crosshair trace hits its faces. */
		AStaticMeshActor* Collider(const FIntVector& Voxel)
		{
			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			if (!Cube)
			{
				return nullptr;
			}
			AStaticMeshActor* Actor = W.World->SpawnActor<AStaticMeshActor>(W.Manager->GlobalVoxelToWorldCentre(Voxel), FRotator::ZeroRotator);
			Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
			Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
			Actor->SetActorScale3D(FVector(VoxelSize() / 100.0));
			Actor->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));
			return Actor;
		}

		/** Aim the crosshair level along +X at the centre of a voxel cell's -X face, from 250 uu in front of it. */
		void AimAtSideFace(const FIntVector& Voxel) const
		{
			const FVector Face = W.Manager->GlobalVoxelToWorldCentre(Voxel) - FVector(VoxelSize() * 0.5, 0.0, 0.0);
			Character->CameraManager->SetCurrentView(Face - FVector(250.0, 0.0, 0.0), FRotator::ZeroRotator);
		}

		int32 TotalEdits() const { return W.Manager->GetEditManager()->GetTotalEditCount(); }

		void Stop()
		{
			if (Listener)
			{
				Listener->RemoveFromRoot();
			}
			if (PC)
			{
				PC->SetPawn(nullptr);
			}
			if (Character)
			{
				Character->Controller = nullptr;
			}
			W.Stop();
		}
	};
}

#define VC_EDITFLOOR_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCEdit_Floor, "VoxelCharacter.Edit.Floor", VC_EDITFLOOR_FLAGS)
bool FVCEdit_Floor::RunTest(const FString& Parameters)
{
	using namespace VCEditFloorTestHelpers;

	// --- The predicate on a smooth plane at 200 m ---
	FFloorWorld F;
	F.Start(TEXT("VCEditFloorSmooth"), 200.0f, /*bCubic=*/false);
	const double MinZ = F.W.Manager->GetWorldBounds().MinZ;
	const FIntVector Under = F.VoxelJustUnderMinZ();
	const FIntVector Over = Under + FIntVector(0, 0, 1);
	const double UnderCentreZ = F.W.Manager->GlobalVoxelToWorldCentre(Under).Z;
	const double OverCentreZ = F.W.Manager->GlobalVoxelToWorldCentre(Over).Z;
	AddInfo(FString::Printf(TEXT("Smooth at 200 m: MinZ %.1f, voxel %s centre %.1f, voxel %s centre %.1f"),
		MinZ, *Under.ToString(), UnderCentreZ, *Over.ToString(), OverCentreZ));
	TestTrue(TEXT("The chosen voxels straddle MinZ (non-vacuous)"), UnderCentreZ < MinZ && OverCentreZ >= MinZ);
	TestTrue(TEXT("The edit manager has a floor"), F.W.Manager->GetEditManager()->HasWorldFloor());
	TestTrue(TEXT("A voxel whose centre is under MinZ is under the floor"), AVCPlayerController::IsVoxelUnderWorldFloor(F.W.Manager, Under));
	TestFalse(TEXT("The voxel one over it is not"), AVCPlayerController::IsVoxelUnderWorldFloor(F.W.Manager, Over));
	TestTrue(TEXT("A voxel far under it is under the floor"), AVCPlayerController::IsVoxelUnderWorldFloor(F.W.Manager, Under - FIntVector(0, 0, 100)));
	TestFalse(TEXT("No chunk manager: false"), AVCPlayerController::IsVoxelUnderWorldFloor(nullptr, Under));

	// --- A server request for a voxel under the floor writes nothing and reports one blocked edit ---
	F.SpawnPlayer(F.W.Manager->GlobalVoxelToWorldCentre(Over) + FVector(-300.0, 0.0, 0.0));
	TestEqual(TEXT("No edit before the requests"), F.TotalEdits(), 0);
	F.PC->Server_RequestVoxelModification(Under, EVCVoxelModificationType::Destroy, 0);
	TestEqual(TEXT("A dig under the floor writes no edit"), F.TotalEdits(), 0);
	TestEqual(TEXT("A dig under the floor reports one blocked notice"), F.Listener->Blocked, 1);
	TestEqual(TEXT("The notice counts one voxel"), F.Listener->LastBlockedCount, 1);
	F.PC->Server_RequestVoxelModification(Under, EVCVoxelModificationType::Place, 2);
	TestEqual(TEXT("A place under the floor writes no edit"), F.TotalEdits(), 0);
	TestEqual(TEXT("A place under the floor reports one more blocked notice"), F.Listener->Blocked, 2);
	TestEqual(TEXT("The notice counts one voxel"), F.Listener->LastBlockedCount, 1);

	// The control: a place one voxel over the floor is applied (its brush stays within its voxel's sample)
	F.PC->Server_RequestVoxelModification(Over + FIntVector(0, 0, 1), EVCVoxelModificationType::Place, 2);
	const int32 AfterPlace = F.TotalEdits();
	TestTrue(TEXT("A place over the floor is applied (the requests reach the edit manager)"), AfterPlace > 0);

	// --- The character's presses on targets under the floor send nothing that writes, and raise one notice each ---
	F.Character->SetEditModeEnabled(true);
	const FIntVector Deep = Under - FIntVector(0, 0, 4);
	F.Collider(Deep);
	F.Character->SetActorLocation(F.W.Manager->GlobalVoxelToWorldCentre(Deep) + FVector(-300.0, 0.0, 0.0));
	F.AimAtSideFace(Deep);
	FHitResult Hit;
	FIntVector DigVoxel, PlaceVoxel;
	if (TestTrue(TEXT("The crosshair finds the cell under the floor"), F.Character->FindEditTarget(Hit, DigVoxel, PlaceVoxel)))
	{
		TestTrue(TEXT("Its dig target is under the floor"), AVCPlayerController::IsVoxelUnderWorldFloor(F.W.Manager, DigVoxel));
		TestTrue(TEXT("Its place target is under the floor"), AVCPlayerController::IsVoxelUnderWorldFloor(F.W.Manager, PlaceVoxel));
		const int32 BlockedBefore = F.Listener->Blocked;
		F.Character->PressSecondaryAction();
		F.Character->ReleaseSecondaryAction();
		TestEqual(TEXT("A place press under the floor writes no edit"), F.TotalEdits(), AfterPlace);
		TestEqual(TEXT("A place press under the floor raises one notice"), F.Listener->Blocked, BlockedBefore + 1);
		TestEqual(TEXT("The notice counts one voxel"), F.Listener->LastBlockedCount, 1);
		F.Character->PressPrimaryAction();
		F.Character->ReleasePrimaryAction();
		TestEqual(TEXT("A dig press under the floor writes no edit"), F.TotalEdits(), AfterPlace);
		TestEqual(TEXT("A dig press under the floor raises one notice"), F.Listener->Blocked, BlockedBefore + 2);
		TestEqual(TEXT("The notice counts one voxel"), F.Listener->LastBlockedCount, 1);
	}
	F.Stop();

	// --- The same plane at a depth of 0: no floor ---
	FFloorWorld Zero;
	Zero.Start(TEXT("VCEditFloorZero"), 0.0f, /*bCubic=*/false);
	TestFalse(TEXT("At 0 m the edit manager has no floor"), Zero.W.Manager->GetEditManager()->HasWorldFloor());
	TestFalse(TEXT("At 0 m the voxel under the deep world's MinZ is not under a floor"), AVCPlayerController::IsVoxelUnderWorldFloor(Zero.W.Manager, Under));
	TestFalse(TEXT("At 0 m a voxel under the bounds is not under a floor"),
		AVCPlayerController::IsVoxelUnderWorldFloor(Zero.W.Manager, Zero.VoxelJustUnderMinZ() - FIntVector(0, 0, 100)));
	Zero.Stop();

	// --- A block world given the same depth ignores it: no floor ---
	FFloorWorld Block;
	// The settings warning a block world with a depth gets, once
	AddExpectedMessagePlain(TEXT("but a block world (cubic meshing) ignores it"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	Block.Start(TEXT("VCEditFloorBlock"), 200.0f, /*bCubic=*/true);
	TestFalse(TEXT("A block world has no floor"), Block.W.Manager->GetEditManager()->HasWorldFloor());
	TestFalse(TEXT("A block world: the voxel under the smooth world's MinZ is not under a floor"), AVCPlayerController::IsVoxelUnderWorldFloor(Block.W.Manager, Under));
	TestFalse(TEXT("A block world: a voxel under its own bounds is not under a floor"),
		AVCPlayerController::IsVoxelUnderWorldFloor(Block.W.Manager, Block.VoxelJustUnderMinZ() - FIntVector(0, 0, 100)));
	Block.Stop();
	return true;
}

#endif // WITH_AUTOMATION_TESTS
