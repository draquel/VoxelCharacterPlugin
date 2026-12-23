// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "AI/VCNPCAIController.h"
#include "Core/VCCharacterBase.h"
#include "Core/VCPlayerController.h"
#include "Core/VCPlayerState.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputActionValue.h"
#include "Tags/CGFGameplayTags.h"
#include "Testing/VCTestSeat.h"
#include "Types/CGFSeatTypes.h"

// What the seat tests share (Test_Seat.cpp, Test_SeatRules.cpp): the access to what a test cannot reach by the public
// functions, and the helpers that spawn a player and a seat.

#define VC_SEAT_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** Test access to what arrives by replication on a machine that is not the server. */
struct FVCSeatTestAccess
{
	/** The seat a client receives, with its notification. */
	static void ReceiveSeatRef(AVCCharacterBase& Character, const FCGFSeatRef& Ref)
	{
		Character.SeatRef = Ref;
		Character.OnRep_SeatRef();
	}
	/** The seat's owner reaches a client that had the rest: the engine fills the reference in. */
	static void ResolveSeatOwner(AVCCharacterBase& Character, AActor* Owner)
	{
		Character.SeatRef.SeatOwner = Owner;
	}
	static bool IsSeatApplied(const AVCCharacterBase& Character) { return Character.bSeatApplied; }

	// The keys, as the input component calls them.
	static void Interact(AVCCharacterBase& Character) { Character.Input_Interact(FInputActionValue()); }
	static void InteractReleased(AVCCharacterBase& Character) { Character.Input_InteractReleased(FInputActionValue()); }
	static void InteractAlt(AVCCharacterBase& Character) { Character.Input_InteractAlt(FInputActionValue()); }
	static void InteractAltReleased(AVCCharacterBase& Character) { Character.Input_InteractAltReleased(FInputActionValue()); }
	static void Look(AVCCharacterBase& Character, const FVector2D& Look) { Character.Input_Look(FInputActionValue(Look)); }
	static void Move(AVCCharacterBase& Character, const FVector2D& Move) { Character.Input_Move(FInputActionValue(Move)); }
	static void Jump(AVCCharacterBase& Character) { Character.Input_Jump(FInputActionValue()); }
	static void StartSprint(AVCCharacterBase& Character) { Character.Input_StartSprint(FInputActionValue()); }
	static void StartCrouch(AVCCharacterBase& Character) { Character.Input_StartCrouch(FInputActionValue()); }
	static void ToggleView(AVCCharacterBase& Character) { Character.Input_ToggleView(FInputActionValue()); }
	static void ToggleEditMode(AVCCharacterBase& Character) { Character.Input_ToggleEditMode(FInputActionValue()); }

	/** The owner and the server both hold an aim request and the owner a draw, as with a bow in the hand and both buttons down. */
	static void HoldAim(AVCCharacterBase& Character)
	{
		Character.bLocalWantsToAim = true;
		Character.bServerWantsToAim = true;
		Character.bDrawingRangedWeapon = true;
	}
	/** The body's visibility as the view mode has it, with no camera blend to wait for. */
	static void ApplyMeshVisibility(AVCCharacterBase& Character)
	{
		Character.bPendingFPMeshHide = false;
		Character.UpdateMeshVisibility();
	}

	/** An arrow on the string, as after a reload (D98). */
	static void NockArrow(AVCCharacterBase& Character) { Character.bArrowNocked = true; }
	/** A reload under way, as the server has it between its start and its nock (D98). */
	static void MarkReloading(AVCCharacterBase& Character) { Character.bReloading = true; }
	/** The guard up on the owner, as after StartBlock (D94). */
	static void MarkBlocking(AVCCharacterBase& Character) { Character.bBlocking = true; }
	/** @return The owner's own flag of a draw it holds */
	static bool HoldsDraw(const AVCCharacterBase& Character) { return Character.bDrawingRangedWeapon; }

	/** The pass that shows and hides what the equipment attached. */
	static void UpdateEquipmentVisuals(AVCCharacterBase& Character) { Character.UpdateEquipmentVisualVisibility(); }

	// The server's side of the character's own requests.
	static void DropOnServer(AVCCharacterBase& Character, int32 Slot, int32 Count) { Character.Server_DropItemInSlot_Implementation(Slot, Count); }
	static void CraftOnServer(AVCCharacterBase& Character, const FPrimaryAssetId& Recipe) { Character.Server_CraftRecipe_Implementation(Recipe, nullptr); }

	// An NPC's remembered target and its next thought.
	static void Remember(AVCNPCAIController& Brain, AActor* Target) { Brain.Target = Target; }
	static void Think(AVCNPCAIController& Brain) { Brain.Think(); }
};

namespace VCSeatTests
{
	constexpr float Dt = 1.f / 60.f;
	inline const FVector Start(0.0, 0.0, 1000.0);

	/** A character with nobody in control of it. */
	inline AVCCharacterBase* SpawnBody(UWorld* World, const FVector& At)
	{
		const FTransform Stand(FRotator::ZeroRotator, At);
		AVCCharacterBase* Body = World->SpawnActorDeferred<AVCCharacterBase>(AVCCharacterBase::StaticClass(), Stand, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Body)
		{
			Body->bWaitForTerrain = false;
			Body->FinishSpawning(Stand);
		}
		return Body;
	}

	/** A player: a character, its controller and its player state, so it has an ability system. */
	inline AVCCharacterBase* SpawnPlayer(UWorld* World, const FVector& At)
	{
		AVCCharacterBase* Body = SpawnBody(World, At);
		AVCPlayerController* Controller = World->SpawnActor<AVCPlayerController>();
		AVCPlayerState* State = World->SpawnActor<AVCPlayerState>();
		if (!Body || !Controller || !State)
		{
			return nullptr;
		}
		Controller->PlayerState = State;
		Controller->Possess(Body);
		// A controller with no net driver is local only with a local player (the engine's test); this one says so itself,
		// after the possession, so that no input component is set up for a player that has no input.
		Controller->SetAsLocalPlayerController();
		return Body;
	}

	/** A seat on a plain actor a test moves: an occupant sits a little off its root, turned 30 degrees, and stands 3 m to its left on leaving. */
	inline UVCTestSeat* SpawnSeat(UWorld* World, const FVector& At, FGameplayTag Role = CGFGameplayTags::State_Seated_Passenger)
	{
		AActor* Owner = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Owner, TEXT("Root"));
		Root->SetMobility(EComponentMobility::Movable);
		Owner->SetRootComponent(Root);
		Root->RegisterComponent();
		Owner->SetActorLocation(At);
		UVCTestSeat* Seat = NewObject<UVCTestSeat>(Owner, TEXT("TestSeat"));
		Seat->SetupAttachment(Root);
		Seat->RegisterComponent();
		Seat->Role = Role;
		Seat->RelativeTransform = FTransform(FRotator(0.0, 30.0, 0.0), FVector(40.0, -35.0, 20.0));
		Seat->StandAt = FTransform(FRotator(0.0, 45.0, 0.0), At + FVector(0.0, -300.0, 120.0));
		return Seat;
	}

	inline bool Near(const FTransform& A, const FTransform& B)
	{
		return FVector::Dist(A.GetLocation(), B.GetLocation()) < 0.1 && FMath::RadiansToDegrees(A.GetRotation().AngularDistance(B.GetRotation())) < 0.1;
	}

	inline FCGFSeatRef RefOf(const UVCTestSeat* Seat)
	{
		FCGFSeatRef Ref;
		Ref.SeatOwner = Seat->GetOwner();
		Ref.SeatName = Seat->SeatName;
		Ref.Role = Seat->Role;
		return Ref;
	}

	inline void Tick(UWorld* World, int32 Frames = 1)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			++GFrameCounter; // a tick function runs once per engine frame
			World->Tick(LEVELTICK_All, Dt);
		}
	}

	inline int32 Mode(const AVCCharacterBase* Character)
	{
		return static_cast<int32>(Character->GetCharacterMovement()->MovementMode);
	}
}

#endif // WITH_AUTOMATION_TESTS
