// Copyright Daniel Raquel. All Rights Reserved.

// The character in a seat (D298): the real character attached to its seat's place on every machine, its movement and
// its own collision off, and every way out of the seat. A seat is anything with ICGFSeatInterface; this file names no
// vehicle.

#include "Core/VCCharacterBase.h"

#include "AbilitySystemComponent.h"
#include "Animation/VCActionMontageComponent.h"
#include "Combat/VCCombatComponent.h"
#include "Combat/VCRangedAttackAbility.h"
#include "Components/CapsuleComponent.h"
#include "Core/VCPlayerController.h"
#include "Core/VCSeatRules.h"
#include "Interfaces/CGFSeatInterface.h"
#include "Movement/VCMovementComponent.h"
#include "Tags/CGFGameplayTags.h"
#include "VoxelCharacterPlugin.h"

#if WITH_INTERACTION_PLUGIN
#include "Components/InteractionComponent.h"
#endif

namespace
{
	/** How long the owning client waits for its place to stand once its seat is cleared, before it stands where it is. */
	constexpr float StandWaitLimitSeconds = 1.0f;
	/** The owning player's view blends to the seat's and back over this long. */
	constexpr float SeatViewBlendSeconds = 0.3f;
	/** The seat's line is asked of the seat this often: it changes with the car's speed. */
	constexpr float SeatPromptPeriodSeconds = 0.5f;
	/** A refusal's toast stays this long. */
	constexpr float SeatRefusalToastSeconds = 2.0f;
}

UObject* AVCCharacterBase::ResolveSeat() const
{
	AActor* SeatActor = SeatRef.SeatOwner;
	if (!SeatRef.IsSet() || !IsValid(SeatActor))
	{
		return nullptr;
	}
	if (UObject* Known = SeatObject.Get())
	{
		return Known;
	}
	const auto IsTheSeat = [this](const UObject* Candidate)
	{
		return Candidate->Implements<UCGFSeatInterface>() && ICGFSeatInterface::Execute_GetSeatName(Candidate) == SeatRef.SeatName;
	};
	if (IsTheSeat(SeatActor))
	{
		SeatObject = SeatActor;
		return SeatActor;
	}
	for (UActorComponent* Component : SeatActor->GetComponents())
	{
		if (IsValid(Component) && IsTheSeat(Component))
		{
			SeatObject = Component;
			return Component;
		}
	}
	return nullptr;
}

bool AVCCharacterBase::EnterSeat_Implementation(UObject* Seat)
{
	if (!HasAuthority() || !IsValid(Seat) || !Seat->Implements<UCGFSeatInterface>() || SeatRef.IsSet() || bSeatHeld || IsIncapacitated() || bIsCorpse)
	{
		return false;
	}
	USceneComponent* Parent = ICGFSeatInterface::Execute_GetSeatAttachParent(Seat);
	AActor* SeatActor = Cast<AActor>(Seat);
	if (const UActorComponent* SeatComponent = Cast<UActorComponent>(Seat))
	{
		SeatActor = SeatComponent->GetOwner();
	}
	if (!SeatActor && Parent)
	{
		SeatActor = Parent->GetOwner();
	}
	if (!Parent || !SeatActor || SeatActor == this || Parent->GetOwner() == this)
	{
		return false;
	}

	SeatRef.SeatOwner = SeatActor;
	SeatRef.SeatName = ICGFSeatInterface::Execute_GetSeatName(Seat);
	SeatRef.Role = ICGFSeatInterface::Execute_GetSeatRole(Seat);
	SeatObject.Reset();
	// The seat travels to the clients as its owner and its name: one that its owner does not answer to by that name
	// would seat the character here and nowhere else.
	if (!SeatRef.IsSet() || ResolveSeat() != Seat || !ApplySeat())
	{
		UE_LOG(LogVoxelCharacter, Warning, TEXT("%s cannot sit in %s: its owner %s has no seat named '%s' that is this one."),
			*GetName(), *Seat->GetName(), *SeatActor->GetName(), *SeatRef.SeatName.ToString());
		SeatRef = FCGFSeatRef();
		UndoSeat(nullptr);
		return false;
	}
	ForceNetUpdate();
	return true;
}

bool AVCCharacterBase::LeaveSeat_Implementation(const FTransform& StandAt)
{
	if (!HasAuthority() || !SeatRef.IsSet())
	{
		return false;
	}
	SeatRef = FCGFSeatRef();
	UndoSeat(&StandAt);
	// The owning client hears where it stands by name, not from a movement correction: the cleared seat and this call
	// reach it in either order (Client_StandAt). A character this machine controls is already there.
	if (!IsLocallyControlled())
	{
		Client_StandAt(StandAt);
	}
	ForceNetUpdate();
	return true;
}

UObject* AVCCharacterBase::GetOccupiedSeat_Implementation() const
{
	return ResolveSeat();
}

bool AVCCharacterBase::IsSeated_Implementation() const
{
	return IsSeatedNow();
}

void AVCCharacterBase::GetStandingSize_Implementation(float& OutRadius, float& OutHalfHeight) const
{
	// The class's capsule, not the one a crouch has shrunk.
	const ACharacter* Defaults = GetClass()->GetDefaultObject<ACharacter>();
	const UCapsuleComponent* Standing = Defaults ? Defaults->GetCapsuleComponent() : nullptr;
	const UCapsuleComponent* Mine = GetCapsuleComponent();
	const float Scale = Mine ? Mine->GetShapeScale() : 1.f;
	OutRadius = (Standing ? Standing->GetUnscaledCapsuleRadius() : 34.f) * Scale;
	OutHalfHeight = (Standing ? Standing->GetUnscaledCapsuleHalfHeight() : 88.f) * Scale;
}

void AVCCharacterBase::ForceLeaveSeat()
{
	if (!HasAuthority() || !SeatRef.IsSet())
	{
		return;
	}
	if (UObject* Seat = ResolveSeat())
	{
		ICGFSeatInterface::Execute_RequestOccupantLeave(Seat, this, true);
	}
	if (SeatRef.IsSet())
	{
		// The seat is gone, or it did not let go: stand where the character is, upright in its gravity frame, facing as
		// near as it faced.
		const UCharacterMovementComponent* Move = GetCharacterMovement();
		const FVector Up = Move ? -Move->GetGravityDirection() : FVector::UpVector;
		const FQuat Upright = FRotationMatrix::MakeFromZX(Up, GetActorForwardVector()).ToQuat();
		LeaveSeat_Implementation(FTransform(Upright, GetActorLocation()));
	}
}

FTransform AVCCharacterBase::GetSaveTransform() const
{
	FTransform StandAt;
	if (UObject* Seat = ResolveSeat(); Seat && ICGFSeatInterface::Execute_GetOccupantStandTransform(Seat, this, StandAt))
	{
		return StandAt;
	}
	return GetActorTransform();
}

FVector AVCCharacterBase::GetVelocity() const
{
	if (bSeatApplied)
	{
		if (const UObject* Seat = ResolveSeat())
		{
			return ICGFSeatInterface::Execute_GetSeatVelocity(Seat);
		}
	}
	return Super::GetVelocity();
}

void AVCCharacterBase::Server_RequestLeaveSeat_Implementation()
{
	UObject* Seat = ResolveSeat();
	if (!Seat)
	{
		return;
	}
	// The seat's rule decides here, whatever the client saw when it asked (the car may have sped up since): a refusal
	// goes back as the seat's reason.
	FText WhyNot;
	if (!ICGFSeatInterface::Execute_CanOccupantLeave(Seat, this, WhyNot))
	{
		if (AVCPlayerController* PC = Cast<AVCPlayerController>(GetController()); PC && !WhyNot.IsEmpty())
		{
			PC->Client_ShowToast(WhyNot, SeatRefusalToastSeconds);
		}
		return;
	}
	// The seat tells this character where to stand (LeaveSeat).
	ICGFSeatInterface::Execute_RequestOccupantLeave(Seat, this, false);
}

void AVCCharacterBase::Client_StandAt_Implementation(const FTransform& StandAt)
{
	if (HasAuthority())
	{
		return; // the server's own character stood there when it left
	}
	StandWaitSeconds = 0.f;
	if (SeatRef.IsSet())
	{
		// The cleared seat has not come yet: keep the place for it.
		PendingStand = StandAt;
		bHasPendingStand = true;
		return;
	}
	if (bSeatHeld)
	{
		UndoSeat(&StandAt);
		return;
	}
	// This machine never saw the seat (it was taken and left between two updates): the place still holds.
	SetActorLocationAndRotation(StandAt.GetLocation(), StandAt.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
}

void AVCCharacterBase::OnRep_SeatRef()
{
	SeatObject.Reset();
	if (SeatRef.IsSet())
	{
		// A place that came for an earlier seat is not this seat's.
		bHasPendingStand = false;
		StandWaitSeconds = 0.f;
		ApplySeat();
		return;
	}
	if (!bSeatHeld)
	{
		return;
	}
	if (GetLocalRole() == ROLE_AutonomousProxy)
	{
		if (bHasPendingStand)
		{
			const FTransform StandAt = PendingStand;
			UndoSeat(&StandAt);
		}
		else
		{
			// The place is on its way (Client_StandAt is reliable): hold the character in its seat until it knows where
			// it stands, so it is not let go inside the car's body.
			StandWaitSeconds = StandWaitLimitSeconds;
		}
		return;
	}
	// Somebody else's character: the engine's movement replication places it.
	UndoSeat(nullptr);
}

void AVCCharacterBase::HoldForSeat()
{
	if (bSeatHeld)
	{
		return;
	}
	bSeatHeld = true;
	if (UVCMovementComponent* Move = Cast<UVCMovementComponent>(GetCharacterMovement()))
	{
		Move->SetSeated(true);
	}
	// The character's own collision, for blocking and for queries: the car's body does not push it and nothing hits it.
	// The actor's switch, so the capsule keeps its profile for the way back.
	bSeatSavedCollision = GetActorEnableCollision();
	SetActorEnableCollision(false);
	// What the hands and the legs were doing ends (D295), the body is shown to its own player and the hands shown empty.
	EndActionsForSeat();
	UpdateMeshVisibility();
#if WITH_INTERACTION_PLUGIN
	// A hold under way ends, on the server (its own count for this player) and on the owner (its bar): a seated
	// character interacts with nothing.
	if (InteractionComponent)
	{
		InteractionComponent->CancelChanneledInteraction();
	}
#endif
	if (IsLocallyControlled())
	{
#if WITH_INTERACTION_PLUGIN
		// A seated character finds no target (it refuses for itself): the one it had goes now, not at the next pass.
		if (InteractionComponent)
		{
			InteractionComponent->RefreshDetection();
		}
#endif
		if (AVCPlayerController* PC = Cast<AVCPlayerController>(GetController()))
		{
			PC->CloseSeatRefusedPanels();
		}
	}
}

bool AVCCharacterBase::ApplySeat()
{
	HoldForSeat();
	UObject* Seat = ResolveSeat();
	USceneComponent* Parent = Seat ? ICGFSeatInterface::Execute_GetSeatAttachParent(Seat) : nullptr;
	USceneComponent* Root = GetRootComponent();
	if (!Parent || !Root)
	{
		// A client that hears of the seat before the seat's owner has reached it (or after the owner left it): not shown
		// standing where the server last had it on foot. TickSeat tries again.
		bSeatApplied = false;
		if (!HasAuthority() && !bSeatHidden && !IsHidden())
		{
			SetActorHiddenInGame(true);
			bSeatHidden = true;
		}
		return false;
	}
	const FTransform SeatPlace = ICGFSeatInterface::Execute_GetSeatRelativeTransform(Seat);
	AttachToComponent(Parent, FAttachmentTransformRules::KeepRelativeTransform);
	Root->SetRelativeLocationAndRotation(SeatPlace.GetLocation(), SeatPlace.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
	SetSeatTags(true);
	if (bSeatHidden)
	{
		SetActorHiddenInGame(false);
		bSeatHidden = false;
	}
	bSeatApplied = true;
	BeginSeatView(Seat);
	return true;
}

void AVCCharacterBase::UndoSeat(const FTransform* StandAt)
{
	const bool bWasHeld = bSeatHeld;
	bHasPendingStand = false;
	StandWaitSeconds = 0.f;
	SeatObject.Reset();
	if (bSeatViewTaken)
	{
		// The owning player's view comes back to its character, and the seat's line goes.
		bSeatViewTaken = false;
		if (APlayerController* PC = Cast<APlayerController>(GetController()))
		{
			if (PC->GetViewTarget() != this)
			{
				PC->SetViewTargetWithBlend(this, SeatViewBlendSeconds);
			}
			if (AVCPlayerController* Ours = Cast<AVCPlayerController>(PC))
			{
				Ours->ShowSeatPrompt(FText::GetEmpty());
			}
		}
	}
	if (bSeatHidden)
	{
		SetActorHiddenInGame(false);
		bSeatHidden = false;
	}
	SetSeatTags(false);
	if (bSeatApplied)
	{
		DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
		bSeatApplied = false;
	}
	if (StandAt)
	{
		SetActorLocationAndRotation(StandAt->GetLocation(), StandAt->GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
	}
	if (!bWasHeld)
	{
		return;
	}
	bSeatHeld = false;
	SetActorEnableCollision(bSeatSavedCollision);
	UVCMovementComponent* Move = Cast<UVCMovementComponent>(GetCharacterMovement());
	if (Move)
	{
		Move->SetSeated(false);
		// A character that left its seat by dying or going down has no movement to go back to (on a client the death
		// may arrive before the cleared seat).
		if (IsDeadOrDowned() || bIsCorpse)
		{
			Move->DisableMovement();
		}
	}
	// The body as the view mode has it again, and what the hands hold shown.
	UpdateMeshVisibility();
}

void AVCCharacterBase::SetSeatTags(bool bOn)
{
	if (!HasAuthority() || bOn == bSeatTagged)
	{
		return;
	}
	UAbilitySystemComponent* Abilities = GetAbilitySystemComponent();
	if (!Abilities)
	{
		bSeatTagged = false;
		return;
	}
	// Replicated as the dead and downed tags are, so the owning client's abilities are blocked by the same tags.
	if (bOn)
	{
		SeatTagRole = SeatRef.Role;
		Abilities->AddLooseGameplayTag(CGFGameplayTags::State_Seated, 1, EGameplayTagReplicationState::TagOnly);
		if (SeatTagRole.IsValid())
		{
			Abilities->AddLooseGameplayTag(SeatTagRole, 1, EGameplayTagReplicationState::TagOnly);
		}
	}
	else
	{
		Abilities->RemoveLooseGameplayTag(CGFGameplayTags::State_Seated, 1, EGameplayTagReplicationState::TagOnly);
		if (SeatTagRole.IsValid())
		{
			Abilities->RemoveLooseGameplayTag(SeatTagRole, 1, EGameplayTagReplicationState::TagOnly);
		}
		SeatTagRole = FGameplayTag();
	}
	bSeatTagged = bOn;
}

void AVCCharacterBase::TickSeat(float DeltaSeconds)
{
	if (StandWaitSeconds > 0.f)
	{
		StandWaitSeconds -= DeltaSeconds;
		if (StandWaitSeconds <= 0.f)
		{
			UE_LOG(LogVoxelCharacter, Warning, TEXT("%s left its seat and was not told where to stand: standing where it is."), *GetName());
			UndoSeat(nullptr);
		}
		return;
	}
	if (!SeatRef.IsSet())
	{
		return;
	}
	UObject* Seat = ResolveSeat();
	const USceneComponent* Parent = Seat ? ICGFSeatInterface::Execute_GetSeatAttachParent(Seat) : nullptr;
	if (!Parent && HasAuthority())
	{
		// The seat went with no call to its occupant (its owner destroyed, the seat removed).
		ForceLeaveSeat();
		return;
	}
	const USceneComponent* Root = GetRootComponent();
	if (!Parent || !bSeatApplied || !Root || Root->GetAttachParent() != Parent)
	{
		// A seat that arrived after its occupant, or one whose owner left this machine while the occupant stayed (the
		// engine detached the character as the owner went: hidden again until the owner is back).
		ApplySeat();
	}
	if (!bSeatApplied || !Seat)
	{
		return;
	}
	// The player whose character this is: its view on the seat's (a controller that arrived after the seat takes it
	// here), and the seat's line, asked again as the car speeds up and slows down.
	BeginSeatView(Seat);
	if (bSeatViewTaken)
	{
		SeatPromptSeconds -= DeltaSeconds;
		if (SeatPromptSeconds <= 0.f)
		{
			SeatPromptSeconds = SeatPromptPeriodSeconds;
			if (AVCPlayerController* PC = Cast<AVCPlayerController>(GetController()))
			{
				PC->ShowSeatPrompt(GetSeatPrompt());
			}
		}
	}
}

void AVCCharacterBase::EndSeat(EEndPlayReason::Type EndPlayReason)
{
	// A body that is destroyed frees its seat. A world that ends takes its seats with it: nothing is asked of them.
	if (EndPlayReason == EEndPlayReason::Destroyed || EndPlayReason == EEndPlayReason::RemovedFromWorld)
	{
		ForceLeaveSeat();
	}
	// The ability system is the player state's and outlives this body.
	SetSeatTags(false);
}

// ---------------------------------------------------------------------------
// What a seat allows (D295), the keys of a seated player, its view
// ---------------------------------------------------------------------------

bool AVCCharacterBase::MayDoSeated(EVCSeatAction Action) const
{
	if (!SeatRef.IsSet())
	{
		return true;
	}
	// A seat that names no role allows what a driver's does: nothing.
	return VCSeatRules::Allows(SeatRef.Role.IsValid() ? SeatRef.Role : FGameplayTag(CGFGameplayTags::State_Seated), Action);
}

bool AVCCharacterBase::CanLeaveSeatNow(FText& OutWhyNot) const
{
	OutWhyNot = FText::GetEmpty();
	UObject* Seat = ResolveSeat();
	return Seat && ICGFSeatInterface::Execute_CanOccupantLeave(Seat, this, OutWhyNot);
}

FText AVCCharacterBase::GetSeatPrompt() const
{
	if (!ResolveSeat())
	{
		return FText::GetEmpty();
	}
	FText WhyNot;
	return CanLeaveSeatNow(WhyNot) ? NSLOCTEXT("VCSeat", "GetOut", "Get out") : WhyNot;
}

UActorComponent* AVCCharacterBase::GetInteractionComponent_Implementation() const
{
#if WITH_INTERACTION_PLUGIN
	return InteractionComponent;
#else
	return nullptr;
#endif
}

bool AVCCharacterBase::IsInteractionRefused_Implementation() const
{
	// Knocked down: no interaction starts (the one held ends with the fall, HandleKnockDownChanged).
	return !MayDoSeated(EVCSeatAction::Interact) || (CombatComponent && CombatComponent->IsKnockedDown());
}

void AVCCharacterBase::HandleKnockDownChanged(bool bDown, EVCHitDirection Side)
{
	if (!bDown)
	{
		return;
	}
	// What a seat ends ends with a fall too (the owner's aim, draw, guard, charge, edit mode; the server's draw, aim and
	// reload; sprint and crouch on both).
	EndActionsForSeat();
	if (HasAuthority())
	{
		// The arrow on the string drops with the bow's draw.
		SetArrowNocked(false);
	}
#if WITH_INTERACTION_PLUGIN
	if (InteractionComponent)
	{
		InteractionComponent->CancelChanneledInteraction();
	}
#endif
}

void AVCCharacterBase::EndActionsForSeat()
{
	const bool bOwner = IsLocallyControlled();
	if (bOwner)
	{
		// A draw held on the way in is let go on the owner: its own flags and its own montage.
		bDrawWaitsForNock = false;
		if (bDrawingRangedWeapon)
		{
			bDrawingRangedWeapon = false;
			if (ActionMontages)
			{
				ActionMontages->StopActionLocal(EVCAnimAction::Draw);
			}
		}
		SetWantsToAim(false);
		CancelCharge(/*bLower*/ false);
		StopBlock();
		SetEditModeEnabled(false);
	}
	if (HasAuthority())
	{
		// The server's draw ends here, whenever the owner's release comes: the release reaches the ability, which looses
		// nothing from a seat (UVCRangedAttackAbility::Shoot) and ends. Nothing happens when no draw is held.
		UVCRangedAttackAbility::ReleaseDraw(GetAbilitySystemComponent());
		// The server's own copy of the aim request (the owner's release may still be on its way), and no reload runs.
		if (bServerWantsToAim)
		{
			bServerWantsToAim = false;
			UpdateServerAiming();
		}
		CancelReload(0.f);
	}
	if (bOwner || HasAuthority())
	{
		if (UVCMovementComponent* Move = Cast<UVCMovementComponent>(GetCharacterMovement()))
		{
			Move->SetSprinting(false);
		}
		UnCrouch();
	}
}

void AVCCharacterBase::BeginSeatView(UObject* Seat)
{
	if (bSeatViewTaken || !Seat || !IsLocallyControlled())
	{
		return;
	}
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC)
	{
		return;
	}
	bSeatViewTaken = true;
	SeatPromptSeconds = 0.f; // the seat's line at the next tick
	// The view belongs to the seat (a car's chase camera); a seat that names none leaves it on the character.
	AActor* View = ICGFSeatInterface::Execute_GetSeatViewTarget(Seat);
	if (View && View != this)
	{
		PC->SetViewTargetWithBlend(View, SeatViewBlendSeconds);
	}
}

UAnimSequenceBase* AVCCharacterBase::GetAnimSeatedPose() const
{
	// The pose shows once the body is in its seat (a client still waiting for the seat's owner shows no body at all).
	UObject* Seat = bSeatApplied ? ResolveSeat() : nullptr;
	return Seat ? ICGFSeatInterface::Execute_GetSeatPose(Seat) : nullptr;
}
