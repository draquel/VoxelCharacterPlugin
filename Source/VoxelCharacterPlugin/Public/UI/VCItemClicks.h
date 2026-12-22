// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/VCTypes.h"
#include "Types/CGFCommonEnums.h"

class UInventoryComponent;

/**
 * What a click on an inventory slot does, decided from what the player holds on the cursor and which panel the slot is
 * in: the player's own inventory (its panel and the hotbar) or the container the player has open. The player controller
 * carries the decision out; the decision itself reads no world state, so it is the same on every machine and is tested
 * without a screen.
 */
namespace VCItemClicks
{
	/** What the controller does with a click. */
	enum class EAction : uint8
	{
		/** Nothing. */
		None,
		/** The clicked item goes on the cursor (From, FromSlot). */
		PickUp,
		/** The held item stays where it was and the cursor is cleared. */
		PutBack,
		/** Two slots of the player's own inventory change places (FromSlot, ToSlot). */
		SwapOwnSlots,
		/** The held item goes to a slot of the other inventory, or to another slot of the container (From, FromSlot, To, ToSlot). */
		Transfer,
		/** The clicked item goes to the other inventory, wherever it fits (From, FromSlot, To; ToSlot is INDEX_NONE). */
		QuickMove,
		/** The held equipment goes to a slot of the player's own inventory (To, ToSlot). */
		UnequipToInventory,
		/** The click cannot be carried out and the player is told; the held item stays where it was. */
		Refuse,
	};

	/** What is on the cursor. */
	struct FHeld
	{
		EVCHeldSource Source = EVCHeldSource::None;
		/** The inventory the held slot is in (Source Inventory only). */
		const UInventoryComponent* Inventory = nullptr;
		int32 Slot = INDEX_NONE;
	};

	/** A left click on an inventory slot. */
	struct FClick
	{
		const UInventoryComponent* Inventory = nullptr;
		int32 Slot = INDEX_NONE;
		bool bSlotHasItem = false;
		/** Shift was down. */
		bool bShift = false;
	};

	/** A decision: the action and the slots it names. */
	struct FResult
	{
		EAction Action = EAction::None;
		const UInventoryComponent* From = nullptr;
		int32 FromSlot = INDEX_NONE;
		const UInventoryComponent* To = nullptr;
		int32 ToSlot = INDEX_NONE;
	};

	/**
	 * Decides a left click on an inventory slot.
	 * @param Held what is on the cursor
	 * @param Click the slot clicked
	 * @param Own the player's own inventory (null: the player has no pawn or the pawn none)
	 * @param Container the inventory of the container the player has open (null: none open)
	 * @return the action and the slots it names
	 */
	VOXELCHARACTERPLUGIN_API FResult Decide(const FHeld& Held, const FClick& Click, const UInventoryComponent* Own, const UInventoryComponent* Container);

	/**
	 * Whether a double click on a slot uses the item in it: true only for the player's own inventory.
	 * @param Clicked the inventory the slot is in
	 * @param Own the player's own inventory
	 */
	VOXELCHARACTERPLUGIN_API bool UsesOnDoubleClick(const UInventoryComponent* Clicked, const UInventoryComponent* Own);

	/**
	 * What the player is told when the server (or the local check) refuses a move.
	 * @param Result the refusal
	 * @param bContainerOpen whether the container screen is open now
	 * @return the message; empty when there is nothing to say
	 */
	VOXELCHARACTERPLUGIN_API FText RefusalText(EInventoryOperationResult Result, bool bContainerOpen);

	/** @return What the player is told when a click cannot be carried out (EAction::Refuse) */
	VOXELCHARACTERPLUGIN_API FText RefuseText();
}
