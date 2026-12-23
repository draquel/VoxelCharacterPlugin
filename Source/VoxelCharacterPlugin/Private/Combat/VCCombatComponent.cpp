// Copyright Daniel Raquel. All Rights Reserved.

#include "Combat/VCCombatComponent.h"
#include "Combat/VCBlockAbility.h"
#include "Combat/VCDamageEffect.h"
#include "Animation/VCActionMontageComponent.h"
#include "Core/VCCharacterAttributeSet.h"
#include "Utilities/CGFCombatStatics.h"
#include "Tags/CGFGameplayTags.h"
#include "VoxelCharacterPlugin.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "GameplayEffect.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Interfaces/CGFSeatOccupantInterface.h"
#include "Movement/VCGravityFrame.h"
#include "Movement/VCMovementComponent.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

UVCCombatComponent::UVCCombatComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
	DamageEffectClass = UVCDamageEffect::StaticClass();
}

void UVCCombatComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME_CONDITION(UVCCombatComponent, FactionTag, COND_InitialOnly);
	DOREPLIFETIME(UVCCombatComponent, DeathPush);
	DOREPLIFETIME(UVCCombatComponent, bIsDead);
	DOREPLIFETIME(UVCCombatComponent, bIsDowned);
	DOREPLIFETIME(UVCCombatComponent, KnockDown);
}

void UVCCombatComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Gone while down: the tag goes with the body, which matters where the ability system outlives it (a player's, on
	// the player state). No broadcast: nothing is left to stand up.
	if (KnockDown.bDown && HasAuthority())
	{
		if (UAbilitySystemComponent* ASC = GetAbilitySystemComponent())
		{
			if (ASC->HasMatchingGameplayTag(CGFGameplayTags::State_KnockedDown))
			{
				ASC->RemoveLooseGameplayTag(CGFGameplayTags::State_KnockedDown, 1, EGameplayTagReplicationState::TagOnly);
			}
		}
	}
	KnockDown.bDown = false;
	bGettingUp = false;
	UninitializeFromAbilitySystem();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DownedTimerHandle);
		World->GetTimerManager().ClearTimer(KnockDownTimerHandle);
	}
	Super::EndPlay(EndPlayReason);
}

bool UVCCombatComponent::HasAuthority() const
{
	const AActor* Owner = GetOwner();
	return Owner && Owner->HasAuthority();
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

UAbilitySystemComponent* UVCCombatComponent::GetAbilitySystemComponent() const
{
	if (BoundASC.IsValid())
	{
		return BoundASC.Get();
	}
	// Honours IAbilitySystemInterface, so a pawn whose ASC lives on its player state resolves too.
	return UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwner(), /*LookForComponent*/ false);
}

void UVCCombatComponent::InitializeWithAbilitySystem(UAbilitySystemComponent* ASC)
{
	UninitializeFromAbilitySystem();

	// A new binding starts with no death behind it (the server's: the push is replicated state).
	if (HasAuthority())
	{
		DeathPush = FVector::ZeroVector;
	}

	if (!ASC)
	{
		return;
	}

	// A knock-down tag this body did not set (left on a player state's ability system by an avatar before it) goes: a
	// new avatar is not down.
	if (HasAuthority() && !KnockDown.bDown)
	{
		const int32 Leftover = ASC->GetTagCount(CGFGameplayTags::State_KnockedDown);
		if (Leftover > 0)
		{
			ASC->RemoveLooseGameplayTag(CGFGameplayTags::State_KnockedDown, Leftover, EGameplayTagReplicationState::TagOnly);
		}
	}

	BoundASC = ASC;
	HealthChangedHandle = ASC->GetGameplayAttributeValueChangeDelegate(UVCCharacterAttributeSet::GetHealthAttribute())
		.AddUObject(this, &UVCCombatComponent::HandleHealthChanged);
	// Equipping armour changes only MaxHealth: without this the HUD kept the old maximum until the next hit or heal.
	MaxHealthChangedHandle = ASC->GetGameplayAttributeValueChangeDelegate(UVCCharacterAttributeSet::GetMaxHealthAttribute())
		.AddUObject(this, &UVCCombatComponent::HandleMaxHealthChanged);
}

void UVCCombatComponent::UninitializeFromAbilitySystem()
{
	if (UAbilitySystemComponent* ASC = BoundASC.Get())
	{
		if (HealthChangedHandle.IsValid())
		{
			ASC->GetGameplayAttributeValueChangeDelegate(UVCCharacterAttributeSet::GetHealthAttribute()).Remove(HealthChangedHandle);
		}
		if (MaxHealthChangedHandle.IsValid())
		{
			ASC->GetGameplayAttributeValueChangeDelegate(UVCCharacterAttributeSet::GetMaxHealthAttribute()).Remove(MaxHealthChangedHandle);
		}
	}
	HealthChangedHandle.Reset();
	MaxHealthChangedHandle.Reset();
	BoundASC.Reset();
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------

float UVCCombatComponent::GetHealth() const
{
	const UAbilitySystemComponent* ASC = GetAbilitySystemComponent();
	return ASC ? ASC->GetNumericAttribute(UVCCharacterAttributeSet::GetHealthAttribute()) : 0.f;
}

float UVCCombatComponent::GetMaxHealth() const
{
	const UAbilitySystemComponent* ASC = GetAbilitySystemComponent();
	return ASC ? ASC->GetNumericAttribute(UVCCharacterAttributeSet::GetMaxHealthAttribute()) : 0.f;
}

float UVCCombatComponent::GetHealthNormalized() const
{
	const float Max = GetMaxHealth();
	return Max > 0.f ? FMath::Clamp(GetHealth() / Max, 0.f, 1.f) : 0.f;
}

// ---------------------------------------------------------------------------
// Damage
// ---------------------------------------------------------------------------

ECGFDamageResult UVCCombatComponent::ApplyDamage(const FCGFDamageContext& Context)
{
	// The hit checks first. Immunity is the last of them, but a plain hit has always met the faction rule before it: a
	// friendly hit on an immune target stays Rejected_Friendly, so the immunity's refusal waits for the faction check.
	const ECGFDamageResult HitCheck = CanBeHit(Context);
	const bool bImmune = HitCheck == ECGFDamageResult::Rejected_ByTarget;
	if (HitCheck != ECGFDamageResult::Applied && !bImmune)
	{
		return HitCheck;
	}

	// Faction check: only when the instigator is itself a combatant. Hazards (no instigator or
	// an instigator with no faction) and contexts that opt out skip it.
	if (!Context.bIgnoreFaction)
	{
		AActor* Instigator = Context.InstigatorActor.Get();
		const FGameplayTag InstigatorFaction = UCGFCombatStatics::GetFactionTag(Instigator);
		if (InstigatorFaction.IsValid() && !UCGFCombatStatics::AreHostileFactions(InstigatorFaction, FactionTag))
		{
			return ECGFDamageResult::Rejected_Friendly;
		}
	}

	if (bImmune)
	{
		return HitCheck;
	}

	UAbilitySystemComponent* TargetASC = GetAbilitySystemComponent(); // CanBeHit found it

	// A guard takes its share of a hit from the front and spends stamina for it (D94); the hit goes on with what is left.
	FCGFDamageContext Landed = Context;
	UVCBlockAbility::ApplyGuard(GetOwner(), TargetASC, Landed);

	if (!DamageEffectClass)
	{
		UE_LOG(LogVoxelCharacter, Error, TEXT("%s: DamageEffectClass is unset; damage cannot be applied."), *GetNameSafe(GetOwner()));
		return ECGFDamageResult::Rejected_NoAbilitySystem;
	}

	// Source = the instigator's ASC when it has one (so its AttackPower is captured);
	// otherwise the target applies the spec to itself and the execution ignores AttackPower.
	AActor* InstigatorActor = Landed.InstigatorActor.Get();
	UAbilitySystemComponent* SourceASC = InstigatorActor
		? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(InstigatorActor, false)
		: nullptr;
	if (!SourceASC)
	{
		SourceASC = TargetASC;
	}

	FGameplayEffectContextHandle EffectContext = SourceASC->MakeEffectContext();
	EffectContext.AddInstigator(InstigatorActor, Landed.CauserActor.Get());
	EffectContext.AddSourceObject(GetOwner());
	if (!Landed.HitLocation.IsZero() || !Landed.HitNormal.IsZero())
	{
		FHitResult Hit;
		Hit.Location = Landed.HitLocation;
		Hit.ImpactPoint = Landed.HitLocation;
		Hit.Normal = Landed.HitNormal;
		Hit.ImpactNormal = Landed.HitNormal;
		Hit.HitObjectHandle = FActorInstanceHandle(GetOwner());
		EffectContext.AddHitResult(Hit);
	}

	const FGameplayEffectSpecHandle SpecHandle = SourceASC->MakeOutgoingSpec(DamageEffectClass, 1.f, EffectContext);
	if (!SpecHandle.IsValid())
	{
		UE_LOG(LogVoxelCharacter, Error, TEXT("%s: failed to build damage spec from %s."), *GetNameSafe(GetOwner()), *GetNameSafe(DamageEffectClass));
		return ECGFDamageResult::Rejected_NoAbilitySystem;
	}

	FGameplayEffectSpec& Spec = *SpecHandle.Data;
	Spec.SetSetByCallerMagnitude(CGFGameplayTags::SetByCaller_Damage, FMath::Max(0.f, Landed.BaseDamage));
	Spec.AddDynamicAssetTag(Landed.DamageType.IsValid() ? Landed.DamageType : CGFGameplayTags::Damage_Type_Physical);
	for (const FGameplayTag& Tag : Landed.ContextTags)
	{
		Spec.AddDynamicAssetTag(Tag);
	}

	// Recorded before applying: the Health delegate fires synchronously inside the apply and
	// reports this as the killing hit.
	LastDamageContext = Landed;

	SourceASC->ApplyGameplayEffectSpecToTarget(Spec, TargetASC);

	FGameplayEventData EventData;
	EventData.EventTag = CGFGameplayTags::Event_Combat_Damaged;
	EventData.Instigator = InstigatorActor;
	EventData.Target = GetOwner();
	EventData.EventMagnitude = Landed.BaseDamage;
	EventData.ContextHandle = EffectContext;
	TargetASC->HandleGameplayEvent(EventData.EventTag, &EventData);

	OnDamaged.Broadcast(Landed);

	return ECGFDamageResult::Applied;
}

ECGFDamageResult UVCCombatComponent::CanBeHit(const FCGFDamageContext& Context) const
{
	if (!HasAuthority())
	{
		return ECGFDamageResult::Rejected_NotAuthority;
	}
	if (bIsDead)
	{
		return ECGFDamageResult::Rejected_Dead;
	}
	const UAbilitySystemComponent* TargetASC = GetAbilitySystemComponent();
	if (!TargetASC)
	{
		return ECGFDamageResult::Rejected_NoAbilitySystem;
	}
	// The engine's damage switch (AActor::bCanBeDamaged: the God cheat, the voxel streaming benchmark's
	// flown pawn) counts as invulnerable too.
	const AActor* Owner = GetOwner();
	if (TargetASC->HasMatchingGameplayTag(CGFGameplayTags::State_Invulnerable) || (Owner && !Owner->CanBeDamaged()))
	{
		return ECGFDamageResult::Rejected_Invulnerable;
	}
	if (ICGFDamageableInterface::Execute_IsImmuneToDamage(this, Context))
	{
		return ECGFDamageResult::Rejected_ByTarget;
	}
	return ECGFDamageResult::Applied;
}

FCGFStrikeResult UVCCombatComponent::ReceiveStrike_Implementation(const FCGFStrike& Strike)
{
	FCGFStrikeResult Result;

	// Knocked down already (its get-up included): refused, nothing else happens (P5c-E). Plain damage still lands.
	if (HasAuthority() && KnockDown.bDown)
	{
		Result.Damage = ECGFDamageResult::Rejected_Down;
		return Result;
	}

	// The checks that say the target cannot be hit at all: refused, nothing else happens.
	Result.Damage = CanBeHit(Strike.Damage);
	if (Result.Damage != ECGFDamageResult::Applied)
	{
		return Result;
	}

	// A push that is not finite is no push; an enormous one is cut to the most a strike launches.
	const FVector Push = Strike.HasPush() ? Strike.PushVelocity.GetClampedToMaxSize(MaxStrikePushSpeed) : FVector::ZeroVector;

	// The hurt, through the damage pipeline unchanged (the guard takes its share there). A death inside it keeps the push
	// for the ragdoll (EnterDead reads PendingStrikePush).
	if (Strike.Damage.HasDamage())
	{
		PendingStrikePush = Push;
		Result.Damage = ApplyDamage(Strike.Damage);
		PendingStrikePush = FVector::ZeroVector;
		// A friendly refusal is not hurt and still pushed; anything else that refused the hurt ends the strike.
		if (Result.Damage != ECGFDamageResult::Applied && Result.Damage != ECGFDamageResult::Rejected_Friendly)
		{
			return Result;
		}
	}

	// Out of health: dead or downed as for any hit, no push (a ragdoll took it with the death).
	if (bIsDead || bIsDowned)
	{
		return Result;
	}

	Result.bPushed = LaunchOwner(Push);

	// The knock-down, when the strike asks for it and the character can go down (walking or falling, a set with a fall).
	if (Strike.bKnockDown && CanBeKnockedDown())
	{
		EnterKnockDown(SideOfStrike(Strike, Push), ClampDownSeconds(Strike.DownSeconds), Strike.Damage.InstigatorActor.Get());
		Result.bKnockedDown = true;
	}
	return Result;
}

bool UVCCombatComponent::LaunchOwner(const FVector& Push)
{
	ACharacter* Character = Cast<ACharacter>(GetOwner());
	UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
	// A movement mode of none (seated, dead) or a component that is off takes no launch: the movement component would drop it.
	if (Push.IsNearlyZero() || !Movement || Movement->MovementMode == MOVE_None || !Movement->IsActive())
	{
		return false;
	}
	Character->LaunchCharacter(Push, /*bXYOverride=*/true, /*bZOverride=*/true);
	// A strike's flight: the push carries the pawn through the air with no braking of the movement's own (an NPC's air
	// braking, 3/s, took a third of a 40 km/h throw's distance), the same for every kind of character, until it lands.
	if (UVCMovementComponent* VCMovement = Cast<UVCMovementComponent>(Movement))
	{
		VCMovement->MarkStrikeLaunch(Movement->PendingLaunchVelocity);
	}
	// The launch is taken at the movement's next tick. A movement ticked slowly (an NPC's brain slows a resting or far
	// pawn's, G73 and G125) would keep it waiting up to its interval, the pawn standing where it was struck, and then take
	// it with a step as long as the wait, in which the air's braking eats most of it. It ticks every frame from the next
	// one, a frame long: turning its tick off and on again forgets when it last ticked. Whoever slowed it decides again.
	if (Movement->GetComponentTickInterval() > 0.f)
	{
		Movement->SetComponentTickIntervalAndCooldown(0.f);
		Movement->SetComponentTickEnabled(false);
		Movement->SetComponentTickEnabled(true);
	}
	// Pushed only if the movement took it: Launch drops it silently when the component has no valid data.
	return Movement->PendingLaunchVelocity.Equals(Push, 0.01);
}

void UVCCombatComponent::Kill(const FCGFDamageContext& Context)
{
	if (!HasAuthority() || bIsDead)
	{
		return;
	}
	LastDamageContext = Context;
	EnterDead();
}

bool UVCCombatComponent::Revive(float HealthFraction)
{
	if (!HasAuthority())
	{
		return false;
	}

	UAbilitySystemComponent* ASC = GetAbilitySystemComponent();
	bool bChanged = bIsDead || bIsDowned || KnockDown.bDown;
	// A revive stands the character up at once: no get-up after it.
	EndKnockDown();

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DownedTimerHandle);
	}

	if (ASC)
	{
		// Clear persistent-ASC leftovers too (player state keeps its tags across avatars).
		if (ASC->HasMatchingGameplayTag(CGFGameplayTags::State_Dead))
		{
			ASC->RemoveLooseGameplayTag(CGFGameplayTags::State_Dead, 1, EGameplayTagReplicationState::TagOnly);
			bChanged = true;
		}
		if (ASC->HasMatchingGameplayTag(CGFGameplayTags::State_Downed))
		{
			ASC->RemoveLooseGameplayTag(CGFGameplayTags::State_Downed, 1, EGameplayTagReplicationState::TagOnly);
			bChanged = true;
		}
		if (ASC->HasMatchingGameplayTag(CGFGameplayTags::State_KnockedDown))
		{
			ASC->RemoveLooseGameplayTag(CGFGameplayTags::State_KnockedDown, ASC->GetTagCount(CGFGameplayTags::State_KnockedDown),
				EGameplayTagReplicationState::TagOnly);
			bChanged = true;
		}

		const float Max = ASC->GetNumericAttribute(UVCCharacterAttributeSet::GetMaxHealthAttribute());
		const float NewHealth = Max * FMath::Clamp(HealthFraction, 0.f, 1.f);
		if (NewHealth > 0.f)
		{
			ASC->SetNumericAttributeBase(UVCCharacterAttributeSet::GetHealthAttribute(), NewHealth);
			bChanged = true;
		}
	}

	bIsDead = false;
	bIsDowned = false;
	DeathPush = FVector::ZeroVector;

	if (bChanged)
	{
		OnRevived.Broadcast();
	}
	return bChanged;
}

// ---------------------------------------------------------------------------
// Health → state
// ---------------------------------------------------------------------------

void UVCCombatComponent::HandleHealthChanged(const FOnAttributeChangeData& Data)
{
	OnHealthChanged.Broadcast(Data.NewValue, Data.OldValue, GetMaxHealth());

	if (HasAuthority() && Data.NewValue <= 0.f && !bIsDead && !bIsDowned)
	{
		HandleOutOfHealth();
	}
}

void UVCCombatComponent::HandleMaxHealthChanged(const FOnAttributeChangeData& Data)
{
	const float Health = GetHealth();
	OnHealthChanged.Broadcast(Health, Health, Data.NewValue);
}

void UVCCombatComponent::HandleOutOfHealth()
{
	switch (OutOfHealthPolicy)
	{
	case EVCOutOfHealthPolicy::Downed:
		EnterDowned();
		break;
	case EVCOutOfHealthPolicy::Die:
	default:
		EnterDead();
		break;
	}
}

void UVCCombatComponent::EnterDowned()
{
	// Downed while knocked down: the knock-down ends at once, the downed state takes over.
	EndKnockDown();
	bIsDowned = true;

	if (UAbilitySystemComponent* ASC = GetAbilitySystemComponent())
	{
		ASC->AddLooseGameplayTag(CGFGameplayTags::State_Downed, 1, EGameplayTagReplicationState::TagOnly);

		FGameplayEventData EventData;
		EventData.EventTag = CGFGameplayTags::Event_Combat_Downed;
		EventData.Instigator = LastDamageContext.InstigatorActor.Get();
		EventData.Target = GetOwner();
		ASC->HandleGameplayEvent(EventData.EventTag, &EventData);
	}

	if (DownedTimeout > 0.f)
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().SetTimer(DownedTimerHandle, this, &UVCCombatComponent::HandleDownedTimeout, DownedTimeout, false);
		}
	}

	UE_LOG(LogVoxelCharacter, Log, TEXT("%s is downed."), *GetNameSafe(GetOwner()));
	OnDowned.Broadcast(LastDamageContext);
}

void UVCCombatComponent::HandleDownedTimeout()
{
	if (bIsDowned && !bIsDead)
	{
		EnterDead();
	}
}

void UVCCombatComponent::EnterDead()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DownedTimerHandle);
	}
	// Death while knocked down ends the knock-down at once: no get-up for the dead.
	EndKnockDown();

	bIsDowned = false;
	// The push of the strike that killed (zero for any other death), set before the flag: both go in one update, so a
	// client's OnRep_IsDead finds it when it starts the ragdoll.
	DeathPush = PendingStrikePush;
	bIsDead = true;

	if (UAbilitySystemComponent* ASC = GetAbilitySystemComponent())
	{
		if (ASC->HasMatchingGameplayTag(CGFGameplayTags::State_Downed))
		{
			ASC->RemoveLooseGameplayTag(CGFGameplayTags::State_Downed, 1, EGameplayTagReplicationState::TagOnly);
		}
		ASC->AddLooseGameplayTag(CGFGameplayTags::State_Dead, 1, EGameplayTagReplicationState::TagOnly);
		ASC->CancelAllAbilities();

		FGameplayEventData EventData;
		EventData.EventTag = CGFGameplayTags::Event_Combat_Died;
		EventData.Instigator = LastDamageContext.InstigatorActor.Get();
		EventData.Target = GetOwner();
		ASC->HandleGameplayEvent(EventData.EventTag, &EventData);
	}

	UE_LOG(LogVoxelCharacter, Log, TEXT("%s died (instigator %s)."), *GetNameSafe(GetOwner()), *GetNameSafe(LastDamageContext.InstigatorActor.Get()));
	OnDied.Broadcast(LastDamageContext);
}

// ---------------------------------------------------------------------------
// Client replication
// ---------------------------------------------------------------------------

void UVCCombatComponent::OnRep_IsDead()
{
	if (bIsDead)
	{
		OnDied.Broadcast(FCGFDamageContext());
	}
}

void UVCCombatComponent::OnRep_IsDowned()
{
	if (bIsDowned)
	{
		OnDowned.Broadcast(FCGFDamageContext());
	}
}

// ---------------------------------------------------------------------------
// Knock-down (vehicle P5c)
// ---------------------------------------------------------------------------

float UVCCombatComponent::ClampDownSeconds(float Seconds)
{
	// A strike's seconds come from a vehicle's rules, so anything: not finite is the default, the rest held to a range
	// in which the state cannot stick (MaxDownSeconds) or flicker (MinDownSeconds).
	if (!FMath::IsFinite(Seconds))
	{
		return DefaultDownSeconds;
	}
	return FMath::Clamp(Seconds, MinDownSeconds, MaxDownSeconds);
}

bool UVCCombatComponent::CanBeKnockedDown() const
{
	if (!HasAuthority() || bIsDead || bIsDowned || KnockDown.bDown)
	{
		return false;
	}
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	const UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
	if (!Movement)
	{
		return false;
	}
	// Walking or falling only: not swimming, not seated (MOVE_None), not in debug flight (MOVE_Flying).
	const EMovementMode Mode = Movement->MovementMode;
	if (Mode != MOVE_Walking && Mode != MOVE_NavWalking && Mode != MOVE_Falling)
	{
		return false;
	}
	if (const UVCMovementComponent* VCMovement = Cast<UVCMovementComponent>(Movement))
	{
		if (VCMovement->IsSeated() || VCMovement->IsDebugFlying())
		{
			return false;
		}
	}
	if (Character->Implements<UCGFSeatOccupantInterface>() && ICGFSeatOccupantInterface::Execute_IsSeated(Character))
	{
		return false;
	}
	// The set must have a fall and a get-up: an animal's has neither, and is hurt and thrown but stays on its feet.
	const UVCActionMontageComponent* Montages = Character->FindComponentByClass<UVCActionMontageComponent>();
	return Montages && Montages->CanKnockDown();
}

EVCHitDirection UVCCombatComponent::SideOfStrike(const FCGFStrike& Strike, const FVector& Push) const
{
	const AActor* Owner = GetOwner();
	if (!Owner)
	{
		return EVCHitDirection::Front;
	}
	// The side the push came from, as a hit reaction's: the push points away from its source.
	if (!Push.IsNearlyZero())
	{
		const ACharacter* Character = Cast<ACharacter>(Owner);
		const FVector Up = FVCGravityFrame::GetUp(Character ? Character->GetCharacterMovement() : nullptr);
		return UVCActionAnimSet::DirectionOfHit(Owner->GetActorForwardVector(), Up, -Push);
	}
	// No push: the side of the hit's source, as for any hit.
	if (const UVCActionMontageComponent* Montages = Owner->FindComponentByClass<UVCActionMontageComponent>())
	{
		return static_cast<EVCHitDirection>(FMath::Clamp(Montages->GetHitDirection(Strike.Damage), 0, 3));
	}
	return EVCHitDirection::Front;
}

void UVCCombatComponent::EnterKnockDown(EVCHitDirection Side, float Seconds, AActor* Instigator)
{
	KnockDown.bDown = true;
	KnockDown.Side = Side;
	bGettingUp = false;
	ApplyKnockDownToMovement();

	if (UAbilitySystemComponent* ASC = GetAbilitySystemComponent())
	{
		ASC->AddLooseGameplayTag(CGFGameplayTags::State_KnockedDown, 1, EGameplayTagReplicationState::TagOnly);
		// Whatever ability ran (an attack, a block, a draw) ends: the tag then keeps new ones from starting.
		ASC->CancelAllAbilities();

		FGameplayEventData EventData;
		EventData.EventTag = CGFGameplayTags::Event_Combat_KnockedDown;
		EventData.Instigator = Instigator;
		EventData.Target = GetOwner();
		ASC->HandleGameplayEvent(EventData.EventTag, &EventData);
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(KnockDownTimerHandle, this, &UVCCombatComponent::HandleKnockDownTimer, Seconds, false);
	}

	UE_LOG(LogVoxelCharacter, Log, TEXT("%s is knocked down for %.2f s (by %s)."), *GetNameSafe(GetOwner()), Seconds, *GetNameSafe(Instigator));
	OnKnockDownChanged.Broadcast(true, Side);
}

void UVCCombatComponent::HandleKnockDownTimer()
{
	if (!KnockDown.bDown)
	{
		return;
	}
	UWorld* World = GetWorld();
	if (bGettingUp || !World)
	{
		EndKnockDown();
		return;
	}
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	const UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
	const EMovementMode Mode = Movement ? Movement->MovementMode.GetValue() : MOVE_None;
	if (Mode == MOVE_Falling)
	{
		// Still in the air: looked at again until it lands. One that never lands falls out of the world, whose rule
		// destroys it (EndPlay clears the state).
		World->GetTimerManager().SetTimer(KnockDownTimerHandle, this, &UVCCombatComponent::HandleKnockDownTimer, LandPollSeconds, false);
		return;
	}
	if (Mode != MOVE_Walking && Mode != MOVE_NavWalking)
	{
		// Landed in water, or its movement went off: no get-up to play from there.
		EndKnockDown();
		return;
	}
	// On the ground: the get-up for everyone; the state ends when it does (a dedicated server waits its length).
	UVCActionMontageComponent* Montages = Character->FindComponentByClass<UVCActionMontageComponent>();
	const float Length = Montages ? Montages->PlayGetUpForEveryone(KnockDown.Side) : UVCActionMontageComponent::DefaultGetUpSeconds;
	if (Length <= 0.f)
	{
		EndKnockDown();
		return;
	}
	bGettingUp = true;
	World->GetTimerManager().SetTimer(KnockDownTimerHandle, this, &UVCCombatComponent::HandleKnockDownTimer, Length, false);
}

void UVCCombatComponent::EndKnockDown()
{
	if (!HasAuthority() || !KnockDown.bDown)
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(KnockDownTimerHandle);
	}
	bGettingUp = false;
	KnockDown.bDown = false;
	ApplyKnockDownToMovement();
	if (UAbilitySystemComponent* ASC = GetAbilitySystemComponent())
	{
		if (ASC->HasMatchingGameplayTag(CGFGameplayTags::State_KnockedDown))
		{
			ASC->RemoveLooseGameplayTag(CGFGameplayTags::State_KnockedDown, 1, EGameplayTagReplicationState::TagOnly);
		}
	}
	UE_LOG(LogVoxelCharacter, Log, TEXT("%s is up again."), *GetNameSafe(GetOwner()));
	OnKnockDownChanged.Broadcast(false, KnockDown.Side);
}

void UVCCombatComponent::OnRep_KnockDown(const FVCKnockDown& Previous)
{
	// The movement's hold first, whatever changed and whoever listens: a value that arrives before play began reaches
	// no listener, and the owner's moves from here must take no input as the server's simulation of them does.
	ApplyKnockDownToMovement();
	// Only a change of the flag: a side that changed alone (it cannot while down) shows nothing new.
	if (Previous.bDown != KnockDown.bDown)
	{
		OnKnockDownChanged.Broadcast(KnockDown.bDown, KnockDown.Side);
	}
}

void UVCCombatComponent::ApplyKnockDownToMovement() const
{
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	if (UVCMovementComponent* Movement = Character ? Cast<UVCMovementComponent>(Character->GetCharacterMovement()) : nullptr)
	{
		Movement->SetMoveInputLocked(KnockDown.bDown);
	}
}
