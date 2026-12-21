// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_INVENTORY_PLUGIN

#include "Components/InventoryComponent.h"
#include "UI/VCItemClicks.h"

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

#undef VC_CLICK_TEST

#endif // WITH_AUTOMATION_TESTS && WITH_INVENTORY_PLUGIN
