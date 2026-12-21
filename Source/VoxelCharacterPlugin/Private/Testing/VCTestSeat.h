// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "GameplayTagContainer.h"
#include "Interfaces/CGFSeatInterface.h"

#include "VCTestSeat.generated.h"

class UAnimSequenceBase;

/**
 * Test support: a seat as CommonGameFramework knows one, with nothing of a vehicle about it. Its answers are plain
 * values a test sets, and it counts what an occupant asks of it. An occupant attaches to its owner's root.
 */
UCLASS(NotPlaceable)
class UVCTestSeat : public USceneComponent, public ICGFSeatInterface
{
	GENERATED_BODY()

public:
	UVCTestSeat();

	FName SeatName = TEXT("TestSeat");
	FGameplayTag Role;
	/** Where an occupant's root is, relative to the owner's root. */
	FTransform RelativeTransform = FTransform::Identity;
	/** The seat's velocity (cm/s). */
	FVector Velocity = FVector::ZeroVector;
	UPROPERTY()
	TObjectPtr<UAnimSequenceBase> Pose;
	/** Off: a leave nobody forces is refused, with WhyNot. */
	bool bMayLeave = true;
	FText WhyNot;
	/** Where an occupant stands on leaving. */
	FTransform StandAt = FTransform::Identity;

	int32 LeaveRequests = 0;
	int32 ForcedLeaveRequests = 0;
	int32 LookCalls = 0;
	FVector2D LastLook = FVector2D::ZeroVector;

	// ICGFSeatInterface
	virtual FName GetSeatName_Implementation() const override { return SeatName; }
	virtual FGameplayTag GetSeatRole_Implementation() const override { return Role; }
	virtual USceneComponent* GetSeatAttachParent_Implementation() const override;
	virtual FTransform GetSeatRelativeTransform_Implementation() const override { return RelativeTransform; }
	virtual UAnimSequenceBase* GetSeatPose_Implementation() const override { return Pose; }
	virtual AActor* GetSeatViewTarget_Implementation() const override { return GetOwner(); }
	virtual FVector GetSeatVelocity_Implementation() const override { return Velocity; }
	virtual void AddSeatLook_Implementation(AActor* Occupant, FVector2D Look) override;
	virtual bool CanOccupantLeave_Implementation(const AActor* Occupant, FText& OutWhyNot) const override;
	virtual bool RequestOccupantLeave_Implementation(AActor* Occupant, bool bForced) override;
	virtual bool GetOccupantStandTransform_Implementation(const AActor* Occupant, FTransform& OutTransform) const override;
};
