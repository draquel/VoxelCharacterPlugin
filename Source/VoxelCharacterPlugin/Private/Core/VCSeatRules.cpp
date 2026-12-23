// Copyright Daniel Raquel. All Rights Reserved.

#include "Core/VCSeatRules.h"

#include "Tags/CGFGameplayTags.h"

bool VCSeatRules::Allows(FGameplayTag SeatRole, EVCSeatAction Action)
{
	if (!SeatRole.IsValid())
	{
		return true; // on foot
	}
	if (SeatRole.MatchesTagExact(CGFGameplayTags::State_Seated_Passenger))
	{
		// A passenger's hands are free for its own things (D295): it eats and drinks, looks into its bag and at the map.
		return Action == EVCSeatAction::Consume || Action == EVCSeatAction::InventoryPanel || Action == EVCSeatAction::Map;
	}
	return false;
}
