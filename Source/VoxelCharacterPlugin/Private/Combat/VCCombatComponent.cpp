// Copyright Daniel Raquel. All Rights Reserved.

#include "Combat/VCCombatComponent.h"
#include "Combat/VCBlockAbility.h"
#include "Combat/VCDamageEffect.h"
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
}

void UVCCombatComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UninitializeFromAbilitySystem();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DownedTimerHandle);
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
	return Result;
}

bool UVCCombatComponent::LaunchOwner(const FVector& Push)
{
	ACharacter* Character = Cast<ACharacter>(GetOwner());
	const UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
	// A movement mode of none (seated, dead) takes no launch: the movement component would drop it anyway.
	if (Push.IsNearlyZero() || !Movement || Movement->MovementMode == MOVE_None)
	{
		return false;
	}
	Character->LaunchCharacter(Push, /*bXYOverride=*/true, /*bZOverride=*/true);
	return true;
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
	bool bChanged = bIsDead || bIsDowned;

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
