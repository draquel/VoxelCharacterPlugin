// Copyright Daniel Raquel. All Rights Reserved.

#include "UI/VCItemClicks.h"

namespace VCItemClicks
{
	FResult Decide(const FHeld& Held, const FClick& Click, const UInventoryComponent* Own, const UInventoryComponent* Container)
	{
		// A slot counts only while its inventory is one of the two on screen: a container can close, or give way to
		// another, between two clicks.
		const auto IsOnScreen = [Own, Container](const UInventoryComponent* Inventory)
		{
			return Inventory && (Inventory == Own || Inventory == Container);
		};

		FResult Result;
		if (Held.Source == EVCHeldSource::None)
		{
			if (!IsOnScreen(Click.Inventory) || !Click.bSlotHasItem)
			{
				return Result;
			}
			Result.From = Click.Inventory;
			Result.FromSlot = Click.Slot;
			// Shift sends the item to the other panel, wherever it fits. With one panel it is a plain click.
			if (Click.bShift && Own && Container && Own != Container)
			{
				Result.Action = EAction::QuickMove;
				Result.To = Click.Inventory == Own ? Container : Own;
				return Result;
			}
			Result.Action = EAction::PickUp;
			return Result;
		}

		if (Held.Source == EVCHeldSource::Equipment)
		{
			if (Own && Click.Inventory == Own)
			{
				Result.Action = EAction::UnequipToInventory;
				Result.To = Own;
				Result.ToSlot = Click.Slot;
			}
			else if (Container && Click.Inventory == Container)
			{
				// Worn equipment goes to the player's own inventory first.
				Result.Action = EAction::Refuse;
			}
			else
			{
				Result.Action = EAction::PutBack;
			}
			return Result;
		}

		const bool bSameSlot = Click.Inventory == Held.Inventory && Click.Slot == Held.Slot;
		if (bSameSlot || !IsOnScreen(Held.Inventory) || !IsOnScreen(Click.Inventory))
		{
			Result.Action = EAction::PutBack;
			return Result;
		}
		Result.From = Held.Inventory;
		Result.FromSlot = Held.Slot;
		Result.To = Click.Inventory;
		Result.ToSlot = Click.Slot;
		Result.Action = (Held.Inventory == Own && Click.Inventory == Own) ? EAction::SwapOwnSlots : EAction::Transfer;
		return Result;
	}

	FText RefusalText(EInventoryOperationResult Result, bool bContainerOpen)
	{
		switch (Result)
		{
		case EInventoryOperationResult::InsufficientSpace:
		case EInventoryOperationResult::StackFull:
		case EInventoryOperationResult::SlotOccupied:
			return NSLOCTEXT("VoxelCharacter", "ItemRefusedNoRoom", "No room");
		case EInventoryOperationResult::FilterRejected:
			return RefuseText();
		case EInventoryOperationResult::NotAuthorized:
			// The server closed the container before the request arrived.
			return bContainerOpen ? FText::GetEmpty() : NSLOCTEXT("VoxelCharacter", "ItemRefusedClosed", "It is closed");
		default:
			return FText::GetEmpty();
		}
	}

	FText RefuseText()
	{
		return NSLOCTEXT("VoxelCharacter", "ItemRefusedCannotGo", "That cannot go in there");
	}

	bool UsesOnDoubleClick(const UInventoryComponent* Clicked, const UInventoryComponent* Own)
	{
		return Clicked && Clicked == Own;
	}
}
