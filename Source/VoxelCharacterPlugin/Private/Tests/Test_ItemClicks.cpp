// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_INVENTORY_PLUGIN

#include "Components/ContainerComponent.h"
#include "Components/InventoryComponent.h"
#include "Engine/LocalPlayer.h"
#include "Interfaces/CGFSeatOccupantInterface.h"
#include "Testing/VCTestWorld.h"
#include "Types/CGFItemTypes.h"
#include "UI/InventoryPanelWidget.h"
#include "UI/VCContainerWidget.h"
#include "UI/VCItemClicks.h"
#include "VCSeatTestSupport.h"

// What a click on an inventory slot does (VCItemClicks::Decide): the player's own inventory alone, as it was before a
// container could be open, then with a container's panel beside it. The decision compares inventories and slots and
// reads nothing from them, so the inventories here are bare objects.
namespace VCItemClickTests
{
	using namespace VCItemClicks;

	struct FInventories
	{
		UInventoryComponent* Own = NewObject<UInventoryComponent>();
		UInventoryComponent* Container = NewObject<UInventoryComponent>();
		UInventoryComponent* Other = NewObject<UInventoryComponent>();
	};

	FHeld Nothing()
	{
		return FHeld();
	}
	FHeld HeldFrom(const UInventoryComponent* Inventory, int32 Slot)
	{
		FHeld Held;
		Held.Source = EVCHeldSource::Inventory;
		Held.Inventory = Inventory;
		Held.Slot = Slot;
		return Held;
	}
	FHeld HeldEquipment()
	{
		FHeld Held;
		Held.Source = EVCHeldSource::Equipment;
		return Held;
	}
	FClick ClickOn(const UInventoryComponent* Inventory, int32 Slot, bool bHasItem, bool bShift = false)
	{
		FClick Click;
		Click.Inventory = Inventory;
		Click.Slot = Slot;
		Click.bSlotHasItem = bHasItem;
		Click.bShift = bShift;
		return Click;
	}

	/** Checks a decision's action and the slots it names. */
	bool Is(FAutomationTestBase& Test, const TCHAR* What, const FResult& Result, EAction Action,
		const UInventoryComponent* From = nullptr, int32 FromSlot = INDEX_NONE, const UInventoryComponent* To = nullptr, int32 ToSlot = INDEX_NONE)
	{
		bool bOk = Test.TestEqual(FString::Printf(TEXT("%s: the action"), What), static_cast<int32>(Result.Action), static_cast<int32>(Action));
		if (Action == EAction::None || Action == EAction::PutBack || Action == EAction::Refuse)
		{
			return bOk;
		}
		bOk &= Test.TestTrue(FString::Printf(TEXT("%s: from"), What), Result.From == From);
		bOk &= Test.TestEqual(FString::Printf(TEXT("%s: from slot"), What), Result.FromSlot, FromSlot);
		bOk &= Test.TestTrue(FString::Printf(TEXT("%s: to"), What), Result.To == To);
		bOk &= Test.TestEqual(FString::Printf(TEXT("%s: to slot"), What), Result.ToSlot, ToSlot);
		return bOk;
	}
}

#define VC_CLICK_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "VoxelCharacter.ItemClicks." Name, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

VC_CLICK_TEST(FVCItemClicksOwnInventoryTest, "OwnInventory")
bool FVCItemClicksOwnInventoryTest::RunTest(const FString& Parameters)
{
	using namespace VCItemClickTests;
	const FInventories I;

	Is(*this, TEXT("Nothing held, an item clicked"), Decide(Nothing(), ClickOn(I.Own, 3, true), I.Own, nullptr), EAction::PickUp, I.Own, 3);
	Is(*this, TEXT("Nothing held, an empty slot clicked"), Decide(Nothing(), ClickOn(I.Own, 3, false), I.Own, nullptr), EAction::None);
	Is(*this, TEXT("The held slot clicked again"), Decide(HeldFrom(I.Own, 3), ClickOn(I.Own, 3, true), I.Own, nullptr), EAction::PutBack);
	Is(*this, TEXT("Another own slot with an item"), Decide(HeldFrom(I.Own, 3), ClickOn(I.Own, 7, true), I.Own, nullptr), EAction::SwapOwnSlots, I.Own, 3, I.Own, 7);
	Is(*this, TEXT("Another own slot, empty"), Decide(HeldFrom(I.Own, 3), ClickOn(I.Own, 0, false), I.Own, nullptr), EAction::SwapOwnSlots, I.Own, 3, I.Own, 0);
	Is(*this, TEXT("Held from equipment, an own slot clicked"), Decide(HeldEquipment(), ClickOn(I.Own, 5, false), I.Own, nullptr), EAction::UnequipToInventory, nullptr, INDEX_NONE, I.Own, 5);

	TestTrue(TEXT("A double click on an own slot uses the item"), UsesOnDoubleClick(I.Own, I.Own));
	TestFalse(TEXT("A double click with no inventory uses nothing"), UsesOnDoubleClick(nullptr, nullptr));
	return true;
}

VC_CLICK_TEST(FVCItemClicksAcrossPanelsTest, "AcrossPanels")
bool FVCItemClicksAcrossPanelsTest::RunTest(const FString& Parameters)
{
	using namespace VCItemClickTests;
	const FInventories I;

	Is(*this, TEXT("Held from own, an empty container slot"), Decide(HeldFrom(I.Own, 3), ClickOn(I.Container, 2, false), I.Own, I.Container), EAction::Transfer, I.Own, 3, I.Container, 2);
	Is(*this, TEXT("Held from own, an occupied container slot"), Decide(HeldFrom(I.Own, 3), ClickOn(I.Container, 2, true), I.Own, I.Container), EAction::Transfer, I.Own, 3, I.Container, 2);
	Is(*this, TEXT("Held from the container, an empty own slot"), Decide(HeldFrom(I.Container, 1), ClickOn(I.Own, 8, false), I.Own, I.Container), EAction::Transfer, I.Container, 1, I.Own, 8);
	Is(*this, TEXT("Held from the container, an occupied own slot"), Decide(HeldFrom(I.Container, 1), ClickOn(I.Own, 8, true), I.Own, I.Container), EAction::Transfer, I.Container, 1, I.Own, 8);
	Is(*this, TEXT("Held from the container, another container slot"), Decide(HeldFrom(I.Container, 1), ClickOn(I.Container, 4, true), I.Own, I.Container), EAction::Transfer, I.Container, 1, I.Container, 4);
	Is(*this, TEXT("The held container slot clicked again"), Decide(HeldFrom(I.Container, 1), ClickOn(I.Container, 1, true), I.Own, I.Container), EAction::PutBack);

	// With a container open the player's own slots still change places among themselves, and an item is picked up from either panel.
	Is(*this, TEXT("Held from own, another own slot"), Decide(HeldFrom(I.Own, 3), ClickOn(I.Own, 7, true), I.Own, I.Container), EAction::SwapOwnSlots, I.Own, 3, I.Own, 7);
	Is(*this, TEXT("Nothing held, a container item clicked"), Decide(Nothing(), ClickOn(I.Container, 2, true), I.Own, I.Container), EAction::PickUp, I.Container, 2);
	Is(*this, TEXT("Nothing held, an empty container slot clicked"), Decide(Nothing(), ClickOn(I.Container, 2, false), I.Own, I.Container), EAction::None);
	return true;
}

VC_CLICK_TEST(FVCItemClicksQuickMoveTest, "QuickMove")
bool FVCItemClicksQuickMoveTest::RunTest(const FString& Parameters)
{
	using namespace VCItemClickTests;
	const FInventories I;

	Is(*this, TEXT("Shift on an own item, a container open"), Decide(Nothing(), ClickOn(I.Own, 3, true, true), I.Own, I.Container), EAction::QuickMove, I.Own, 3, I.Container, INDEX_NONE);
	Is(*this, TEXT("Shift on a container item"), Decide(Nothing(), ClickOn(I.Container, 2, true, true), I.Own, I.Container), EAction::QuickMove, I.Container, 2, I.Own, INDEX_NONE);
	Is(*this, TEXT("Shift on an empty slot"), Decide(Nothing(), ClickOn(I.Own, 3, false, true), I.Own, I.Container), EAction::None);
	Is(*this, TEXT("Shift with no container open"), Decide(Nothing(), ClickOn(I.Own, 3, true, true), I.Own, nullptr), EAction::PickUp, I.Own, 3);
	Is(*this, TEXT("Shift while something is held"), Decide(HeldFrom(I.Own, 3), ClickOn(I.Container, 2, true, true), I.Own, I.Container), EAction::Transfer, I.Own, 3, I.Container, 2);
	Is(*this, TEXT("Shift on the held slot"), Decide(HeldFrom(I.Own, 3), ClickOn(I.Own, 3, true, true), I.Own, I.Container), EAction::PutBack);
	// The player has no inventory of its own (no pawn): there is nowhere to move a container's item to.
	Is(*this, TEXT("Shift on a container item, no own inventory"), Decide(Nothing(), ClickOn(I.Container, 2, true, true), nullptr, I.Container), EAction::PickUp, I.Container, 2);
	return true;
}

VC_CLICK_TEST(FVCItemClicksEquipmentTest, "Equipment")
bool FVCItemClicksEquipmentTest::RunTest(const FString& Parameters)
{
	using namespace VCItemClickTests;
	const FInventories I;

	Is(*this, TEXT("Held from equipment, a container slot clicked"), Decide(HeldEquipment(), ClickOn(I.Container, 2, false), I.Own, I.Container), EAction::Refuse);
	Is(*this, TEXT("Held from equipment, an own slot clicked, a container open"), Decide(HeldEquipment(), ClickOn(I.Own, 5, false), I.Own, I.Container), EAction::UnequipToInventory, nullptr, INDEX_NONE, I.Own, 5);

	TestFalse(TEXT("A double click on a container's slot uses nothing"), UsesOnDoubleClick(I.Container, I.Own));
	TestTrue(TEXT("A double click on an own slot uses the item, a container open or not"), UsesOnDoubleClick(I.Own, I.Own));
	return true;
}

VC_CLICK_TEST(FVCItemClicksStaleContainerTest, "StaleContainer")
bool FVCItemClicksStaleContainerTest::RunTest(const FString& Parameters)
{
	using namespace VCItemClickTests;
	const FInventories I;

	// The container closed, or another opened, between the two clicks: the held slot is in an inventory that is neither
	// panel's now. Nothing is moved and the cursor is cleared.
	Is(*this, TEXT("Held from a container that closed, an own slot clicked"), Decide(HeldFrom(I.Other, 1), ClickOn(I.Own, 4, false), I.Own, nullptr), EAction::PutBack);
	Is(*this, TEXT("Held from a container that was replaced, the new one's slot clicked"), Decide(HeldFrom(I.Other, 1), ClickOn(I.Container, 4, false), I.Own, I.Container), EAction::PutBack);
	Is(*this, TEXT("Held from a container that was replaced, an own slot clicked"), Decide(HeldFrom(I.Other, 1), ClickOn(I.Own, 4, true), I.Own, I.Container), EAction::PutBack);
	// A click that comes from a panel still on screen for an inventory that is no longer either one.
	Is(*this, TEXT("Held from own, a slot of an inventory that is neither"), Decide(HeldFrom(I.Own, 3), ClickOn(I.Other, 4, false), I.Own, I.Container), EAction::PutBack);
	Is(*this, TEXT("Nothing held, an item of an inventory that is neither"), Decide(Nothing(), ClickOn(I.Other, 4, true), I.Own, I.Container), EAction::None);
	// The player's pawn is gone (no own inventory): nothing to swap.
	Is(*this, TEXT("Held from an inventory, no own inventory"), Decide(HeldFrom(I.Other, 3), ClickOn(I.Other, 4, true), nullptr, nullptr), EAction::PutBack);
	return true;
}

// ---------------------------------------------------------------------------
// The container screen (AVCPlayerController::OpenContainerUI): a player with a local controller in a world that has
// begun play, standalone, so this machine is the server and the player's own. A chest 1.5 m away is opened by the
// server's call, and the screen follows the notice the player's inventory gets. The world has no viewport: a widget
// is made and bound but not drawn, and the engine says so in a warning each time one is added.
// ---------------------------------------------------------------------------
namespace VCContainerScreenTests
{
	struct FScreen
	{
		VCTesting::FPlayWorld W;
		AVCCharacterBase* Player = nullptr;
		AVCPlayerController* Controller = nullptr;
		UInventoryComponent* Bag = nullptr;
		AActor* ChestActor = nullptr;
		UInventoryComponent* ChestInventory = nullptr;
		UContainerComponent* Chest = nullptr;

		FScreen(FAutomationTestBase& Test, const TCHAR* WorldName)
			: W(WorldName, true)
		{
			Test.AddExpectedMessage(TEXT("No game viewport was found"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
			Player = VCSeatTests::SpawnPlayer(W.World, VCSeatTests::Start);
			Controller = Player ? Cast<AVCPlayerController>(Player->GetController()) : nullptr;
			if (!Controller)
			{
				return;
			}
			// A widget is made for a local player.
			ULocalPlayer* LocalPlayer = NewObject<ULocalPlayer>(GEngine);
			LocalPlayer->PlayerController = Controller;
			Controller->Player = LocalPlayer;
			Bag = Player->FindComponentByClass<UInventoryComponent>();

			ChestActor = W.World->SpawnActor<AActor>();
			USceneComponent* Root = NewObject<USceneComponent>(ChestActor, TEXT("Root"));
			ChestActor->SetRootComponent(Root);
			Root->RegisterComponent();
			ChestActor->SetActorLocation(VCSeatTests::Start + FVector(150.0, 0.0, 0.0));
			ChestInventory = NewObject<UInventoryComponent>(ChestActor, TEXT("ChestInventory"));
			ChestInventory->MaxSlots = 4;
			ChestInventory->RegisterComponent();
			Chest = NewObject<UContainerComponent>(ChestActor, TEXT("Chest"));
			Chest->DisplayName = FText::FromString(TEXT("Chest"));
			Chest->SetInventory(ChestInventory);
			Chest->RegisterComponent();
		}

		bool IsValid() const { return Controller && Bag && Chest && ChestInventory->GetSlotCount() == 4; }

		/** Puts a new item in a slot, as the server would. */
		FGuid Place(UInventoryComponent* Inventory, int32 Slot)
		{
			FItemInstance Item;
			Item.InstanceId = FGuid::NewGuid();
			Item.ItemDefinitionId = FPrimaryAssetId(TEXT("ItemDefinition"), TEXT("ContainerScreenOre"));
			Item.StackCount = 1;
			FInventorySlot& S = Inventory->InventorySlots.Items[Slot];
			S.Item = Item;
			S.bIsOccupied = true;
			return Item.InstanceId;
		}
	};
}

VC_CLICK_TEST(FVCItemClicksTitleTest, "Title")
bool FVCItemClicksTitleTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("A trunk with 4 of 12 slots filled"), UVCContainerWidget::MakeTitle(FText::FromString(TEXT("Trunk")), 4, 12).ToString(), FString(TEXT("Trunk  4 / 12")));
	TestEqual(TEXT("An empty chest"), UVCContainerWidget::MakeTitle(FText::FromString(TEXT("Chest")), 0, 4).ToString(), FString(TEXT("Chest  0 / 4")));
	return true;
}

VC_CLICK_TEST(FVCItemClicksRefusalTextTest, "RefusalText")
bool FVCItemClicksRefusalTextTest::RunTest(const FString& Parameters)
{
	using namespace VCItemClicks;
	const FString NoRoom(TEXT("No room"));
	for (const bool bOpen : { true, false })
	{
		TestEqual(TEXT("No space"), RefusalText(EInventoryOperationResult::InsufficientSpace, bOpen).ToString(), NoRoom);
		TestEqual(TEXT("A full stack"), RefusalText(EInventoryOperationResult::StackFull, bOpen).ToString(), NoRoom);
		TestEqual(TEXT("An occupied slot"), RefusalText(EInventoryOperationResult::SlotOccupied, bOpen).ToString(), NoRoom);
		TestEqual(TEXT("The filter"), RefusalText(EInventoryOperationResult::FilterRejected, bOpen).ToString(), FString(TEXT("That cannot go in there")));
		TestTrue(TEXT("An item that is gone: nothing to say"), RefusalText(EInventoryOperationResult::ItemNotFound, bOpen).IsEmpty());
		TestTrue(TEXT("A success: nothing to say"), RefusalText(EInventoryOperationResult::Success, bOpen).IsEmpty());
	}
	TestEqual(TEXT("Not allowed, no container open"), RefusalText(EInventoryOperationResult::NotAuthorized, false).ToString(), FString(TEXT("It is closed")));
	TestTrue(TEXT("Not allowed with the container open: nothing to say"), RefusalText(EInventoryOperationResult::NotAuthorized, true).IsEmpty());
	TestEqual(TEXT("A click that cannot be carried out"), RefuseText().ToString(), FString(TEXT("That cannot go in there")));
	return true;
}

VC_CLICK_TEST(FVCItemClicksOtherScreensTest, "OtherScreens")
bool FVCItemClicksOtherScreensTest::RunTest(const FString& Parameters)
{
	using namespace VCContainerScreenTests;
	FScreen S(*this, TEXT("VCContainerOtherScreens"));
	if (!TestTrue(TEXT("The player, its inventory and the chest"), S.IsValid()))
	{
		return true;
	}

	// The plain inventory screen gives way, with the player's panel left up.
	S.Controller->ToggleInventoryUI();
	TestTrue(TEXT("The inventory screen is open"), S.Controller->IsInventoryUIOpen());
	TestTrue(TEXT("The server opens the chest"), S.Chest->TryOpen(S.Player));
	if (!TestTrue(TEXT("The container screen is open"), S.Controller->IsContainerUIOpen()))
	{
		return true;
	}
	TestFalse(TEXT("The plain inventory screen is not"), S.Controller->IsInventoryUIOpen());
	const UVCContainerWidget* Widget = Cast<UVCContainerWidget>(S.Controller->GetContainerWidget());
	if (TestNotNull(TEXT("The container's panel"), Widget) && TestNotNull(TEXT("Its slots"), Widget->GetPanel()))
	{
		TestEqual(TEXT("Its slots are the chest's"), Widget->GetPanel()->GetSlotWidgetCount(), 4);
		TestEqual(TEXT("Its title"), Widget->GetTitle().ToString(), FString(TEXT("Chest  0 / 4")));
		TestEqual(TEXT("The title is on the panel"), Widget->GetPanel()->GetShownTitle().ToString(), FString(TEXT("Chest  0 / 4")));
		S.Place(S.ChestInventory, 1);
		S.ChestInventory->OnInventoryChanged.Broadcast();
		TestEqual(TEXT("The title follows what is in it"), Widget->GetTitle().ToString(), FString(TEXT("Chest  1 / 4")));
	}

	// The inventory key closes the container and opens nothing.
	S.Controller->ToggleInventoryUI();
	TestFalse(TEXT("The inventory key closed the container screen"), S.Controller->IsContainerUIOpen());
	TestFalse(TEXT("And did not open the inventory screen"), S.Controller->IsInventoryUIOpen());
	TestEqual(TEXT("The server closed the chest"), S.Chest->GetOpenCount(), 0);

	// The crafting and campsite panels close.
	S.Controller->ToggleCraftingUI();
	TestTrue(TEXT("The crafting panel is open"), S.Controller->IsCraftingUIOpen());
	S.Chest->TryOpen(S.Player);
	TestTrue(TEXT("Over crafting: the container screen is open"), S.Controller->IsContainerUIOpen());
	TestFalse(TEXT("The crafting panel closed"), S.Controller->IsCraftingUIOpen());
	S.Controller->CloseContainerUI(true);
	TestEqual(TEXT("Closed by the player: the server closed the chest"), S.Chest->GetOpenCount(), 0);

	S.Controller->OpenCampsiteUI(S.ChestActor);
	TestTrue(TEXT("The campsite panel is open"), S.Controller->IsCampsiteUIOpen());
	S.Chest->TryOpen(S.Player);
	TestTrue(TEXT("Over the campsite: the container screen is open"), S.Controller->IsContainerUIOpen());
	TestFalse(TEXT("The campsite panel closed"), S.Controller->IsCampsiteUIOpen());

	// The server closes it: the screen goes, and nothing is asked of the server.
	S.Chest->Close(S.Player);
	TestFalse(TEXT("Closed by the server: the screen is gone"), S.Controller->IsContainerUIOpen());

	// An item on the cursor is put back when a container opens.
	S.Place(S.Bag, 9);
	S.Controller->ToggleInventoryUI();
	S.Controller->ClickInventorySlot(9, S.Bag, false);
	TestTrue(TEXT("An item is on the cursor"), S.Controller->IsItemHeld());
	S.Chest->TryOpen(S.Player);
	TestTrue(TEXT("The container screen is open"), S.Controller->IsContainerUIOpen());
	TestFalse(TEXT("The item went back"), S.Controller->IsItemHeld());
	TestTrue(TEXT("It is where it was"), S.Bag->GetItemInSlot(9).IsValid());

	// Hidden without telling the server (the server's own close arrived): a held mark is cleared, nothing is moved.
	S.Controller->ClickInventorySlot(1, S.ChestInventory, false);
	TestTrue(TEXT("A chest item is on the cursor"), S.Controller->IsItemHeld());
	S.Controller->CloseContainerUI(false);
	TestFalse(TEXT("The held mark is cleared"), S.Controller->IsItemHeld());
	TestTrue(TEXT("The item is in the chest"), S.ChestInventory->GetItemInSlot(1).IsValid());
	TestEqual(TEXT("The server was not asked: the chest is open still"), S.Chest->GetOpenCount(), 1);
	S.Chest->Close(S.Player);

	// A driver's screen does not open, and the server closes the container again (D295).
	UVCTestSeat* Seat = VCSeatTests::SpawnSeat(S.W.World, VCSeatTests::Start + FVector(100.0, 0.0, 0.0), CGFGameplayTags::State_Seated_Driver);
	TestTrue(TEXT("The player takes the wheel"), Seat && ICGFSeatOccupantInterface::Execute_EnterSeat(S.Player, Seat));
	TestFalse(TEXT("At the wheel the chest does not stay open"), S.Chest->TryOpen(S.Player));
	TestFalse(TEXT("A driver's container screen does not open"), S.Controller->IsContainerUIOpen());
	TestEqual(TEXT("And the server has it closed"), S.Chest->GetOpenCount(), 0);
	return true;
}

// Review focus 5, the other way round: a screen opened while the container screen is up takes its place, and the server
// closes the container.
VC_CLICK_TEST(FVCItemClicksScreensOverContainerTest, "ScreensOverContainer")
bool FVCItemClicksScreensOverContainerTest::RunTest(const FString& Parameters)
{
	using namespace VCContainerScreenTests;
	FScreen S(*this, TEXT("VCContainerScreensOver"));
	if (!TestTrue(TEXT("The player, its inventory and the chest"), S.IsValid()))
	{
		return true;
	}

	// The crafting panel.
	TestTrue(TEXT("The server opens the chest"), S.Chest->TryOpen(S.Player));
	TestTrue(TEXT("The container screen is open"), S.Controller->IsContainerUIOpen());
	S.Controller->ToggleCraftingUI();
	TestTrue(TEXT("Crafting: the panel is open"), S.Controller->IsCraftingUIOpen());
	TestFalse(TEXT("Crafting: the container screen gave way"), S.Controller->IsContainerUIOpen());
	TestEqual(TEXT("Crafting: the server closed the chest"), S.Chest->GetOpenCount(), 0);
	S.Controller->ToggleCraftingUI();
	TestFalse(TEXT("The crafting panel is shut again"), S.Controller->IsCraftingUIOpen());

	// The campsite panel, with an item from the chest on the cursor: the mark goes, the item stays.
	S.Place(S.ChestInventory, 1);
	TestTrue(TEXT("The server opens the chest again"), S.Chest->TryOpen(S.Player));
	S.Controller->ClickInventorySlot(1, S.ChestInventory, false);
	TestTrue(TEXT("A chest item is on the cursor"), S.Controller->IsItemHeld());
	S.Controller->OpenCampsiteUI(S.ChestActor);
	TestTrue(TEXT("Campsite: the panel is open"), S.Controller->IsCampsiteUIOpen());
	TestFalse(TEXT("Campsite: the container screen gave way"), S.Controller->IsContainerUIOpen());
	TestFalse(TEXT("Campsite: nothing is on the cursor"), S.Controller->IsItemHeld());
	TestTrue(TEXT("Campsite: the item is in the chest"), S.ChestInventory->GetItemInSlot(1).IsValid());
	TestEqual(TEXT("Campsite: the server closed the chest"), S.Chest->GetOpenCount(), 0);
	S.Controller->CloseCampsiteUI();

	// The world map.
	TestTrue(TEXT("The server opens the chest a third time"), S.Chest->TryOpen(S.Player));
	TestTrue(TEXT("The container screen is open again"), S.Controller->IsContainerUIOpen());
	S.Controller->ToggleWorldMapUI();
	TestTrue(TEXT("Map: the map is open"), S.Controller->IsWorldMapUIOpen());
	TestFalse(TEXT("Map: the container screen gave way"), S.Controller->IsContainerUIOpen());
	TestEqual(TEXT("Map: the server closed the chest"), S.Chest->GetOpenCount(), 0);
	S.Controller->ToggleWorldMapUI();
	TestFalse(TEXT("The map is shut again"), S.Controller->IsWorldMapUIOpen());
	return true;
}

VC_CLICK_TEST(FVCItemClicksMovesTest, "Moves")
bool FVCItemClicksMovesTest::RunTest(const FString& Parameters)
{
	using namespace VCContainerScreenTests;
	FScreen S(*this, TEXT("VCContainerMoves"));
	if (!TestTrue(TEXT("The player, its inventory and the chest"), S.IsValid()))
	{
		return true;
	}
	const FGuid Ore = S.Place(S.Bag, 9);
	S.Chest->TryOpen(S.Player);
	if (!TestTrue(TEXT("The container screen is open"), S.Controller->IsContainerUIOpen()))
	{
		return true;
	}

	// Two clicks: the item goes to the clicked slot of the chest.
	S.Controller->ClickInventorySlot(9, S.Bag, false);
	TestTrue(TEXT("The item is on the cursor"), S.Controller->IsItemHeld());
	S.Controller->ClickInventorySlot(2, S.ChestInventory, false);
	TestFalse(TEXT("The cursor is clear"), S.Controller->IsItemHeld());
	TestTrue(TEXT("The item is in the chest's slot 2"), S.ChestInventory->GetItemInSlot(2).InstanceId == Ore);
	TestFalse(TEXT("And no longer in the bag"), S.Bag->GetItemInSlot(9).IsValid());

	// Inside the chest.
	S.Controller->ClickInventorySlot(2, S.ChestInventory, false);
	S.Controller->ClickInventorySlot(0, S.ChestInventory, false);
	TestTrue(TEXT("Moved inside the chest"), S.ChestInventory->GetItemInSlot(0).InstanceId == Ore);

	// Shift: to the other side, wherever it fits.
	S.Controller->ClickInventorySlot(0, S.ChestInventory, true);
	TestFalse(TEXT("A shift click holds nothing"), S.Controller->IsItemHeld());
	TestTrue(TEXT("The item is in the bag"), S.Bag->FindSlotIndexByInstanceId(Ore) != INDEX_NONE);
	TestEqual(TEXT("The chest is empty"), S.ChestInventory->GetFilledSlotCount(), 0);
	const int32 BagSlot = S.Bag->FindSlotIndexByInstanceId(Ore);
	S.Controller->ClickInventorySlot(BagSlot, S.Bag, true);
	TestTrue(TEXT("A shift click on the bag's item sends it to the chest"), S.ChestInventory->FindSlotIndexByInstanceId(Ore) != INDEX_NONE);

	// The player's own slots still change places among themselves.
	const FGuid Wood = S.Place(S.Bag, 10);
	S.Controller->ClickInventorySlot(10, S.Bag, false);
	S.Controller->ClickInventorySlot(12, S.Bag, false);
	TestTrue(TEXT("An own item moved to another own slot"), S.Bag->GetItemInSlot(12).InstanceId == Wood);

	// The chest closes between the two clicks: the second moves nothing.
	const int32 ChestSlot = S.ChestInventory->FindSlotIndexByInstanceId(Ore);
	S.Controller->ClickInventorySlot(ChestSlot, S.ChestInventory, false);
	TestTrue(TEXT("The chest's item is on the cursor"), S.Controller->IsItemHeld());
	S.Chest->Close(S.Player);
	TestFalse(TEXT("The server closed the chest: the cursor is clear"), S.Controller->IsItemHeld());
	S.Controller->ClickInventorySlot(13, S.Bag, false);
	TestTrue(TEXT("The item stayed in the chest"), S.ChestInventory->GetItemInSlot(ChestSlot).InstanceId == Ore);
	TestFalse(TEXT("Nothing is held from an empty slot"), S.Controller->IsItemHeld());
	return true;
}

VC_CLICK_TEST(FVCItemClicksPawnChangesTest, "PawnChanges")
bool FVCItemClicksPawnChangesTest::RunTest(const FString& Parameters)
{
	using namespace VCContainerScreenTests;
	FScreen S(*this, TEXT("VCContainerPawnChanges"));
	if (!TestTrue(TEXT("The player, its inventory and the chest"), S.IsValid()))
	{
		return true;
	}
	S.Place(S.ChestInventory, 0);
	S.Chest->TryOpen(S.Player);
	if (!TestTrue(TEXT("The container screen is open"), S.Controller->IsContainerUIOpen()))
	{
		return true;
	}
	S.Controller->ClickInventorySlot(0, S.ChestInventory, false);
	TestTrue(TEXT("A chest item is on the cursor"), S.Controller->IsItemHeld());

	// The player's controller lets go of its pawn (it died, it was replaced) under the open container.
	S.Controller->UnPossess();
	TestFalse(TEXT("The screen is gone"), S.Controller->IsContainerUIOpen());
	TestFalse(TEXT("The cursor is clear"), S.Controller->IsItemHeld());
	TestEqual(TEXT("The server closed the chest at once"), S.Chest->GetOpenCount(), 0);
	TestFalse(TEXT("The pawn left behind no longer reaches the chest"), S.ChestInventory->IsReachableBy(S.Player));

	// A pawn taken back is followed again.
	S.Controller->Possess(S.Player);
	TestTrue(TEXT("The chest opens to the pawn again"), S.Chest->TryOpen(S.Player));
	TestTrue(TEXT("And the screen follows"), S.Controller->IsContainerUIOpen());
	return true;
}

#undef VC_CLICK_TEST

#endif // WITH_AUTOMATION_TESTS && WITH_INVENTORY_PLUGIN
