// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Testing/VCTestWorld.h"

#if WITH_AUTOMATION_TESTS && WITH_INTERACTION_PLUGIN

#include "Components/InteractableComponent.h"
#include "Components/InteractionComponent.h"
#include "Interfaces/CGFSeatOccupantInterface.h"
#include "Types/CGFInteractionTypes.h"
#include "VCSeatTestSupport.h"

// The character's two interact keys (E and G): a press uses what the targeted point offers on that key, a hold option
// runs for as long as the key is down, and a seated character's first key is its way out and nothing else. The tests
// name the target themselves and tick the interaction component by hand: the world is never ticked, so the detection
// timer never replaces the target.
namespace VCInteractKeyTests
{
	using namespace VCSeatTests;

	/** A point 1 m in front of the player's start, with no options yet. */
	UInteractableComponent* SpawnPoint(UWorld* World)
	{
		AActor* Owner = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Owner, TEXT("Root"));
		Owner->SetRootComponent(Root);
		Root->RegisterComponent();
		Owner->SetActorLocation(Start + FVector(100.0, 0.0, 0.0));
		UInteractableComponent* Point = NewObject<UInteractableComponent>(Owner, TEXT("Point"));
		Point->RegisterComponent();
		return Point;
	}

	void AddOption(UInteractableComponent* Point, FGameplayTag Type, bool bAlternateKey, float HoldSeconds)
	{
		FInteractionOption Option;
		Option.InteractionType = Type;
		Option.bAlternateKey = bAlternateKey;
		Option.bRequiresHold = HoldSeconds > 0.f;
		Option.HoldDuration = HoldSeconds;
		Point->InteractionOptions.Add(Option);
	}

	void Hold(UInteractionComponent* Interaction, float Seconds)
	{
		static_cast<UActorComponent*>(Interaction)->TickComponent(Seconds, LEVELTICK_All, nullptr);
	}

	int32 State(const UInteractionComponent* Interaction)
	{
		return static_cast<int32>(Interaction->ChanneledState);
	}

	constexpr int32 Idle = static_cast<int32>(EChanneledState::Idle);
	constexpr int32 Channeling = static_cast<int32>(EChanneledState::Channeling);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCInteractHoldFromKeyTest, "VoxelCharacter.Interact.HoldFromKey", VC_SEAT_TEST_FLAGS)
bool FVCInteractHoldFromKeyTest::RunTest(const FString& Parameters)
{
	using namespace VCInteractKeyTests;
	VCTesting::FPlayWorld W(TEXT("VCInteractHoldWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UInteractionComponent* Interaction = Player ? Player->FindComponentByClass<UInteractionComponent>() : nullptr;
	if (!TestNotNull(TEXT("The player has an interaction component"), Interaction))
	{
		return false;
	}

	// A point whose first key's option is a hold of 1 s.
	UInteractableComponent* Pump = SpawnPoint(W.World);
	AddOption(Pump, CGFGameplayTags::Interaction_Type_Use, false, 1.f);
	int32 Calls = 0;
	Pump->InteractionHandler = [&Calls](AActor*, FGameplayTag) { ++Calls; return EInteractionResult::Success; };
	Interaction->CurrentBestTarget = Pump;

	FVCSeatTestAccess::Interact(*Player);
	TestEqual(TEXT("The key's press starts the hold"), State(Interaction), Channeling);
	Hold(Interaction, 0.5f);
	FVCSeatTestAccess::InteractReleased(*Player);
	TestEqual(TEXT("The key's release ends it"), State(Interaction), Idle);
	Hold(Interaction, 1.f);
	TestEqual(TEXT("The handler never ran"), Calls, 0);

	FVCSeatTestAccess::Interact(*Player);
	Hold(Interaction, 0.6f);
	Hold(Interaction, 0.5f);
	TestEqual(TEXT("Held past its time, the handler ran once"), Calls, 1);
	FVCSeatTestAccess::InteractReleased(*Player);
	TestEqual(TEXT("and letting go changes nothing"), Calls, 1);

	// A point whose option runs at once: the press runs it, with no hold.
	UInteractableComponent* Door = SpawnPoint(W.World);
	AddOption(Door, CGFGameplayTags::Interaction_Type_Open, false, 0.f);
	int32 DoorCalls = 0;
	Door->InteractionHandler = [&DoorCalls](AActor*, FGameplayTag) { ++DoorCalls; return EInteractionResult::Success; };
	Interaction->CurrentBestTarget = Door;
	FVCSeatTestAccess::Interact(*Player);
	TestEqual(TEXT("A press option runs at once"), DoorCalls, 1);
	TestEqual(TEXT("with no hold"), State(Interaction), Idle);
	FVCSeatTestAccess::InteractReleased(*Player);
	TestEqual(TEXT("and once"), DoorCalls, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCInteractAlternateKeyTest, "VoxelCharacter.Interact.AlternateKey", VC_SEAT_TEST_FLAGS)
bool FVCInteractAlternateKeyTest::RunTest(const FString& Parameters)
{
	using namespace VCInteractKeyTests;
	VCTesting::FPlayWorld W(TEXT("VCInteractAlternateWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UInteractionComponent* Interaction = Player ? Player->FindComponentByClass<UInteractionComponent>() : nullptr;
	if (!TestNotNull(TEXT("The player has an interaction component"), Interaction))
	{
		return false;
	}

	// A point with an option on each key: the second key's is a hold.
	UInteractableComponent* Cap = SpawnPoint(W.World);
	AddOption(Cap, CGFGameplayTags::Interaction_Type_Use, false, 0.f);
	AddOption(Cap, CGFGameplayTags::Interaction_Type_Pickup, true, 1.f);
	TArray<FGameplayTag> Ran;
	Cap->InteractionHandler = [&Ran](AActor*, FGameplayTag Type) { Ran.Add(Type); return EInteractionResult::Success; };
	Interaction->CurrentBestTarget = Cap;

	FVCSeatTestAccess::InteractAlt(*Player);
	TestEqual(TEXT("The second key starts the alternate option's hold"), State(Interaction), Channeling);
	FVCSeatTestAccess::InteractReleased(*Player);
	TestEqual(TEXT("The first key's release does not end the second key's hold"), State(Interaction), Channeling);
	Hold(Interaction, 0.6f);
	Hold(Interaction, 0.5f);
	TestTrue(TEXT("Held, the alternate option ran"), Ran.Num() == 1 && Ran[0] == CGFGameplayTags::Interaction_Type_Pickup);
	FVCSeatTestAccess::InteractAlt(*Player);
	Hold(Interaction, 0.5f);
	FVCSeatTestAccess::InteractAltReleased(*Player);
	TestEqual(TEXT("The second key's release ends its hold"), State(Interaction), Idle);
	TestEqual(TEXT("and nothing more ran"), Ran.Num(), 1);
	FVCSeatTestAccess::Interact(*Player);
	TestTrue(TEXT("The first key still runs the first option"), Ran.Num() == 2 && Ran[1] == CGFGameplayTags::Interaction_Type_Use);

	// A point with nothing on the second key: the key does nothing.
	UInteractableComponent* Door = SpawnPoint(W.World);
	AddOption(Door, CGFGameplayTags::Interaction_Type_Open, false, 0.f);
	int32 DoorCalls = 0;
	Door->InteractionHandler = [&DoorCalls](AActor*, FGameplayTag) { ++DoorCalls; return EInteractionResult::Success; };
	Interaction->CurrentBestTarget = Door;
	FVCSeatTestAccess::InteractAlt(*Player);
	FVCSeatTestAccess::InteractAltReleased(*Player);
	TestEqual(TEXT("The second key does nothing at a point with no alternate option"), DoorCalls, 0);
	TestEqual(TEXT("and starts no hold"), State(Interaction), Idle);

	Interaction->CurrentBestTarget = nullptr;
	FVCSeatTestAccess::InteractAlt(*Player);
	TestEqual(TEXT("With no target the second key does nothing"), State(Interaction), Idle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCInteractSeatedTest, "VoxelCharacter.Interact.Seated", VC_SEAT_TEST_FLAGS)
bool FVCInteractSeatedTest::RunTest(const FString& Parameters)
{
	using namespace VCInteractKeyTests;
	VCTesting::FPlayWorld W(TEXT("VCInteractSeatedWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UInteractionComponent* Interaction = Player ? Player->FindComponentByClass<UInteractionComponent>() : nullptr;
	UVCTestSeat* Seat = SpawnSeat(W.World, Start + FVector(60.0, 0.0, 0.0));
	if (!TestNotNull(TEXT("The player has an interaction component"), Interaction) || !TestNotNull(TEXT("The seat spawns"), Seat))
	{
		return false;
	}

	// A point with a hold on each key, within reach of the seat too.
	UInteractableComponent* Cap = SpawnPoint(W.World);
	AddOption(Cap, CGFGameplayTags::Interaction_Type_Use, false, 1.f);
	AddOption(Cap, CGFGameplayTags::Interaction_Type_Pickup, true, 1.f);
	int32 Calls = 0;
	Cap->InteractionHandler = [&Calls](AActor*, FGameplayTag) { ++Calls; return EInteractionResult::Success; };
	Interaction->CurrentBestTarget = Cap;

	// A hold that is running when the character is seated is cancelled.
	FVCSeatTestAccess::Interact(*Player);
	TestEqual(TEXT("On foot the key starts the hold"), State(Interaction), Channeling);
	TestTrue(TEXT("The character takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	TestEqual(TEXT("Taking a seat cancels the hold"), State(Interaction), Idle);
	FVCSeatTestAccess::InteractReleased(*Player);
	Hold(Interaction, 2.f);
	TestEqual(TEXT("and its handler never runs"), Calls, 0);

	// Seated in a seat that keeps its occupant: neither key starts a hold, and the first asks nothing of the server.
	Seat->bMayLeave = false;
	Seat->WhyNot = FText::FromString(TEXT("Stop to get out"));
	Interaction->CurrentBestTarget = Cap;
	FVCSeatTestAccess::Interact(*Player);
	TestEqual(TEXT("Seated, the first key starts no hold"), State(Interaction), Idle);
	TestEqual(TEXT("and sends no request the seat would refuse"), Seat->LeaveRequests, 0);
	FVCSeatTestAccess::InteractReleased(*Player);
	FVCSeatTestAccess::InteractAlt(*Player);
	TestEqual(TEXT("Seated, the second key starts no hold"), State(Interaction), Idle);
	FVCSeatTestAccess::InteractAltReleased(*Player);
	Hold(Interaction, 2.f);
	TestEqual(TEXT("Nothing ran"), Calls, 0);
	TestTrue(TEXT("The occupant stays"), Player->IsSeatedNow());

	// A seat that lets its occupant go: the second key still does nothing, the first is the way out.
	Seat->bMayLeave = true;
	FVCSeatTestAccess::InteractAlt(*Player);
	TestTrue(TEXT("The second key does not leave the seat"), Player->IsSeatedNow() && Seat->LeaveRequests == 0);
	FVCSeatTestAccess::Interact(*Player);
	TestEqual(TEXT("The first key asks the seat to let the occupant go, once"), Seat->LeaveRequests, 1);
	TestFalse(TEXT("The occupant is out"), Player->IsSeatedNow());
	TestEqual(TEXT("and no hold started"), State(Interaction), Idle);
	return true;
}

#endif // WITH_AUTOMATION_TESTS && WITH_INTERACTION_PLUGIN
