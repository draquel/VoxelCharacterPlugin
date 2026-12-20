// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Testing/VCTestWorld.h"

#if WITH_AUTOMATION_TESTS

#include "AbilitySystemComponent.h"
#include "Combat/VCCombatComponent.h"
#include "Combat/VCCombatStatics.h"
#include "Components/CapsuleComponent.h"
#include "Core/VCCharacterBase.h"
#include "Core/VCPlayerController.h"
#include "Core/VCPlayerState.h"
#include "Core/VCTypes.h"
#include "Engine/World.h"
#include "Interfaces/CGFSeatInterface.h"
#include "Interfaces/CGFSeatOccupantInterface.h"
#include "Movement/VCMovementComponent.h"
#include "Tags/CGFGameplayTags.h"
#include "Testing/VCTestSeat.h"
#include "Types/CGFSeatTypes.h"

// A character in a seat (D298): the real character, attached to the seat's place on every machine, its movement and
// its own collision off; and every way out of the seat, asked for or not.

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
};

namespace VCSeatTests
{
	constexpr float Dt = 1.f / 60.f;
	const FVector Start(0.0, 0.0, 1000.0);

	/** A character with nobody in control of it. */
	AVCCharacterBase* SpawnBody(UWorld* World, const FVector& At)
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
	AVCCharacterBase* SpawnPlayer(UWorld* World, const FVector& At)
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
		return Body;
	}

	/** A seat on a plain actor a test moves: an occupant sits a little off its root, turned 30 degrees, and stands 3 m to its left on leaving. */
	UVCTestSeat* SpawnSeat(UWorld* World, const FVector& At, FGameplayTag Role = CGFGameplayTags::State_Seated_Passenger)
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

	bool Near(const FTransform& A, const FTransform& B)
	{
		return FVector::Dist(A.GetLocation(), B.GetLocation()) < 0.1 && FMath::RadiansToDegrees(A.GetRotation().AngularDistance(B.GetRotation())) < 0.1;
	}

	FCGFSeatRef RefOf(const UVCTestSeat* Seat)
	{
		FCGFSeatRef Ref;
		Ref.SeatOwner = Seat->GetOwner();
		Ref.SeatName = Seat->SeatName;
		Ref.Role = Seat->Role;
		return Ref;
	}

	void Tick(UWorld* World, int32 Frames = 1)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			++GFrameCounter; // a tick function runs once per engine frame
			World->Tick(LEVELTICK_All, Dt);
		}
	}

	int32 Mode(const AVCCharacterBase* Character)
	{
		return static_cast<int32>(Character->GetCharacterMovement()->MovementMode);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatEnterAttachesTest, "VoxelCharacter.Seat.EnterAttaches", VC_SEAT_TEST_FLAGS)
bool FVCSeatEnterAttachesTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatEnterWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
	UVCMovementComponent* Move = Player ? Cast<UVCMovementComponent>(Player->GetCharacterMovement()) : nullptr;
	if (!TestNotNull(TEXT("The player spawns with the voxel movement"), Move) || !TestNotNull(TEXT("The seat spawns"), Seat))
	{
		return false;
	}
	const UCapsuleComponent* Capsule = Player->GetCapsuleComponent();
	AActor* Owner = Seat->GetOwner();
	TestFalse(TEXT("On foot the character is not seated"), Player->IsSeatedNow() || ICGFSeatOccupantInterface::Execute_IsSeated(Player) || Move->IsSeated());
	TestNull(TEXT("and occupies no seat"), ICGFSeatOccupantInterface::Execute_GetOccupiedSeat(Player));
	float Radius = 0.f;
	float HalfHeight = 0.f;
	ICGFSeatOccupantInterface::Execute_GetStandingSize(Player, Radius, HalfHeight);
	TestTrue(*FString::Printf(TEXT("Its standing size is its capsule's (%.0f, %.0f)"), Radius, HalfHeight), Radius > 10.f && HalfHeight >= Radius);

	TestTrue(TEXT("The character takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	TestTrue(TEXT("The capsule is attached to what the seat names"), Capsule->GetAttachParent() == Owner->GetRootComponent());
	TestTrue(TEXT("at the seat's place"), Near(Capsule->GetRelativeTransform(), Seat->RelativeTransform));
	TestEqual(TEXT("The movement mode is none"), Mode(Player), static_cast<int32>(MOVE_None));
	TestTrue(TEXT("The movement component knows it is seated"), Move->IsSeated());
	TestTrue(TEXT("The velocity is cleared"), Move->Velocity.IsZero());
	TestEqual(TEXT("The capsule's collision is off"), static_cast<int32>(Capsule->GetCollisionEnabled()), static_cast<int32>(ECollisionEnabled::NoCollision));
	const FCGFSeatRef& Ref = Player->GetSeatRef();
	TestTrue(TEXT("The replicated seat is the seat's owner, its name and its role"), Ref.SeatOwner == Owner && Ref.SeatName == Seat->SeatName && Ref.Role == Seat->Role && Ref.IsSet());
	TestTrue(TEXT("The character is seated"), Player->IsSeatedNow() && ICGFSeatOccupantInterface::Execute_IsSeated(Player));
	TestTrue(TEXT("in that seat"), ICGFSeatOccupantInterface::Execute_GetOccupiedSeat(Player) == Seat);
	TestTrue(TEXT("with the seat's role"), Player->GetSeatRole() == Seat->Role);
	TestFalse(TEXT("and shown"), Player->IsHidden());
	TestTrue(TEXT("On the server the client's reported place is not checked while it sits"), Move->bIgnoreClientMovementErrorChecksAndCorrection);

	// Nothing puts a seated character's movement back on but its leaving.
	Move->SetDefaultMovementMode();
	Move->SetMovementMode(MOVE_Walking);
	TestEqual(TEXT("A movement mode asked for while seated is not taken"), Mode(Player), static_cast<int32>(MOVE_None));

	// The seat travels and turns: the character with it.
	Owner->SetActorLocationAndRotation(Start + FVector(1500.0, 0.0, 0.0), FRotator(0.0, 90.0, 0.0));
	TestTrue(TEXT("The character's place is the owner's applied to the seat's"), Near(Player->GetActorTransform(), Seat->RelativeTransform * Owner->GetActorTransform()));
	Tick(W.World, 5);
	TestTrue(TEXT("and stays so over frames"), Near(Player->GetActorTransform(), Seat->RelativeTransform * Owner->GetActorTransform()));
	TestTrue(TEXT("still attached"), Capsule->GetAttachParent() == Owner->GetRootComponent() && Player->IsSeatedNow());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatEnterRefusedTest, "VoxelCharacter.Seat.EnterRefused", VC_SEAT_TEST_FLAGS)
bool FVCSeatEnterRefusedTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatRefusedWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	AVCCharacterBase* Dead = SpawnPlayer(W.World, Start + FVector(0.0, 300.0, 0.0));
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
	UVCTestSeat* Other = SpawnSeat(W.World, Start + FVector(900.0, 0.0, 0.0));
	if (!TestNotNull(TEXT("The player spawns"), Player) || !TestNotNull(TEXT("The second player spawns"), Dead) || !TestNotNull(TEXT("The seats spawn"), Seat) || !Other)
	{
		return false;
	}
	const auto Unchanged = [this](const AVCCharacterBase* Character, const FTransform& Before, const TCHAR* What)
	{
		TestTrue(*FString::Printf(TEXT("%s: not seated"), What), !Character->IsSeatedNow() && !Character->GetSeatRef().IsSet());
		TestNull(*FString::Printf(TEXT("%s: not attached"), What), Character->GetCapsuleComponent()->GetAttachParent());
		TestTrue(*FString::Printf(TEXT("%s: where it was"), What), Near(Character->GetActorTransform(), Before));
		TestTrue(*FString::Printf(TEXT("%s: its collision as it was"), What), Character->GetActorEnableCollision());
		TestTrue(*FString::Printf(TEXT("%s: its movement on"), What), Mode(Character) != static_cast<int32>(MOVE_None));
	};
	const FTransform Before = Player->GetActorTransform();
	TestFalse(TEXT("No seat is refused"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, nullptr));
	Unchanged(Player, Before, TEXT("No seat"));
	TestFalse(TEXT("An object that is no seat is refused"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Dead));
	Unchanged(Player, Before, TEXT("No seat's object"));

	// Dead.
	AddExpectedMessage(TEXT("no respawn will be scheduled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Dead->CombatComponent->Kill(UVCCombatStatics::MakeDamageContext(nullptr, nullptr, 1000.f, FGameplayTag(), true));
	TestTrue(TEXT("The second player is dead"), Dead->IsIncapacitated());
	TestFalse(TEXT("A dead character is refused"), ICGFSeatOccupantInterface::Execute_EnterSeat(Dead, Seat));
	TestTrue(TEXT("and is not seated"), !Dead->IsSeatedNow() && Dead->GetCapsuleComponent()->GetAttachParent() == nullptr);

	// Already seated.
	TestTrue(TEXT("The player takes a seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	const FTransform Seated = Player->GetCapsuleComponent()->GetRelativeTransform();
	TestFalse(TEXT("A second seat is refused"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Other));
	TestFalse(TEXT("The same seat again is refused"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	TestTrue(TEXT("It still sits in the first"), ICGFSeatOccupantInterface::Execute_GetOccupiedSeat(Player) == Seat
		&& Player->GetCapsuleComponent()->GetAttachParent() == Seat->GetOwner()->GetRootComponent() && Near(Player->GetCapsuleComponent()->GetRelativeTransform(), Seated));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatLeaveRestoresTest, "VoxelCharacter.Seat.LeaveRestores", VC_SEAT_TEST_FLAGS)
bool FVCSeatLeaveRestoresTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatLeaveWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
	UVCMovementComponent* Move = Player ? Cast<UVCMovementComponent>(Player->GetCharacterMovement()) : nullptr;
	if (!TestNotNull(TEXT("The player spawns with the voxel movement"), Move) || !TestNotNull(TEXT("The seat spawns"), Seat))
	{
		return false;
	}
	UCapsuleComponent* Capsule = Player->GetCapsuleComponent();
	AController* Controller = Player->GetController();
	const FName Profile = Capsule->GetCollisionProfileName();
	const ECollisionEnabled::Type Enabled = Capsule->GetCollisionEnabled();
	const int32 ModeOnFoot = Mode(Player);
	const bool bIgnoredErrors = Move->bIgnoreClientMovementErrorChecksAndCorrection;
	TestTrue(TEXT("On foot the movement is on"), ModeOnFoot != static_cast<int32>(MOVE_None));
	TestFalse(TEXT("Before any seat the controller's input is not ignored"), Controller->IsMoveInputIgnored() || Controller->IsLookInputIgnored());
	TestFalse(TEXT("A leave with no seat is refused"), ICGFSeatOccupantInterface::Execute_LeaveSeat(Player, Seat->StandAt));

	for (int32 Cycle = 0; Cycle < 2; ++Cycle)
	{
		const TCHAR* Which = Cycle == 0 ? TEXT("first cycle") : TEXT("second cycle");
		TestTrue(*FString::Printf(TEXT("%s: the character takes the seat"), Which), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
		Tick(W.World, 2);
		TestTrue(*FString::Printf(TEXT("%s: the character leaves it"), Which), ICGFSeatOccupantInterface::Execute_LeaveSeat(Player, Seat->StandAt));
		TestNull(*FString::Printf(TEXT("%s: nothing is its attach parent"), Which), Capsule->GetAttachParent());
		TestTrue(*FString::Printf(TEXT("%s: it stands where it was told (%s)"), Which, *Player->GetActorLocation().ToString()), Near(Player->GetActorTransform(), Seat->StandAt));
		TestEqual(*FString::Printf(TEXT("%s: the movement mode is the one it had on foot"), Which), Mode(Player), ModeOnFoot);
		TestEqual(*FString::Printf(TEXT("%s: the capsule's collision is as it was"), Which), static_cast<int32>(Capsule->GetCollisionEnabled()), static_cast<int32>(Enabled));
		TestEqual(*FString::Printf(TEXT("%s: with the profile it had"), Which), Capsule->GetCollisionProfileName(), Profile);
		TestTrue(*FString::Printf(TEXT("%s: the actor's collision is on"), Which), Player->GetActorEnableCollision());
		TestFalse(*FString::Printf(TEXT("%s: the replicated seat is empty"), Which), Player->GetSeatRef().IsSet() || Player->IsSeatedNow());
		TestNull(*FString::Printf(TEXT("%s: it occupies no seat"), Which), ICGFSeatOccupantInterface::Execute_GetOccupiedSeat(Player));
		TestFalse(*FString::Printf(TEXT("%s: it is not hidden"), Which), Player->IsHidden());
		TestFalse(*FString::Printf(TEXT("%s: the movement component is not seated"), Which), Move->IsSeated());
		TestTrue(*FString::Printf(TEXT("%s: the server checks the client's place as it did"), Which), static_cast<bool>(Move->bIgnoreClientMovementErrorChecksAndCorrection) == bIgnoredErrors);
		TestFalse(*FString::Printf(TEXT("%s: the controller's move input is not ignored"), Which), Controller->IsMoveInputIgnored());
		TestFalse(*FString::Printf(TEXT("%s: nor its look input"), Which), Controller->IsLookInputIgnored());
		TestFalse(*FString::Printf(TEXT("%s: a second leave is refused"), Which), ICGFSeatOccupantInterface::Execute_LeaveSeat(Player, Seat->StandAt));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatTagsTest, "VoxelCharacter.Seat.Tags", VC_SEAT_TEST_FLAGS)
bool FVCSeatTagsTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatTagsWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCTestSeat* DriverSeat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0), CGFGameplayTags::State_Seated_Driver);
	UVCTestSeat* PassengerSeat = SpawnSeat(W.World, Start + FVector(900.0, 0.0, 0.0));
	const UAbilitySystemComponent* Abilities = Player ? Player->GetAbilitySystemComponent() : nullptr;
	if (!TestNotNull(TEXT("The player has an ability system"), Abilities) || !TestNotNull(TEXT("The seats spawn"), DriverSeat) || !PassengerSeat)
	{
		return false;
	}
	const FGameplayTag Seated = CGFGameplayTags::State_Seated;
	const FGameplayTag Driver = CGFGameplayTags::State_Seated_Driver;
	const FGameplayTag Passenger = CGFGameplayTags::State_Seated_Passenger;
	TestFalse(TEXT("On foot: no seated tag"), Abilities->HasMatchingGameplayTag(Seated));
	TestTrue(TEXT("The player takes the driver's seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, DriverSeat));
	TestTrue(TEXT("Seated: the seated tag"), Abilities->HasMatchingGameplayTag(Seated));
	TestTrue(TEXT("and the driver's"), Abilities->HasMatchingGameplayTag(Driver));
	TestFalse(TEXT("not the passenger's"), Abilities->HasMatchingGameplayTag(Passenger));
	TestTrue(TEXT("The player leaves"), ICGFSeatOccupantInterface::Execute_LeaveSeat(Player, DriverSeat->StandAt));
	TestFalse(TEXT("On foot again: no seated tag"), Abilities->HasMatchingGameplayTag(Seated));
	TestFalse(TEXT("nor the driver's"), Abilities->HasMatchingGameplayTag(Driver));

	TestTrue(TEXT("The player takes a passenger's seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, PassengerSeat));
	TestTrue(TEXT("Seated: the passenger's tag"), Abilities->HasMatchingGameplayTag(Passenger) && Abilities->HasMatchingGameplayTag(Seated));
	TestFalse(TEXT("not the driver's"), Abilities->HasMatchingGameplayTag(Driver));
	TestTrue(TEXT("The player leaves"), ICGFSeatOccupantInterface::Execute_LeaveSeat(Player, PassengerSeat->StandAt));
	TestEqual(TEXT("No seated tag is left over"), Abilities->GetTagCount(Seated), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatVelocityTest, "VoxelCharacter.Seat.Velocity", VC_SEAT_TEST_FLAGS)
bool FVCSeatVelocityTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatVelocityWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
	if (!TestNotNull(TEXT("The player spawns"), Player) || !TestNotNull(TEXT("The seat spawns"), Seat))
	{
		return false;
	}
	UCharacterMovementComponent* Move = Player->GetCharacterMovement();
	Move->Velocity = FVector(120.0, 0.0, 0.0);
	TestTrue(TEXT("On foot the character's velocity is its movement's"), Player->GetVelocity().Equals(FVector(120.0, 0.0, 0.0)));
	Seat->Velocity = FVector(1500.0, 0.0, 0.0);
	TestTrue(TEXT("The player takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	TestTrue(TEXT("Seated, the character's velocity is its seat's"), Player->GetVelocity().Equals(FVector(1500.0, 0.0, 0.0)));
	TestTrue(TEXT("and its movement has none"), Move->Velocity.IsZero());
	TestTrue(TEXT("The player leaves"), ICGFSeatOccupantInterface::Execute_LeaveSeat(Player, Seat->StandAt));
	TestTrue(TEXT("On foot again it is the movement's"), Player->GetVelocity().Equals(Move->Velocity));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatFaceRotationHeldTest, "VoxelCharacter.Seat.FaceRotationHeld", VC_SEAT_TEST_FLAGS)
bool FVCSeatFaceRotationHeldTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatFaceWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
	if (!TestNotNull(TEXT("The player spawns"), Player) || !TestNotNull(TEXT("The seat spawns"), Seat))
	{
		return false;
	}
	Player->bUseControllerRotationYaw = true;
	Player->FaceRotation(FRotator(0.0, 90.0, 0.0), 0.016f);
	TestTrue(TEXT("On foot the body turns to the view"), FMath::Abs(FRotator::NormalizeAxis(Player->GetActorRotation().Yaw - 90.0)) < 0.1);
	TestTrue(TEXT("The player takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	Player->bUseControllerRotationYaw = true;
	const FQuat Before = Player->GetCapsuleComponent()->GetRelativeTransform().GetRotation();
	Player->FaceRotation(FRotator(0.0, -120.0, 0.0), 0.016f);
	Player->GetController()->SetControlRotation(FRotator(0.0, 170.0, 0.0));
	Tick(W.World, 3);
	TestTrue(TEXT("Seated, the body keeps its seat's facing whatever the view does"),
		FMath::RadiansToDegrees(Before.AngularDistance(Player->GetCapsuleComponent()->GetRelativeTransform().GetRotation())) < 0.1);
	TestTrue(TEXT("and its place"), Near(Player->GetCapsuleComponent()->GetRelativeTransform(), Seat->RelativeTransform));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatLateSeatTest, "VoxelCharacter.Seat.LateSeat", VC_SEAT_TEST_FLAGS)
bool FVCSeatLateSeatTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	// A client hears that a character sits before the vehicle (or its seat) has reached it: the character is hidden
	// there, not shown standing where the server last had it on foot, until the seat is there.
	for (const ENetRole Role : { ROLE_SimulatedProxy, ROLE_AutonomousProxy })
	{
		VCTesting::FPlayWorld W(TEXT("VCSeatLateWorld"), /*bDestroyActorsFirst=*/true);
		AVCCharacterBase* Copy = SpawnBody(W.World, Start);
		UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
		if (!TestNotNull(TEXT("The character spawns"), Copy) || !TestNotNull(TEXT("The seat spawns"), Seat))
		{
			return false;
		}
		Copy->SetRole(Role);
		FCGFSeatRef Ref = RefOf(Seat);
		Ref.SeatOwner = nullptr;
		FVCSeatTestAccess::ReceiveSeatRef(*Copy, Ref);
		TestTrue(TEXT("The seat is known by name before its owner is"), Copy->IsSeatedNow());
		TestTrue(TEXT("The character is hidden until its seat is there"), Copy->IsHidden());
		TestEqual(TEXT("Its movement mode is none"), Mode(Copy), static_cast<int32>(MOVE_None));
		TestNull(TEXT("It is attached to nothing yet"), Copy->GetCapsuleComponent()->GetAttachParent());
		Tick(W.World, 3);
		TestTrue(TEXT("It stays hidden while the owner is missing"), Copy->IsHidden() && !FVCSeatTestAccess::IsSeatApplied(*Copy));

		FVCSeatTestAccess::ResolveSeatOwner(*Copy, Seat->GetOwner());
		Tick(W.World, 1);
		TestTrue(TEXT("Once the owner is there the character is attached to it"), Copy->GetCapsuleComponent()->GetAttachParent() == Seat->GetOwner()->GetRootComponent());
		TestTrue(TEXT("at the seat's place"), Near(Copy->GetCapsuleComponent()->GetRelativeTransform(), Seat->RelativeTransform));
		TestFalse(TEXT("and shown"), Copy->IsHidden());
		TestEqual(TEXT("its movement still off"), Mode(Copy), static_cast<int32>(MOVE_None));
		TestFalse(TEXT("A copy sets nothing of the server's"), Copy->GetCharacterMovement()->bIgnoreClientMovementErrorChecksAndCorrection);

		// The owner leaves this client again (out of its range) while the character stays: hidden again, not left
		// standing in the air where the car was.
		Seat->GetOwner()->Destroy();
		Tick(W.World, 2);
		TestTrue(TEXT("The seat's owner gone from this machine: the character is hidden again"), Copy->IsHidden() && Copy->IsSeatedNow());
		TestEqual(TEXT("and still does not move"), Mode(Copy), static_cast<int32>(MOVE_None));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatLeaveOrderTest, "VoxelCharacter.Seat.LeaveOrder", VC_SEAT_TEST_FLAGS)
bool FVCSeatLeaveOrderTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	// The leave reaches the owning client in two pieces, the place to stand and the cleared seat, in either order.
	for (const bool bPlaceFirst : { true, false })
	{
		VCTesting::FPlayWorld W(TEXT("VCSeatLeaveOrderWorld"), /*bDestroyActorsFirst=*/true);
		AVCCharacterBase* Copy = SpawnBody(W.World, Start);
		UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
		if (!TestNotNull(TEXT("The character spawns"), Copy) || !TestNotNull(TEXT("The seat spawns"), Seat))
		{
			return false;
		}
		Copy->SetRole(ROLE_AutonomousProxy);
		FVCSeatTestAccess::ReceiveSeatRef(*Copy, RefOf(Seat));
		TestTrue(TEXT("The copy sits"), FVCSeatTestAccess::IsSeatApplied(*Copy) && Copy->GetCapsuleComponent()->GetAttachParent() == Seat->GetOwner()->GetRootComponent());
		const TCHAR* Order = bPlaceFirst ? TEXT("place first") : TEXT("cleared seat first");
		if (bPlaceFirst)
		{
			Copy->Client_StandAt_Implementation(Seat->StandAt);
			TestTrue(*FString::Printf(TEXT("%s: the place alone leaves it seated"), Order), Copy->IsSeatedNow() && FVCSeatTestAccess::IsSeatApplied(*Copy));
			Tick(W.World, 2);
			FVCSeatTestAccess::ReceiveSeatRef(*Copy, FCGFSeatRef());
		}
		else
		{
			FVCSeatTestAccess::ReceiveSeatRef(*Copy, FCGFSeatRef());
			// Until it knows where to stand its own collision stays off: it is still where the car is.
			TestFalse(*FString::Printf(TEXT("%s: before the place comes its collision is still off"), Order), Copy->GetActorEnableCollision());
			Tick(W.World, 2);
			Copy->Client_StandAt_Implementation(Seat->StandAt);
		}
		TestNull(*FString::Printf(TEXT("%s: detached"), Order), Copy->GetCapsuleComponent()->GetAttachParent());
		TestTrue(*FString::Printf(TEXT("%s: at the place (%s)"), Order, *Copy->GetActorLocation().ToString()), Near(Copy->GetActorTransform(), Seat->StandAt));
		TestFalse(*FString::Printf(TEXT("%s: shown"), Order), Copy->IsHidden());
		TestTrue(*FString::Printf(TEXT("%s: its movement on"), Order), Mode(Copy) != static_cast<int32>(MOVE_None));
		TestTrue(*FString::Printf(TEXT("%s: its collision on"), Order), Copy->GetActorEnableCollision());
		TestFalse(*FString::Printf(TEXT("%s: not seated"), Order), Copy->IsSeatedNow() || FVCSeatTestAccess::IsSeatApplied(*Copy));
	}

	// The place never comes: after a second the character is let go where it is.
	AddExpectedMessage(TEXT("was not told where to stand"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	{
		VCTesting::FPlayWorld W(TEXT("VCSeatLeaveOrderWorld"), /*bDestroyActorsFirst=*/true);
		AVCCharacterBase* Copy = SpawnBody(W.World, Start);
		UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
		if (!TestNotNull(TEXT("The character spawns"), Copy) || !TestNotNull(TEXT("The seat spawns"), Seat))
		{
			return false;
		}
		Copy->SetRole(ROLE_AutonomousProxy);
		FVCSeatTestAccess::ReceiveSeatRef(*Copy, RefOf(Seat));
		FVCSeatTestAccess::ReceiveSeatRef(*Copy, FCGFSeatRef());
		Tick(W.World, 30);
		TestFalse(TEXT("Half a second without the place: still held"), Copy->GetActorEnableCollision());
		Tick(W.World, 45);
		TestTrue(TEXT("Over a second without it: let go"), Copy->GetActorEnableCollision() && Mode(Copy) != static_cast<int32>(MOVE_None)
			&& Copy->GetCapsuleComponent()->GetAttachParent() == nullptr);
	}

	// Somebody else's character (a simulated copy) gets no place of its own: the cleared seat lets it go at once, and
	// the engine's movement replication puts it where the server has it.
	{
		VCTesting::FPlayWorld W(TEXT("VCSeatLeaveOrderWorld"), /*bDestroyActorsFirst=*/true);
		AVCCharacterBase* Copy = SpawnBody(W.World, Start);
		UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
		if (!TestNotNull(TEXT("The character spawns"), Copy) || !TestNotNull(TEXT("The seat spawns"), Seat))
		{
			return false;
		}
		Copy->SetRole(ROLE_SimulatedProxy);
		FVCSeatTestAccess::ReceiveSeatRef(*Copy, RefOf(Seat));
		TestTrue(TEXT("A simulated copy sits"), FVCSeatTestAccess::IsSeatApplied(*Copy));
		FVCSeatTestAccess::ReceiveSeatRef(*Copy, FCGFSeatRef());
		TestTrue(TEXT("A simulated copy is let go by the cleared seat alone"), Copy->GetActorEnableCollision() && Copy->GetCapsuleComponent()->GetAttachParent() == nullptr
			&& Mode(Copy) != static_cast<int32>(MOVE_None) && !Copy->IsHidden());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatSeatGoneTest, "VoxelCharacter.Seat.SeatGone", VC_SEAT_TEST_FLAGS)
bool FVCSeatSeatGoneTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatGoneWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
	if (!TestNotNull(TEXT("The player spawns"), Player) || !TestNotNull(TEXT("The seat spawns"), Seat))
	{
		return false;
	}
	AActor* Owner = Seat->GetOwner();
	// The owner lies on its side when it goes, so the seated body is far from upright.
	Owner->SetActorRotation(FRotator(0.0, 40.0, 80.0));
	TestTrue(TEXT("The player takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	const FVector Place = Player->GetActorLocation();
	TestTrue(TEXT("Seated in a tipped seat the body is tipped"), FMath::Abs(Player->GetActorUpVector().Z) < 0.5);
	Owner->Destroy();
	Tick(W.World, 1);
	TestFalse(TEXT("The seat gone with no call: the character is no longer seated"), Player->IsSeatedNow() || Player->GetSeatRef().IsSet());
	TestNull(TEXT("It is attached to nothing"), Player->GetCapsuleComponent()->GetAttachParent());
	TestTrue(*FString::Printf(TEXT("It stands where it was (%.1f cm off)"), FVector::Dist(Player->GetActorLocation(), Place)), FVector::Dist(Player->GetActorLocation(), Place) < 5.0);
	const UCharacterMovementComponent* Move = Player->GetCharacterMovement();
	TestTrue(TEXT("upright in the movement's gravity frame"), Player->GetActorUpVector().Equals(-Move->GetGravityDirection(), 0.001));
	TestTrue(TEXT("Its movement is on"), Mode(Player) != static_cast<int32>(MOVE_None));
	TestTrue(TEXT("and its collision"), Player->GetActorEnableCollision());
	const UAbilitySystemComponent* Abilities = Player->GetAbilitySystemComponent();
	TestTrue(TEXT("and no seated tag is left"), Abilities && !Abilities->HasMatchingGameplayTag(CGFGameplayTags::State_Seated));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatDiesSeatedTest, "VoxelCharacter.Seat.DiesSeated", VC_SEAT_TEST_FLAGS)
bool FVCSeatDiesSeatedTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	AddExpectedMessage(TEXT("no respawn will be scheduled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	for (const bool bDowned : { false, true })
	{
		VCTesting::FPlayWorld W(TEXT("VCSeatDiesWorld"), /*bDestroyActorsFirst=*/true);
		AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
		UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0), CGFGameplayTags::State_Seated_Driver);
		if (!TestNotNull(TEXT("The player spawns"), Player) || !TestNotNull(TEXT("The seat spawns"), Seat))
		{
			return false;
		}
		// A seat that lets nobody out who asks: dying does not ask.
		Seat->bMayLeave = false;
		TestTrue(TEXT("The player takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
		const FCGFDamageContext Blow = UVCCombatStatics::MakeDamageContext(nullptr, nullptr, 1000.f, FGameplayTag(), true);
		const TCHAR* How = bDowned ? TEXT("downed") : TEXT("dead");
		if (bDowned)
		{
			Player->CombatComponent->OnDowned.Broadcast(Blow);
		}
		else
		{
			Player->CombatComponent->Kill(Blow);
		}
		TestEqual(*FString::Printf(TEXT("%s: the seat was asked for a forced leave once"), How), Seat->ForcedLeaveRequests, 1);
		TestEqual(*FString::Printf(TEXT("%s: and for no other"), How), Seat->LeaveRequests, 0);
		TestFalse(*FString::Printf(TEXT("%s: the character is no longer seated"), How), Player->IsSeatedNow());
		TestNull(*FString::Printf(TEXT("%s: nor attached"), How), Player->GetCapsuleComponent()->GetAttachParent());
		TestTrue(*FString::Printf(TEXT("%s: it lies where the seat put it out"), How), FVector::Dist(Player->GetActorLocation(), Seat->StandAt.GetLocation()) < 50.0);
		TestFalse(*FString::Printf(TEXT("%s: it is out of the seat before it is a corpse"), How), Player->IsCorpse());
		const UAbilitySystemComponent* Abilities = Player->GetAbilitySystemComponent();
		TestTrue(*FString::Printf(TEXT("%s: no seated tag is left"), How), Abilities && !Abilities->HasMatchingGameplayTag(CGFGameplayTags::State_Seated));
		TestEqual(*FString::Printf(TEXT("%s: its movement is off, as a body's is"), How), Mode(Player), static_cast<int32>(MOVE_None));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatControllerGoesTest, "VoxelCharacter.Seat.ControllerGoes", VC_SEAT_TEST_FLAGS)
bool FVCSeatControllerGoesTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatControllerWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
	if (!TestNotNull(TEXT("The player spawns"), Player) || !TestNotNull(TEXT("The seat spawns"), Seat))
	{
		return false;
	}
	AVCPlayerController* Controller = Cast<AVCPlayerController>(Player->GetController());
	AVCPlayerState* State = Player->GetPlayerState<AVCPlayerState>();
	if (!TestNotNull(TEXT("The player has its controller"), Controller) || !TestNotNull(TEXT("and its state"), State))
	{
		return false;
	}
	Seat->bMayLeave = false;
	TestTrue(TEXT("The player takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	// The player's connection goes: the engine takes the pawn out of the game.
	static_cast<APlayerController*>(Controller)->PawnLeavingGame();
	TestEqual(TEXT("The seat was asked for a forced leave once"), Seat->ForcedLeaveRequests, 1);
	FVCPlayerSaveState Saved;
	State->ExportSaveState(Saved);
	TestTrue(TEXT("The player's last place is known"), Saved.bHasLastTransform);
	TestTrue(*FString::Printf(TEXT("and is where the seat put it out (%s)"), *Saved.LastTransform.GetLocation().ToString()), Near(Saved.LastTransform, Seat->StandAt));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatSavePlaceTest, "VoxelCharacter.Seat.SavePlace", VC_SEAT_TEST_FLAGS)
bool FVCSeatSavePlaceTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatSaveWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(500.0, 0.0, 0.0));
	AVCPlayerState* State = Player ? Player->GetPlayerState<AVCPlayerState>() : nullptr;
	if (!TestNotNull(TEXT("The player has its state"), State) || !TestNotNull(TEXT("The seat spawns"), Seat))
	{
		return false;
	}
	FVCPlayerSaveState OnFoot;
	State->ExportSaveState(OnFoot);
	TestTrue(TEXT("On foot a save writes where the character is"), OnFoot.bHasLastTransform && Near(OnFoot.LastTransform, Player->GetActorTransform()));
	TestTrue(TEXT("which is what the character says it would save"), Near(Player->GetSaveTransform(), Player->GetActorTransform()));

	TestTrue(TEXT("The player takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	FVCPlayerSaveState Seated;
	State->ExportSaveState(Seated);
	TestTrue(*FString::Printf(TEXT("Seated, a save writes where the seat would put it out (%s)"), *Seated.LastTransform.GetLocation().ToString()),
		Seated.bHasLastTransform && Near(Seated.LastTransform, Seat->StandAt));
	TestFalse(TEXT("not the place in the seat"), Near(Seated.LastTransform, Player->GetActorTransform()));
	TestTrue(TEXT("The save leaves the player seated"), Player->IsSeatedNow() && Seat->LeaveRequests == 0 && Seat->ForcedLeaveRequests == 0);
	return true;
}

#endif // WITH_AUTOMATION_TESTS
