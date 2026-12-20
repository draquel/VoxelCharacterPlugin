// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "VCSeatRules.generated.h"

/**
 * The kinds of action a seat may refuse its occupant (D295). A character asks AVCCharacterBase::MayDoSeated with one
 * of these where it acts: the owner's key handler and the server's side of the same action both, so the two agree.
 * What is not here is always allowed: choosing a hotbar slot, the pause menu, the look.
 */
UENUM(BlueprintType)
enum class EVCSeatAction : uint8
{
	/** Attack, aim, block, dodge, reload. */
	Combat,
	/** Edit mode, dig, place a block, chop. */
	Edit,
	/** Use an item that is eaten or drunk. */
	Consume,
	/** Use an item that is placed, or that is equipment. */
	UseOther,
	/** Draw, sheathe and cycle weapons; equip or unequip in the panel. */
	Weapons,
	/** Drop an item. */
	Drop,
	/** Craft: the panel and the request. */
	Craft,
	/** The inventory panel: look, move items between slots. */
	InventoryPanel,
	/** The map. */
	Map,
	/** Interact with the world. */
	Interact,
	/** Walk, jump, sprint, crouch. */
	Move,
	/** Toggle the view mode. */
	ViewToggle
};

/** What a seat allows by its role (D295): a driver's hands are on the wheel, a passenger's are free for its own things. */
namespace VCSeatRules
{
	/**
	 * @param SeatRole The role of the seat (State.Seated.Driver, State.Seated.Passenger); no tag is a character on foot
	 * @param Action   The kind of action
	 * @return True when a character in a seat of that role may do it. On foot everything; a passenger eats and drinks,
	 * opens its inventory and the map; a driver, and a seat of any other role, nothing
	 */
	VOXELCHARACTERPLUGIN_API bool Allows(FGameplayTag SeatRole, EVCSeatAction Action);
}
