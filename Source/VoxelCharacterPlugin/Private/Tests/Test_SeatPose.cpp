// Copyright Daniel Raquel. All Rights Reserved.

// ---------------------------------------------------------------------------
// The seated pose (the vehicle plan's P3b, D298):
// - as an input of the animation: a character in a seat that names a pose gives its anim instance that pose, and with it
//   the foot placement, the held stance, the look-at, the off-hand grip and the aim raise are at zero; on foot they are
//   what they were;
// - on the three graphs a player's body plays (the Blueprint's own, the state machine, motion matching): a seated
//   character's pelvis is where the stand-in clip puts it, a standing one's is not. These need the character's content
//   (the graphs, the body, the clip Scripts/setup_character_seated.py bakes) and say so where a pack is absent.
// ---------------------------------------------------------------------------

#include "Misc/AutomationTest.h"
#include "Core/VCAnimInstance.h"
#include "Core/VCCharacterBase.h"
#include "Testing/VCTestSeat.h"
#include "Testing/VCTestWorld.h"
#include "VCSeatTestSupport.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Interfaces/CGFSeatOccupantInterface.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#if WITH_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatPoseInputTest, "VoxelCharacter.Seat.PoseInput", VC_SEAT_TEST_FLAGS)
bool FVCSeatPoseInputTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatPoseInputWorld"), /*bDestroyActorsFirst=*/true);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("The engine cube"), Cube))
	{
		return false;
	}
	// A floor under the player: the foot placement and the held stance are on only on the ground.
	AStaticMeshActor* Floor = W.World->SpawnActor<AStaticMeshActor>(Start + FVector(0.0, 0.0, -150.0), FRotator::ZeroRotator);
	Floor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	Floor->GetStaticMeshComponent()->SetStaticMesh(Cube);
	Floor->SetActorScale3D(FVector(20.0, 20.0, 1.0));
	Floor->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));

	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	if (!TestNotNull(TEXT("The player spawns"), Player))
	{
		return false;
	}
	// An anim instance of the character's mesh, updated by hand: the game thread's half, then the worker's. Nothing
	// refers to it but this test, so the test holds it against a collection.
	const TStrongObjectPtr<UVCAnimInstance> AnimHeld(NewObject<UVCAnimInstance>(Player->GetMesh()));
	UVCAnimInstance* Anim = AnimHeld.Get();
	const auto Update = [Anim](int32 Times)
	{
		for (int32 Index = 0; Index < Times; ++Index)
		{
			Anim->NativeUpdateAnimation(Dt);
			Anim->NativeThreadSafeUpdateAnimation(Dt);
		}
	};
	Tick(W.World, 60);
	TestTrue(TEXT("The player stands on the floor"), Player->GetCharacterMovement()->IsMovingOnGround());
	// A world's ticks collect garbage on the engine's own time, so in a long run of tests they can do it here: the
	// test collects once itself, and what it made and holds has to be held against that.
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	Update(120);
	TestFalse(TEXT("On foot: not seated"), Anim->bIsSeated);
	TestNull(TEXT("On foot: no seated pose"), Anim->SeatedPose.Get());
	const float Foot = Anim->FootIKAlpha;
	const float Stance = Anim->StanceWeight;
	const float Look = Anim->LookAtAlpha;
	TestTrue(*FString::Printf(TEXT("On foot the feet are placed (%.2f), the stance is held (%.2f) and the head looks (%.2f)"), Foot, Stance, Look),
		Foot > 0.99f && Stance > 0.99f && Look > 0.99f);

	// A seat with a pose: the instance is given it at the next update, and every one of the five weights is zero at once
	// (the body is put in its seat in one step; nothing of the standing body is eased out over the sitting one).
	const TStrongObjectPtr<UAnimSequence> PoseHeld(NewObject<UAnimSequence>(GetTransientPackage()));
	UAnimSequence* Pose = PoseHeld.Get();
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
	Seat->Pose = Pose;
	TestTrue(TEXT("The player takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	Anim->HandIKAlpha = 1.f;
	Anim->AimRaiseWeight = 1.f;
	Update(1);
	TestTrue(TEXT("Seated: the instance says so"), Anim->bIsSeated);
	TestTrue(TEXT("Seated: the seat's pose"), Anim->SeatedPose.Get() == Pose);
	TestEqual(TEXT("Seated: no foot placement"), Anim->FootIKAlpha, 0.f);
	TestEqual(TEXT("Seated: no foot-bone placement"), Anim->FootBoneIKAlpha, 0.f);
	TestEqual(TEXT("Seated: no held stance"), Anim->StanceWeight, 0.f);
	TestEqual(TEXT("Seated: no look-at"), Anim->LookAtAlpha, 0.f);
	TestEqual(TEXT("Seated: no off-hand grip"), Anim->HandIKAlpha, 0.f);
	TestEqual(TEXT("Seated: no aim raise"), Anim->AimRaiseWeight, 0.f);
	Update(30);
	TestTrue(TEXT("Seated: they stay at zero"), Anim->FootIKAlpha == 0.f && Anim->StanceWeight == 0.f && Anim->LookAtAlpha == 0.f
		&& Anim->HandIKAlpha == 0.f && Anim->AimRaiseWeight == 0.f);

	// A seat with no pose is no seated pose: the instance plays what it played.
	Seat->Pose = nullptr;
	Update(1);
	TestFalse(TEXT("A seat without a pose: not seated for the animation"), Anim->bIsSeated);
	Seat->Pose = Pose;
	Update(1);
	TestTrue(TEXT("The pose again: seated"), Anim->bIsSeated);

	// On foot again, on the floor: the weights come back to what they were.
	TestTrue(TEXT("The player leaves the seat"), ICGFSeatOccupantInterface::Execute_LeaveSeat(Player, FTransform(Start)));
	Tick(W.World, 60);
	Update(120);
	TestFalse(TEXT("On foot again: not seated"), Anim->bIsSeated);
	TestNull(TEXT("On foot again: no seated pose"), Anim->SeatedPose.Get());
	TestTrue(*FString::Printf(TEXT("On foot again the weights are what they were (%.2f, %.2f, %.2f)"), Anim->FootIKAlpha, Anim->StanceWeight, Anim->LookAtAlpha),
		FMath::IsNearlyEqual(Anim->FootIKAlpha, Foot) && FMath::IsNearlyEqual(Anim->StanceWeight, Stance) && FMath::IsNearlyEqual(Anim->LookAtAlpha, Look));
	return true;
}

namespace VCSeatPoseTests
{
	const TCHAR* const SeatedClipPath = TEXT("/Game/CharacterAnimation/Seated/AS_VCSeated.AS_VCSeated");
	const TCHAR* const PlayerClassPath = TEXT("/Game/PluginTesting/Blueprints/BP_VCPlayer.BP_VCPlayer_C");
	const FName Pelvis(TEXT("pelvis"));

	/** The pelvis of a mesh component's current pose, in the component's space. */
	FVector PelvisOf(const USkeletalMeshComponent* Mesh)
	{
		return Mesh->GetSocketTransform(Pelvis, RTS_Component).GetLocation();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatPoseOnGraphsTest, "VoxelCharacter.Seat.PoseOnGraphs", VC_SEAT_TEST_FLAGS)
bool FVCSeatPoseOnGraphsTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatPoseTests;
	struct FGraph
	{
		const TCHAR* Name;
		const TCHAR* ClassPath;
	};
	const FGraph Graphs[] = {
		{ TEXT("ABP_VoxelCharacter"), TEXT("/Game/PluginTesting/Blueprints/ABP_VoxelCharacter.ABP_VoxelCharacter_C") },
		{ TEXT("ABP_VCPlayerLocomotion"), TEXT("/Game/CharacterAnimation/Locomotion/ABP_VCPlayerLocomotion.ABP_VCPlayerLocomotion_C") },
		{ TEXT("ABP_VCPlayerMotionMatching"), TEXT("/Game/CharacterAnimation/Locomotion/ABP_VCPlayerMotionMatching.ABP_VCPlayerMotionMatching_C") },
	};

	// The player's own body: the player Blueprint's mesh (a content pack's).
	const UClass* PlayerClass = LoadObject<UClass>(nullptr, PlayerClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	const ACharacter* PlayerDefaults = PlayerClass ? Cast<ACharacter>(PlayerClass->GetDefaultObject()) : nullptr;
	USkeletalMesh* Body = PlayerDefaults && PlayerDefaults->GetMesh() ? PlayerDefaults->GetMesh()->GetSkeletalMeshAsset() : nullptr;
	if (!Body)
	{
		AddInfo(TEXT("No body on BP_VCPlayer (the character's content packs are absent): the graphs' check skipped"));
		return true;
	}
	UAnimSequence* Clip = LoadObject<UAnimSequence>(nullptr, SeatedClipPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	// The motion matching graph is a copy of the Game Animation Sample's, and loading it loads the pack's AnimBP, which
	// logs one error as it loads (its Sequencer mixer extension, G308: a pack asset, nothing the project changes), once
	// per process. Its searches are skipped while the pack's databases are still indexed, with a warning per update: the
	// graph then holds its last pose, which is all this test needs of it. Neither is counted (an occurrence count
	// below 0 ignores the message whether it comes or not).
	AddExpectedError(TEXT("AnimBlueprintExtension_SequencerMixerTarget"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedMessage(TEXT("some searches have been skipped"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	for (const FGraph& Graph : Graphs)
	{
		UClass* GraphClass = LoadObject<UClass>(nullptr, Graph.ClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!GraphClass)
		{
			AddInfo(FString::Printf(TEXT("No %s (the CharacterAnimation pack is absent): its check skipped"), Graph.Name));
			continue;
		}
		if (!Clip)
		{
			AddError(FString::Printf(TEXT("%s is here and AS_VCSeated is not: run Scripts/setup_character_seated.py in the editor"), Graph.Name));
			continue;
		}
		VCTesting::FPlayWorld W(*FString::Printf(TEXT("VCSeatPose_%s"), Graph.Name), /*bDestroyActorsFirst=*/true);
		AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
		if (!TestNotNull(*FString::Printf(TEXT("%s: the player spawns"), Graph.Name), Player))
		{
			continue;
		}
		Player->GetCharacterMovement()->DisableMovement(); // it stands in the air; the graph plays its idle
		USkeletalMeshComponent* Mesh = Player->GetMesh();
		Mesh->SetSkeletalMeshAsset(Body);
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Mesh->SetAnimInstanceClass(GraphClass);
		const UVCAnimInstance* Anim = Cast<UVCAnimInstance>(Mesh->GetAnimInstance());
		if (!TestNotNull(*FString::Printf(TEXT("%s: an instance of the character's anim class"), Graph.Name), Anim))
		{
			continue;
		}

		// The clip alone on the same body: where its first frame puts the pelvis.
		AActor* Holder = W.World->SpawnActor<AActor>();
		USkeletalMeshComponent* Alone = NewObject<USkeletalMeshComponent>(Holder, TEXT("ClipAlone"));
		Holder->SetRootComponent(Alone);
		Alone->SetSkeletalMeshAsset(Body);
		Alone->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Alone->RegisterComponent();
		Alone->PlayAnimation(Clip, /*bLooping=*/true);

		Tick(W.World, 30);
		const FVector ClipPelvis = PelvisOf(Alone);
		const FVector Standing = PelvisOf(Mesh);
		TestTrue(*FString::Printf(TEXT("%s: on foot the pelvis is more than 10 cm from the clip's (%.1f cm)"), Graph.Name, FVector::Dist(Standing, ClipPelvis)),
			FVector::Dist(Standing, ClipPelvis) > 10.0);

		UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
		Seat->Pose = Clip;
		TestTrue(*FString::Printf(TEXT("%s: the player takes the seat"), Graph.Name), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
		Tick(W.World, 30); // 0.5 s: the 0.2 s blend is over
		TestTrue(*FString::Printf(TEXT("%s: the instance is seated"), Graph.Name), Anim->bIsSeated);
		const FVector Seated = PelvisOf(Mesh);
		AddInfo(FString::Printf(TEXT("%s: the pelvis is %.1f cm from the clip's on foot and %.2f cm seated"), Graph.Name,
			FVector::Dist(Standing, ClipPelvis), FVector::Dist(Seated, ClipPelvis)));
		TestTrue(*FString::Printf(TEXT("%s: seated, the pelvis is within 1 cm of the clip's (%.2f cm)"), Graph.Name, FVector::Dist(Seated, ClipPelvis)),
			FVector::Dist(Seated, ClipPelvis) < 1.0);

		TestTrue(*FString::Printf(TEXT("%s: the player leaves the seat"), Graph.Name), ICGFSeatOccupantInterface::Execute_LeaveSeat(Player, FTransform(Start)));
		Player->GetCharacterMovement()->DisableMovement();
		Tick(W.World, 30);
		TestTrue(*FString::Printf(TEXT("%s: on foot again the pelvis is away from the clip's (%.1f cm)"), Graph.Name, FVector::Dist(PelvisOf(Mesh), ClipPelvis)),
			FVector::Dist(PelvisOf(Mesh), ClipPelvis) > 10.0);
	}
	return true;
}

#endif // WITH_AUTOMATION_TESTS
