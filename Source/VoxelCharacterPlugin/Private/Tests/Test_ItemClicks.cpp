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

#undef VC_CLICK_TEST

#endif // WITH_AUTOMATION_TESTS && WITH_INVENTORY_PLUGIN
