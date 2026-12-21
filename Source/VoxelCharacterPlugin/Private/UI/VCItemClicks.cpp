// Copyright Daniel Raquel. All Rights Reserved.

#include "UI/VCItemClicks.h"

namespace VCItemClicks
{
	FResult Decide(const FHeld& Held, const FClick& Click, const UInventoryComponent* Own, const UInventoryComponent* Container)
	{
		FResult Result;
		if (Held.Source == EVCHeldSource::None)
		{
			if (Click.Inventory && Click.bSlotHasItem)
			{
				Result.Action = EAction::PickUp;
				Result.From = Click.Inventory;
				Result.FromSlot = Click.Slot;
			}
			return Result;
		}

		if (Held.Source == EVCHeldSource::Equipment)
		{
			Result.Action = EAction::UnequipToInventory;
			Result.To = Own;
			Result.ToSlot = Click.Slot;
			return Result;
		}

		if (Click.Inventory == Held.Inventory && Click.Slot == Held.Slot)
		{
			Result.Action = EAction::PutBack;
			return Result;
		}
		Result.Action = EAction::SwapOwnSlots;
		Result.From = Own;
		Result.FromSlot = Held.Slot;
		Result.To = Own;
		Result.ToSlot = Click.Slot;
		return Result;
	}

	bool UsesOnDoubleClick(const UInventoryComponent* Clicked, const UInventoryComponent* Own)
	{
		return Clicked && Clicked == Own;
	}
}
