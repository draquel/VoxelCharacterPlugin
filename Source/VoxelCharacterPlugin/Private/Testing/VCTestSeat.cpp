// Copyright Daniel Raquel. All Rights Reserved.

#include "Testing/VCTestSeat.h"

#include "GameFramework/Actor.h"
#include "Interfaces/CGFSeatOccupantInterface.h"
#include "Tags/CGFGameplayTags.h"

UVCTestSeat::UVCTestSeat()
{
	PrimaryComponentTick.bCanEverTick = false;
	Role = CGFGameplayTags::State_Seated_Passenger;
}

USceneComponent* UVCTestSeat::GetSeatAttachParent_Implementation() const
{
	return GetOwner() ? GetOwner()->GetRootComponent() : nullptr;
}

void UVCTestSeat::AddSeatLook_Implementation(AActor* Occupant, FVector2D Look)
{
	++LookCalls;
	LastLook = Look;
}

bool UVCTestSeat::CanOccupantLeave_Implementation(const AActor* Occupant, FText& OutWhyNot) const
{
	OutWhyNot = bMayLeave ? FText::GetEmpty() : WhyNot;
	return bMayLeave;
}

bool UVCTestSeat::RequestOccupantLeave_Implementation(AActor* Occupant, bool bForced)
{
	++(bForced ? ForcedLeaveRequests : LeaveRequests);
	if (!bForced && !bMayLeave)
	{
		return false;
	}
	// As a vehicle's seat does: the occupant is told last.
	return Occupant && Occupant->Implements<UCGFSeatOccupantInterface>() && ICGFSeatOccupantInterface::Execute_LeaveSeat(Occupant, StandAt);
}

bool UVCTestSeat::GetOccupantStandTransform_Implementation(const AActor* Occupant, FTransform& OutTransform) const
{
	OutTransform = StandAt;
	return true;
}
