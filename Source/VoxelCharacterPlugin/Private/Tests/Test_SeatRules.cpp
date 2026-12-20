// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Testing/VCTestWorld.h"

#if WITH_AUTOMATION_TESTS

#include "Abilities/GameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "Animation/VCActionMontageComponent.h"
#include "Combat/VCBlockAbility.h"
#include "Combat/VCDodgeAbility.h"
#include "Combat/VCMeleeAttackAbility.h"
#include "Combat/VCRangedAttackAbility.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/VCNPCCharacterBase.h"
#include "Core/VCSeatRules.h"
#include "Core/VCTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayEffect.h"
#include "Interfaces/CGFInteractionSourceInterface.h"
#include "Interfaces/CGFSeatOccupantInterface.h"
#include "Movement/VCMovementComponent.h"
#include "Testing/CGFTestGameInstance.h"
#include "VCSeatTestSupport.h"

#if WITH_INVENTORY_PLUGIN
#include "Components/InventoryComponent.h"
#include "Data/CraftingRecipe.h"
#include "Data/Fragments/ItemFragment_Consumable.h"
#include "Data/Fragments/ItemFragment_Placeable.h"
#include "Data/ItemDefinition.h"
#include "Subsystems/CraftingSubsystem.h"
#include "Subsystems/ItemDatabaseSubsystem.h"
#endif
#if WITH_EQUIPMENT_PLUGIN
#include "Components/EquipmentManagerComponent.h"
#include "Data/Fragments/ItemFragment_Equipment.h"
#include "Types/EquipmentSystemTypes.h"
#endif

// What a seat allows (D295): the one rule a client's keys and the server's side of each action both ask, the keys of
// a seated player (the interact key leaves, the look goes to the seat), what ends on entering, and what is shown.

namespace VCSeatRuleTests
{
	bool BlocksSeated(const UClass* AbilityClass)
	{
		const FStructProperty* Property = FindFProperty<FStructProperty>(UGameplayAbility::StaticClass(), TEXT("ActivationBlockedTags"));
		const FGameplayTagContainer* Tags = Property ? Property->ContainerPtrToValuePtr<FGameplayTagContainer>(AbilityClass->GetDefaultObject()) : nullptr;
		return Tags && Tags->HasTagExact(CGFGameplayTags::State_Seated);
	}

	UVCTestSeat* Sit(FAutomationTestBase& Test, AVCCharacterBase* Player, UWorld* World, FGameplayTag Role, const FVector& At)
	{
		UVCTestSeat* Seat = VCSeatTests::SpawnSeat(World, At, Role);
		Test.TestTrue(TEXT("The character takes the seat"), Seat && ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
		return Seat;
	}

	void Stand(FAutomationTestBase& Test, AVCCharacterBase* Player, const UVCTestSeat* Seat)
	{
		Test.TestTrue(TEXT("The character leaves the seat"), ICGFSeatOccupantInterface::Execute_LeaveSeat(Player, Seat->StandAt));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatRulesTest, "VoxelCharacter.Seat.Rules", VC_SEAT_TEST_FLAGS)
bool FVCSeatRulesTest::RunTest(const FString& Parameters)
{
	const UEnum* Actions = StaticEnum<EVCSeatAction>();
	int32 Count = 0;
	for (int32 Index = 0; Index < Actions->NumEnums(); ++Index)
	{
		if (Actions->GetNameStringByIndex(Index).EndsWith(TEXT("MAX")))
		{
			continue;
		}
		++Count;
		const EVCSeatAction Action = static_cast<EVCSeatAction>(Actions->GetValueByIndex(Index));
		const FString Name = Actions->GetNameStringByIndex(Index);
		TestTrue(*FString::Printf(TEXT("On foot: %s"), *Name), VCSeatRules::Allows(FGameplayTag(), Action));
		TestFalse(*FString::Printf(TEXT("A driver: no %s"), *Name), VCSeatRules::Allows(CGFGameplayTags::State_Seated_Driver, Action));
		const bool bHandsFree = Action == EVCSeatAction::Consume || Action == EVCSeatAction::InventoryPanel || Action == EVCSeatAction::Map;
		TestEqual(*FString::Printf(TEXT("A passenger: %s"), *Name), VCSeatRules::Allows(CGFGameplayTags::State_Seated_Passenger, Action), bHandsFree);
		// A seat whose role the rule does not know allows what a driver's does: nothing.
		TestFalse(*FString::Printf(TEXT("A seat with the plain seated role: no %s"), *Name), VCSeatRules::Allows(CGFGameplayTags::State_Seated, Action));
	}
	TestEqual(TEXT("The twelve kinds of action"), Count, 12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatAbilitiesBlockedTest, "VoxelCharacter.Seat.AbilitiesBlocked", VC_SEAT_TEST_FLAGS)
bool FVCSeatAbilitiesBlockedTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatRuleTests;
	TestTrue(TEXT("The melee attack does not start seated"), BlocksSeated(UVCMeleeAttackAbility::StaticClass()));
	TestTrue(TEXT("The ranged attack does not start seated"), BlocksSeated(UVCRangedAttackAbility::StaticClass()));
	TestTrue(TEXT("The block does not start seated"), BlocksSeated(UVCBlockAbility::StaticClass()));
	TestTrue(TEXT("The dodge does not start seated"), BlocksSeated(UVCDodgeAbility::StaticClass()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatCanInteractNowTest, "VoxelCharacter.Seat.CanInteractNow", VC_SEAT_TEST_FLAGS)
bool FVCSeatCanInteractNowTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatRuleTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatInteractWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	if (!TestNotNull(TEXT("The player spawns"), Player))
	{
		return false;
	}
	// The interaction component asks its owner through this interface, on the machine that asks and on the server.
	if (!TestTrue(TEXT("The character answers the interaction source's questions"), Player->Implements<UCGFInteractionSourceInterface>()))
	{
		return false;
	}
	TestFalse(TEXT("On foot it refuses no interaction"), ICGFInteractionSourceInterface::Execute_IsInteractionRefused(Player));
	TestTrue(TEXT("On foot it may interact"), Player->MayDoSeated(EVCSeatAction::Interact));
	UVCTestSeat* Seat = Sit(*this, Player, W.World, CGFGameplayTags::State_Seated_Passenger, Start + FVector(500.0, 0.0, 0.0));
	TestTrue(TEXT("Seated it refuses every interaction"), ICGFInteractionSourceInterface::Execute_IsInteractionRefused(Player));
	TestFalse(TEXT("Seated it may not interact"), Player->MayDoSeated(EVCSeatAction::Interact));
	Stand(*this, Player, Seat);
	TestFalse(TEXT("On foot again it refuses none"), ICGFInteractionSourceInterface::Execute_IsInteractionRefused(Player));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatInteractKeyLeavesTest, "VoxelCharacter.Seat.InteractKeyLeaves", VC_SEAT_TEST_FLAGS)
bool FVCSeatInteractKeyLeavesTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatRuleTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatKeyWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	if (!TestNotNull(TEXT("The player spawns"), Player))
	{
		return false;
	}
	FText Why;
	TestTrue(TEXT("On foot there is no seat's line to show"), Player->GetSeatPrompt().IsEmpty());
	TestFalse(TEXT("and no seat to leave"), Player->CanLeaveSeatNow(Why));

	UVCTestSeat* Seat = Sit(*this, Player, W.World, CGFGameplayTags::State_Seated_Passenger, Start + FVector(500.0, 0.0, 0.0));
	TestTrue(TEXT("A seat that lets its occupant go"), Player->CanLeaveSeatNow(Why));
	TestEqual(TEXT("The seat's line is the way out"), Player->GetSeatPrompt().ToString(), FString(TEXT("Get out")));
	FVCSeatTestAccess::Interact(*Player);
	TestEqual(TEXT("The interact key asks the seat to let the occupant go, once"), Seat->LeaveRequests, 1);
	TestEqual(TEXT("and forces nothing"), Seat->ForcedLeaveRequests, 0);
	TestFalse(TEXT("The occupant is out"), Player->IsSeatedNow());
	TestTrue(TEXT("where the seat said"), Near(Player->GetActorTransform(), Seat->StandAt));

	// A seat that keeps its occupant (the car is moving): the key asks nothing of the server and the player reads why.
	TestTrue(TEXT("The character takes the seat again"), ICGFSeatOccupantInterface::Execute_EnterSeat(Player, Seat));
	Seat->bMayLeave = false;
	Seat->WhyNot = FText::FromString(TEXT("Stop to get out"));
	TestFalse(TEXT("A seat that keeps its occupant"), Player->CanLeaveSeatNow(Why));
	TestEqual(TEXT("The reason is the seat's"), Why.ToString(), FString(TEXT("Stop to get out")));
	TestEqual(TEXT("The seat's line is its reason"), Player->GetSeatPrompt().ToString(), FString(TEXT("Stop to get out")));
	FVCSeatTestAccess::Interact(*Player);
	TestEqual(TEXT("The key sends no request the seat would refuse"), Seat->LeaveRequests, 1);
	TestTrue(TEXT("The occupant stays"), Player->IsSeatedNow());

	// A request that reaches the server all the same (the car sped up meanwhile) is refused there by the seat.
	Player->Server_RequestLeaveSeat_Implementation();
	TestTrue(TEXT("The server keeps the occupant in a seat that refuses"), Player->IsSeatedNow());
	TestEqual(TEXT("with nothing forced"), Seat->ForcedLeaveRequests, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatLookGoesToSeatTest, "VoxelCharacter.Seat.LookGoesToSeat", VC_SEAT_TEST_FLAGS)
bool FVCSeatLookGoesToSeatTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatRuleTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatLookWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	APlayerController* Controller = Player ? Cast<APlayerController>(Player->GetController()) : nullptr;
	if (!TestNotNull(TEXT("The player and its controller"), Controller) || !TestNotNull(TEXT("The controller's camera manager"), Controller->PlayerCameraManager.Get()))
	{
		return false;
	}
	// On foot the look turns the view.
	FVCSeatTestAccess::Look(*Player, FVector2D(3.0, 2.0));
	TestFalse(TEXT("On foot the look turns the controller"), Controller->RotationInput.IsNearlyZero());
	Controller->RotationInput = FRotator::ZeroRotator;
	TestTrue(TEXT("On foot the view is the character's"), Controller->GetViewTarget() == Player);

	UVCTestSeat* Seat = Sit(*this, Player, W.World, CGFGameplayTags::State_Seated_Driver, Start + FVector(500.0, 0.0, 0.0));
	TestTrue(TEXT("Seated, the view is the one the seat names"), Controller->GetViewTarget() == Seat->GetOwner());
	const FRotator Before = Controller->GetControlRotation();
	FVCSeatTestAccess::Look(*Player, FVector2D(3.0, 2.0));
	TestEqual(TEXT("Seated, the look goes to the seat"), Seat->LookCalls, 1);
	TestTrue(TEXT("as it was given"), Seat->LastLook.Equals(FVector2D(3.0, 2.0)));
	TestTrue(TEXT("and turns nothing of the controller"), Controller->RotationInput.IsNearlyZero() && Controller->GetControlRotation().Equals(Before));

	Stand(*this, Player, Seat);
	TestTrue(TEXT("On foot again the view is the character's"), Controller->GetViewTarget() == Player);
	FVCSeatTestAccess::Look(*Player, FVector2D(3.0, 2.0));
	TestEqual(TEXT("and the look is the controller's again"), Seat->LookCalls, 1);
	TestFalse(TEXT("turning it"), Controller->RotationInput.IsNearlyZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatKeysRefusedTest, "VoxelCharacter.Seat.KeysRefused", VC_SEAT_TEST_FLAGS)
bool FVCSeatKeysRefusedTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatRuleTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatKeysWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCMovementComponent* Move = Player ? Cast<UVCMovementComponent>(Player->GetCharacterMovement()) : nullptr;
	AVCPlayerController* Controller = Player ? Cast<AVCPlayerController>(Player->GetController()) : nullptr;
	if (!TestNotNull(TEXT("The player spawns with the voxel movement"), Move) || !TestNotNull(TEXT("and its controller"), Controller))
	{
		return false;
	}
	// On foot each key does its thing.
	FVCSeatTestAccess::Move(*Player, FVector2D(0.0, 1.0));
	TestFalse(TEXT("On foot the move key moves"), Player->ConsumeMovementInputVector().IsNearlyZero());
	FVCSeatTestAccess::Jump(*Player);
	TestTrue(TEXT("On foot the jump key jumps"), static_cast<bool>(Player->bPressedJump));
	Player->StopJumping();
	FVCSeatTestAccess::StartSprint(*Player);
	TestTrue(TEXT("On foot the sprint key asks for a sprint"), Move->bWantsToSprint);
	Move->SetSprinting(false);
	FVCSeatTestAccess::StartCrouch(*Player);
	TestTrue(TEXT("On foot the crouch key asks for a crouch"), static_cast<bool>(Move->bWantsToCrouch));
	Player->UnCrouch();
	FVCSeatTestAccess::ToggleEditMode(*Player);
	TestTrue(TEXT("On foot the edit key turns edit mode on"), Player->IsEditModeEnabled());
	FVCSeatTestAccess::ToggleEditMode(*Player);
	const EVCViewMode View = Player->GetViewMode();

	for (const FGameplayTag& Role : { FGameplayTag(CGFGameplayTags::State_Seated_Driver), FGameplayTag(CGFGameplayTags::State_Seated_Passenger) })
	{
		UVCTestSeat* Seat = Sit(*this, Player, W.World, Role, Start + FVector(500.0, 0.0, 0.0));
		const FString Who = Role.ToString();
		FVCSeatTestAccess::Move(*Player, FVector2D(0.0, 1.0));
		TestTrue(*(Who + TEXT(": the move key moves nothing")), Player->ConsumeMovementInputVector().IsNearlyZero());
		FVCSeatTestAccess::Jump(*Player);
		TestFalse(*(Who + TEXT(": the jump key does nothing")), static_cast<bool>(Player->bPressedJump));
		FVCSeatTestAccess::StartSprint(*Player);
		TestFalse(*(Who + TEXT(": the sprint key does nothing")), Move->bWantsToSprint);
		FVCSeatTestAccess::StartCrouch(*Player);
		TestFalse(*(Who + TEXT(": the crouch key does nothing")), static_cast<bool>(Move->bWantsToCrouch));
		FVCSeatTestAccess::ToggleEditMode(*Player);
		TestFalse(*(Who + TEXT(": the edit key does nothing")), Player->IsEditModeEnabled());
		Player->SetEditModeEnabled(true);
		TestFalse(*(Who + TEXT(": edit mode cannot be turned on")), Player->IsEditModeEnabled());
		FVCSeatTestAccess::ToggleView(*Player);
		TestEqual(*(Who + TEXT(": the view key keeps the view mode")), static_cast<int32>(Player->GetViewMode()), static_cast<int32>(View));

		// The panels a seat does not allow stay shut (the ones it allows are widgets: the hand pass).
		Controller->ToggleCraftingUI();
		TestFalse(*(Who + TEXT(": the crafting panel stays shut")), Controller->IsCraftingUIOpen());
		if (Role == CGFGameplayTags::State_Seated_Driver)
		{
			Controller->ToggleInventoryUI();
			TestFalse(*(Who + TEXT(": the inventory stays shut")), Controller->IsInventoryUIOpen());
			Controller->ToggleWorldMapUI();
			TestFalse(*(Who + TEXT(": the map stays shut")), Controller->IsWorldMapUIOpen());
		}
		Stand(*this, Player, Seat);
	}
	FVCSeatTestAccess::Move(*Player, FVector2D(0.0, 1.0));
	TestFalse(TEXT("On foot again the move key moves"), Player->ConsumeMovementInputVector().IsNearlyZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatCancelsOnEnterTest, "VoxelCharacter.Seat.CancelsOnEnter", VC_SEAT_TEST_FLAGS)
bool FVCSeatCancelsOnEnterTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatRuleTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatCancelWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UVCMovementComponent* Move = Player ? Cast<UVCMovementComponent>(Player->GetCharacterMovement()) : nullptr;
	if (!TestNotNull(TEXT("The player spawns with the voxel movement"), Move))
	{
		return false;
	}
	FVCSeatTestAccess::HoldAim(*Player);
	Player->SetEditModeEnabled(true);
	Move->SetSprinting(true);
	Player->Crouch();
	TestTrue(TEXT("Before: aiming, in edit mode, asking to sprint and to crouch"),
		Player->IsAiming() && Player->IsEditModeEnabled() && Move->bWantsToSprint && Move->bWantsToCrouch);

	UVCTestSeat* Seat = Sit(*this, Player, W.World, CGFGameplayTags::State_Seated_Passenger, Start + FVector(500.0, 0.0, 0.0));
	TestFalse(TEXT("Seated: not aiming"), Player->IsAiming());
	TestFalse(TEXT("Seated: not in edit mode"), Player->IsEditModeEnabled());
	TestFalse(TEXT("Seated: not asking to sprint"), Move->bWantsToSprint);
	TestFalse(TEXT("Seated: not asking to crouch"), static_cast<bool>(Move->bWantsToCrouch));
	Stand(*this, Player, Seat);
	TestFalse(TEXT("On foot again nothing of it comes back by itself"), Player->IsAiming() || Player->IsEditModeEnabled() || Move->bWantsToSprint);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatBodyShownTest, "VoxelCharacter.Seat.BodyShown", VC_SEAT_TEST_FLAGS)
bool FVCSeatBodyShownTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatRuleTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatBodyWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	if (!TestNotNull(TEXT("The player spawns"), Player) || !TestNotNull(TEXT("with a body"), Player->GetMesh()))
	{
		return false;
	}
	Player->SetViewMode(EVCViewMode::FirstPerson);
	FVCSeatTestAccess::ApplyMeshVisibility(*Player);
	TestTrue(TEXT("In first person the body is hidden from its own player"), static_cast<bool>(Player->GetMesh()->bOwnerNoSee));
	TestEqual(TEXT("and the animation reads first person"), static_cast<int32>(Player->GetAnimViewMode()), static_cast<int32>(EVCViewMode::FirstPerson));

	UVCTestSeat* Seat = Sit(*this, Player, W.World, CGFGameplayTags::State_Seated_Passenger, Start + FVector(500.0, 0.0, 0.0));
	TestFalse(TEXT("Seated, the body is shown to its own player"), static_cast<bool>(Player->GetMesh()->bOwnerNoSee));
	TestEqual(TEXT("the animation reads third person"), static_cast<int32>(Player->GetAnimViewMode()), static_cast<int32>(EVCViewMode::ThirdPerson));
	TestEqual(TEXT("and the view mode itself is kept"), static_cast<int32>(Player->GetViewMode()), static_cast<int32>(EVCViewMode::FirstPerson));

	Stand(*this, Player, Seat);
	TestTrue(TEXT("On foot again the body is hidden from its own player"), static_cast<bool>(Player->GetMesh()->bOwnerNoSee));
	TestEqual(TEXT("and the animation reads first person again"), static_cast<int32>(Player->GetAnimViewMode()), static_cast<int32>(EVCViewMode::FirstPerson));
	Player->SetViewMode(EVCViewMode::ThirdPerson);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatNPCForgetsTest, "VoxelCharacter.Seat.NPCForgets", VC_SEAT_TEST_FLAGS)
bool FVCSeatNPCForgetsTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatRuleTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatNPCWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	const FTransform Stand(Start + FVector(-300.0, 0.0, 0.0));
	AVCNPCCharacterBase* NPC = W.World->SpawnActorDeferred<AVCNPCCharacterBase>(AVCNPCCharacterBase::StaticClass(), Stand, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("The player spawns"), Player) || !TestNotNull(TEXT("An NPC"), NPC))
	{
		return false;
	}
	NPC->bAIEnabled = false; // it thinks when the test says, and goes nowhere
	NPC->FinishSpawning(Stand);
	AVCNPCAIController* Brain = Cast<AVCNPCAIController>(NPC->GetController());
	if (!Brain)
	{
		Brain = W.World->SpawnActor<AVCNPCAIController>();
		if (Brain)
		{
			Brain->Possess(NPC);
		}
	}
	if (!TestNotNull(TEXT("The NPC's controller"), Brain))
	{
		return false;
	}
	FVCSeatTestAccess::Remember(*Brain, Player);
	FVCSeatTestAccess::Think(*Brain);
	TestTrue(TEXT("A target on foot nearby is kept"), Brain->GetTarget() == Player);

	UVCTestSeat* Seat = Sit(*this, Player, W.World, CGFGameplayTags::State_Seated_Passenger, Start + FVector(100.0, 0.0, 0.0));
	FVCSeatTestAccess::Think(*Brain);
	TestNull(TEXT("A target that took a seat is given up at the next thought"), Brain->GetTarget());
	FVCSeatTestAccess::Remember(*Brain, Player);
	FVCSeatTestAccess::Think(*Brain);
	TestNull(TEXT("and again, however it came to be remembered"), Brain->GetTarget());
	VCSeatRuleTests::Stand(*this, Player, Seat);
	return true;
}

#if WITH_EQUIPMENT_PLUGIN

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatHeldVisualsHiddenTest, "VoxelCharacter.Seat.HeldVisualsHidden", VC_SEAT_TEST_FLAGS)
bool FVCSeatHeldVisualsHiddenTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatRuleTests;
	VCTesting::FPlayWorld W(TEXT("VCSeatHeldWorld"), /*bDestroyActorsFirst=*/true);
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UEquipmentManagerComponent* Equipment = Player ? Player->FindComponentByClass<UEquipmentManagerComponent>() : nullptr;
	if (!TestNotNull(TEXT("The player and its equipment"), Equipment))
	{
		return false;
	}
	// A visual in each hand and one on the belt, as the equipment manager attaches them.
	auto Attach = [Player, Equipment](const FGameplayTag& SlotTag) -> UStaticMeshComponent*
	{
		for (FEquipmentSlot& Slot : Equipment->EquipmentSlots)
		{
			if (Slot.SlotTag == SlotTag)
			{
				UStaticMeshComponent* Visual = NewObject<UStaticMeshComponent>(Player);
				Visual->SetupAttachment(Player->GetMesh());
				Visual->RegisterComponent();
				Slot.AttachedVisualComponent = Visual;
				return Visual;
			}
		}
		return nullptr;
	};
	UStaticMeshComponent* MainHand = Attach(CGFGameplayTags::Equipment_Slot_MainHand);
	UStaticMeshComponent* OffHand = Attach(CGFGameplayTags::Equipment_Slot_OffHand);
	UStaticMeshComponent* Belt = Attach(CGFGameplayTags::Equipment_Slot_Sheath_Belt);
	if (!TestNotNull(TEXT("The main hand's slot"), MainHand) || !TestNotNull(TEXT("The off hand's slot"), OffHand) || !TestNotNull(TEXT("The belt's slot"), Belt))
	{
		return false;
	}
	TestFalse(TEXT("On foot what is held is shown"), MainHand->bHiddenInGame || OffHand->bHiddenInGame || Belt->bHiddenInGame);

	UVCTestSeat* Seat = Sit(*this, Player, W.World, CGFGameplayTags::State_Seated_Passenger, Start + FVector(500.0, 0.0, 0.0));
	TestTrue(TEXT("Seated, the main hand's item is not shown"), static_cast<bool>(MainHand->bHiddenInGame));
	TestTrue(TEXT("nor the off hand's"), static_cast<bool>(OffHand->bHiddenInGame));
	TestFalse(TEXT("What hangs on the body stays"), static_cast<bool>(Belt->bHiddenInGame));
	// A visual attached while seated (the equipment replicates late) is hidden as the others.
	MainHand->SetHiddenInGame(false);
	FVCSeatTestAccess::UpdateEquipmentVisuals(*Player);
	TestTrue(TEXT("Seated, a later visibility pass hides the hand's item again"), static_cast<bool>(MainHand->bHiddenInGame));

	Stand(*this, Player, Seat);
	TestFalse(TEXT("On foot again what is held is shown"), MainHand->bHiddenInGame || OffHand->bHiddenInGame || Belt->bHiddenInGame);
	return true;
}

#endif // WITH_EQUIPMENT_PLUGIN

#if WITH_INVENTORY_PLUGIN && WITH_EQUIPMENT_PLUGIN

namespace VCSeatRuleTests
{
	/** A world of a game instance, with its item database and crafting, begun play. */
	struct FItemWorld
	{
		CGFTesting::FTestGameInstance Game;
		UWorld* World = nullptr;
		UItemDatabaseSubsystem* Database = nullptr;
		TArray<UObject*> Rooted;

		FItemWorld()
		{
			World = Game.World;
			World->InitializeActorsForPlay(FURL());
			if (AWorldSettings* Settings = World->GetWorldSettings())
			{
				Settings->NotifyBeginPlay();
			}
			Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
		}

		~FItemWorld()
		{
			TArray<AActor*> Actors;
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				Actors.Add(*It);
			}
			for (AActor* Actor : Actors)
			{
				World->DestroyActor(Actor);
			}
			for (UObject* Object : Rooted)
			{
				Object->RemoveFromRoot();
			}
		}

		UItemDefinition* Define(const TCHAR* Name, int32 MaxStack)
		{
			UItemDefinition* Definition = NewObject<UItemDefinition>(GetTransientPackage(), Name);
			Definition->AddToRoot();
			Rooted.Add(Definition);
			Definition->MaxStackSize = MaxStack;
			Database->RegisterDefinition(Definition->GetPrimaryAssetId(), Definition);
			return Definition;
		}
	};

	int32 SlotOf(const UInventoryComponent* Inventory, const UItemDefinition* Definition)
	{
		for (int32 Slot = 0; Slot < Inventory->MaxSlots; ++Slot)
		{
			if (Inventory->GetItemInSlot(Slot).ItemDefinitionId == Definition->GetPrimaryAssetId())
			{
				return Slot;
			}
		}
		return INDEX_NONE;
	}

	int32 CountOf(const UInventoryComponent* Inventory, const UItemDefinition* Definition)
	{
		return Inventory->GetItemCount(Definition->GetPrimaryAssetId());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCSeatServerRefusalsTest, "VoxelCharacter.Seat.ServerRefusals", VC_SEAT_TEST_FLAGS)
bool FVCSeatServerRefusalsTest::RunTest(const FString& Parameters)
{
	using namespace VCSeatTests;
	using namespace VCSeatRuleTests;
	FItemWorld W;
	UCraftingSubsystem* Crafting = W.Game.GetSubsystem<UCraftingSubsystem>();
	AVCCharacterBase* Player = SpawnPlayer(W.World, Start);
	UInventoryComponent* Inventory = Player ? Player->FindComponentByClass<UInventoryComponent>() : nullptr;
	if (!TestNotNull(TEXT("The item database"), W.Database) || !TestNotNull(TEXT("The crafting subsystem"), Crafting)
		|| !TestNotNull(TEXT("The player and its inventory"), Inventory))
	{
		return false;
	}
	if (UVCActionMontageComponent* Montages = Player->FindComponentByClass<UVCActionMontageComponent>())
	{
		Montages->ActionAnimSets.Reset(); // a draw lands at once
	}
	// Level ground ahead of the player, for the item that is placed.
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AStaticMeshActor* Floor = W.World->SpawnActor<AStaticMeshActor>(Start + FVector(0.0, 0.0, -150.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("The engine's cube"), Cube) || !TestNotNull(TEXT("The floor"), Floor))
	{
		return false;
	}
	Floor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	Floor->GetStaticMeshComponent()->SetStaticMesh(Cube);
	Floor->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));
	Floor->SetActorScale3D(FVector(20.0, 20.0, 1.0));

	// A food, a campfire to place, two weapons, and a recipe that turns a food into a plank.
	UItemDefinition* Food = W.Define(TEXT("SeatTest_Food"), 20);
	UItemFragment_Consumable* Eaten = NewObject<UItemFragment_Consumable>(Food);
	Eaten->ConsumeEffect = UGameplayEffect::StaticClass();
	Food->Fragments.Add(Eaten);
	UItemDefinition* Fire = W.Define(TEXT("SeatTest_Fire"), 20);
	UItemFragment_Placeable* Placed = NewObject<UItemFragment_Placeable>(Fire);
	Placed->ActorClass = AActor::StaticClass();
	Fire->Fragments.Add(Placed);
	auto DefineWeapon = [&W](const TCHAR* Name, const FGameplayTag& Sheath)
	{
		UItemDefinition* Weapon = W.Define(Name, 1);
		Weapon->ItemTags.AddTag(CGFGameplayTags::Item_Category_Weapon);
		UItemFragment_Equipment* Equip = NewObject<UItemFragment_Equipment>(Weapon);
		Equip->EquipmentSlotTag = CGFGameplayTags::Equipment_Slot_MainHand;
		Equip->SheathSlotTag = Sheath;
		Weapon->Fragments.Add(Equip);
		return Weapon;
	};
	UItemDefinition* SwordA = DefineWeapon(TEXT("SeatTest_SwordA"), CGFGameplayTags::Equipment_Slot_Sheath_Belt);
	UItemDefinition* SwordB = DefineWeapon(TEXT("SeatTest_SwordB"), CGFGameplayTags::Equipment_Slot_Sheath_Back);
	UItemDefinition* Plank = W.Define(TEXT("SeatTest_Plank"), 20);
	UCraftingRecipe* Recipe = NewObject<UCraftingRecipe>(GetTransientPackage(), TEXT("SeatTest_PlankRecipe"));
	Recipe->AddToRoot();
	W.Rooted.Add(Recipe);
	FCraftingIngredient Ingredient;
	Ingredient.ItemId = Food->GetPrimaryAssetId();
	Ingredient.Count = 1;
	Recipe->Ingredients.Add(Ingredient);
	Recipe->OutputItemId = Plank->GetPrimaryAssetId();
	Recipe->OutputCount = 1;
	Crafting->RegisterRecipe(Recipe);

	Inventory->TryAddItem(W.Database->CreateItemInstance(Food->GetPrimaryAssetId(), 10));
	Inventory->TryAddItem(W.Database->CreateItemInstance(Fire->GetPrimaryAssetId(), 5));
	Inventory->TryAddItem(W.Database->CreateItemInstance(SwordA->GetPrimaryAssetId(), 1));
	Inventory->TryAddItem(W.Database->CreateItemInstance(SwordB->GetPrimaryAssetId(), 1));
	if (!TestEqual(TEXT("Ten of the food"), CountOf(Inventory, Food), 10) || !TestEqual(TEXT("Five of the fire"), CountOf(Inventory, Fire), 5)
		|| !TestEqual(TEXT("The two weapons"), CountOf(Inventory, SwordA) + CountOf(Inventory, SwordB), 2))
	{
		return false;
	}

	// On foot each request works as before.
	TestTrue(TEXT("On foot the food is eaten"), Player->UseItemInSlot(SlotOf(Inventory, Food)));
	TestEqual(TEXT("one of it gone"), CountOf(Inventory, Food), 9);
	TestTrue(TEXT("On foot the fire is placed"), Player->UseItemInSlot(SlotOf(Inventory, Fire)));
	TestEqual(TEXT("one of it gone"), CountOf(Inventory, Fire), 4);
	TestTrue(TEXT("On foot the weapon is carried"), Player->UseItemInSlot(SlotOf(Inventory, SwordA)));
	TestEqual(TEXT("out of the bag"), CountOf(Inventory, SwordA), 0);
	FVCSeatTestAccess::DropOnServer(*Player, SlotOf(Inventory, Food), 1);
	TestEqual(TEXT("On foot one of the food is dropped"), CountOf(Inventory, Food), 8);
	FVCSeatTestAccess::CraftOnServer(*Player, Recipe->GetPrimaryAssetId());
	TestEqual(TEXT("On foot the recipe makes a plank"), CountOf(Inventory, Plank), 1);
	TestEqual(TEXT("from one of the food"), CountOf(Inventory, Food), 7);

	// A passenger eats and drinks; it places, equips, drops and crafts nothing.
	UVCTestSeat* Seat = Sit(*this, Player, W.World, CGFGameplayTags::State_Seated_Passenger, Start + FVector(500.0, 0.0, 0.0));
	FVCSeatTestAccess::DropOnServer(*Player, SlotOf(Inventory, Food), 1);
	TestEqual(TEXT("A passenger drops nothing"), CountOf(Inventory, Food), 7);
	TestTrue(TEXT("A passenger eats"), Player->UseItemInSlot(SlotOf(Inventory, Food)));
	TestEqual(TEXT("one of the food gone"), CountOf(Inventory, Food), 6);
	TestFalse(TEXT("A passenger places nothing"), Player->UseItemInSlot(SlotOf(Inventory, Fire)));
	TestEqual(TEXT("the fire still in the bag"), CountOf(Inventory, Fire), 4);
	TestFalse(TEXT("A passenger equips nothing"), Player->UseItemInSlot(SlotOf(Inventory, SwordB)));
	TestEqual(TEXT("the weapon still in the bag"), CountOf(Inventory, SwordB), 1);
	FVCSeatTestAccess::CraftOnServer(*Player, Recipe->GetPrimaryAssetId());
	TestEqual(TEXT("A passenger crafts nothing"), CountOf(Inventory, Plank), 1);
	TestEqual(TEXT("and spends nothing on it"), CountOf(Inventory, Food), 6);
	Stand(*this, Player, Seat);

	// A driver's hands are on the wheel.
	UVCTestSeat* Wheel = Sit(*this, Player, W.World, CGFGameplayTags::State_Seated_Driver, Start + FVector(500.0, 400.0, 0.0));
	TestFalse(TEXT("A driver eats nothing"), Player->UseItemInSlot(SlotOf(Inventory, Food)));
	TestFalse(TEXT("A driver places nothing"), Player->UseItemInSlot(SlotOf(Inventory, Fire)));
	TestFalse(TEXT("A driver equips nothing"), Player->UseItemInSlot(SlotOf(Inventory, SwordB)));
	FVCSeatTestAccess::DropOnServer(*Player, SlotOf(Inventory, Food), 1);
	FVCSeatTestAccess::CraftOnServer(*Player, Recipe->GetPrimaryAssetId());
	TestEqual(TEXT("A driver's food is as it was"), CountOf(Inventory, Food), 6);
	TestEqual(TEXT("its fire"), CountOf(Inventory, Fire), 4);
	TestEqual(TEXT("its weapon"), CountOf(Inventory, SwordB), 1);
	TestEqual(TEXT("and its planks"), CountOf(Inventory, Plank), 1);
	Stand(*this, Player, Wheel);

	// On foot again the rule is gone.
	TestTrue(TEXT("On foot again the food is eaten"), Player->UseItemInSlot(SlotOf(Inventory, Food)));
	TestEqual(TEXT("one of it gone"), CountOf(Inventory, Food), 5);
	return true;
}

#endif // WITH_INVENTORY_PLUGIN && WITH_EQUIPMENT_PLUGIN

#endif // WITH_AUTOMATION_TESTS
