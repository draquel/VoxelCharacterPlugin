// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Interfaces/CGFDamageableInterface.h"
#include "Types/CGFCombatTypes.h"
#include "Core/VCTypes.h"
#include "Animation/VCActionAnimSet.h"
#include "VCCombatComponent.generated.h"

class UAbilitySystemComponent;
class UGameplayEffect;
struct FOnAttributeChangeData;

/**
 * A knock-down (vehicle P5c): whether the combatant lies, and the side the push came from (the fall and the get-up are
 * chosen by side). Replicated on the combat component; the State.KnockedDown loose tag goes with it on the ability system.
 */
USTRUCT()
struct VOXELCHARACTERPLUGIN_API FVCKnockDown
{
	GENERATED_BODY()

	/** Down: from the strike that put it down until its get-up ends. */
	UPROPERTY()
	bool bDown = false;

	/** The side the push came from, about the combatant's up. */
	UPROPERTY()
	EVCHitDirection Side = EVCHitDirection::Front;
};

/** A knock-down began (true) or ended (false), with its side: on the server as it is set, on a client as it arrives. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnVCKnockDownChanged, bool, bDown, EVCHitDirection, Side);

/**
 * Makes its owner a combatant: faction, damage intake, death / knock-out state.
 *
 * Implements ICGFDamageableInterface (found via UCGFCombatStatics::FindDamageable)
 * so attackers never need to know the pawn class. Works for both ASC placements —
 * the player (ASC on AVCPlayerState) and NPCs (ASC on the pawn) — because it
 * resolves the ASC through IAbilitySystemInterface, not FindComponentByClass.
 *
 * Lifecycle: the owner calls InitializeWithAbilitySystem once its ASC is bound
 * (player: PossessedBy / OnRep_PlayerState; NPC: BeginPlay). From then on the
 * component watches Health and, on authority, turns zero health into Dead or
 * Downed per OutOfHealthPolicy. State replicates through bIsDead / bIsDowned
 * (for client visuals) and through replicated loose tags State.Dead / State.Downed
 * (for ability activation checks on every machine).
 *
 * Damage application is server-only: UVCCombatComponent::ApplyDamage validates,
 * builds a UVCDamageEffect spec and applies it; the attribute set and
 * UVCDamageExecution do the arithmetic.
 */
UCLASS(ClassGroup = (VoxelCharacter), meta = (BlueprintSpawnableComponent))
class VOXELCHARACTERPLUGIN_API UVCCombatComponent : public UActorComponent, public ICGFDamageableInterface
{
	GENERATED_BODY()

public:
	UVCCombatComponent();

	// =================================================================
	// Configuration
	// =================================================================

	/** Faction.* this combatant fights for. Empty = non-combatant (never a valid target). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Replicated, Category = "VoxelCharacter|Combat", meta = (Categories = "Faction"))
	FGameplayTag FactionTag;

	/** What zero health means for this combatant. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Combat")
	EVCOutOfHealthPolicy OutOfHealthPolicy = EVCOutOfHealthPolicy::Die;

	/** Seconds a Downed combatant stays recoverable before being promoted to Dead. 0 = never. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Combat", meta = (ClampMin = "0"))
	float DownedTimeout = 0.f;

	/** Effect applied per hit. Defaults to UVCDamageEffect; swap for a subclass to add modifiers. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Combat")
	TSubclassOf<UGameplayEffect> DamageEffectClass;

	// =================================================================
	// Lifecycle (called by the owner)
	// =================================================================

	/**
	 * Bind to the ability system that owns this combatant's attributes. Safe to call again
	 * after a re-possess; the previous binding is dropped first.
	 * @param ASC Ability system component holding UVCCharacterAttributeSet. Null unbinds.
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Combat")
	void InitializeWithAbilitySystem(UAbilitySystemComponent* ASC);

	/** Drop the attribute binding (owner EndPlay or ASC teardown). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Combat")
	void UninitializeFromAbilitySystem();

	// =================================================================
	// Damage
	// =================================================================

	/**
	 * Server-only. Validate the hit and push it through the damage effect.
	 * @param Context The hit, as built by the attacker.
	 * @return Applied, or the specific rejection reason. Never throws, never partially applies.
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Combat")
	ECGFDamageResult ApplyDamage(const FCGFDamageContext& Context);

	/**
	 * The checks that say this combatant cannot be hit at all, in their order: no authority, dead, no ability system,
	 * invulnerable (State.Invulnerable or the owner's CanBeDamaged false), immune (IsImmuneToDamage). ApplyDamage and
	 * ReceiveStrike both call it first. The faction rule is not one of them: a friendly hit can still be pushed.
	 * @param Context The hit being checked.
	 * @return The first refusal, or Applied when none refuses.
	 */
	ECGFDamageResult CanBeHit(const FCGFDamageContext& Context) const;

	/**
	 * The push the death that ended this combatant carried, in cm/s: a strike's push when a strike killed it, else zero.
	 * Replicated with the death (set before bIsDead in the same update), so each machine's ragdoll starts with it.
	 * Cleared by a revive and by binding a new ability system.
	 * @return The death's push, world space, cm/s; zero when the death had none.
	 */
	FVector GetDeathPush() const { return DeathPush; }

	/** The fastest a strike launches this combatant, cm/s (30 m/s): a faster push is cut to this speed. */
	static constexpr float MaxStrikePushSpeed = 3000.f;

	// =================================================================
	// Knock-down (vehicle P5c)
	// =================================================================

	/** The seconds a knock-down lasts when a strike's are not a number. */
	static constexpr float DefaultDownSeconds = 2.5f;
	/** The fewest and the most seconds a knock-down lies before its get-up. */
	static constexpr float MinDownSeconds = 0.1f;
	static constexpr float MaxDownSeconds = 30.f;
	/** Past its seconds, a combatant still in the air is looked at again this often until it lands (seconds). */
	static constexpr float LandPollSeconds = 0.1f;

	/**
	 * A strike's seconds down as they are used: clamped to MinDownSeconds and MaxDownSeconds, DefaultDownSeconds when not a
	 * number.
	 * @param Seconds The strike's DownSeconds
	 * @return Seconds, finite, from 0.1 to 30
	 */
	static float ClampDownSeconds(float Seconds);

	/** Whether this combatant is knocked down: from the strike until its get-up ends (every machine). */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Combat")
	bool IsKnockedDown() const { return KnockDown.bDown; }

	/**
	 * Whether the hurt being applied now comes with a strike's push (inside ReceiveStrike, server only): the montage
	 * component plays no flinch for it, whose root motion would take the push's place (G545).
	 * @return True while a strike with a push is applying its damage.
	 */
	bool IsTakingStrikePush() const { return !PendingStrikePush.IsNearlyZero(); }

	/** The side the push that knocked this combatant down came from (Front when it is not down). */
	EVCHitDirection GetKnockDownSide() const { return KnockDown.Side; }

	/** Whether a knocked-down combatant is in its get-up (server). */
	bool IsGettingUp() const { return bGettingUp; }

	/**
	 * Whether a strike may knock this combatant down now: walking or falling, not seated, not in debug flight, not dead,
	 * downed or down already, and its montage component's set can fall and get up (UVCActionMontageComponent::CanKnockDown).
	 * @return True when it can go down
	 */
	bool CanBeKnockedDown() const;

	/**
	 * Server: ends a knock-down at once, with no get-up (a death, a downing, a revive, or a combatant that never landed).
	 * Nothing happens when it is not down or without authority.
	 */
	void EndKnockDown();

	/** A knock-down began or ended: on the server as it is set, on a client as it arrives (OnRep_KnockDown). */
	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Combat")
	FOnVCKnockDownChanged OnKnockDownChanged;

	/**
	 * Server-only. Force death regardless of health (downed timeout, scripted kills, debug).
	 * @param Context Recorded as the killing hit; may be empty.
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Combat")
	void Kill(const FCGFDamageContext& Context);

	/**
	 * Server-only. Clear Dead / Downed and restore health. Also clears a State.Dead / State.Downed
	 * tag left on a persistent ASC (player state) by a previous avatar, which is why the player
	 * calls it on respawn even though the new component's own flags are already clear.
	 * @param HealthFraction Fraction of MaxHealth to restore to (0..1).
	 * @return True if any state was cleared or health was set.
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Combat")
	bool Revive(float HealthFraction = 1.f);

	// =================================================================
	// Queries
	// =================================================================

	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Combat")
	bool IsDowned() const { return bIsDowned; }

	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Combat")
	float GetHealth() const;

	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Combat")
	float GetMaxHealth() const;

	/** Health / MaxHealth, 0 when MaxHealth is 0. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Combat")
	float GetHealthNormalized() const;

	/** The ASC this combatant's attributes live on, resolved through IAbilitySystemInterface. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Combat")
	UAbilitySystemComponent* GetAbilitySystemComponent() const;

	// =================================================================
	// Events
	// =================================================================

	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Combat")
	FOnVCHealthChanged OnHealthChanged;

	/** Died. Server: the killing hit. Clients: empty context. Fires once per death. */
	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Combat")
	FOnVCCombatantStateChanged OnDied;

	/** A damaging hit landed (server only): its context names the attacker. NPCs retaliate from it (QA R16). */
	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Combat")
	FOnVCCombatantStateChanged OnDamaged;

	/** Knocked out (OutOfHealthPolicy::Downed). Same server/client context rule as OnDied. */
	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Combat")
	FOnVCCombatantStateChanged OnDowned;

	/** Revived from Dead / Downed. Server only. */
	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Combat")
	FOnVCCombatantRevived OnRevived;

	// =================================================================
	// ICGFDamageableInterface
	// =================================================================

	virtual FGameplayTag GetFactionTag_Implementation() const override { return FactionTag; }
	virtual bool IsDead_Implementation() const override { return bIsDead; }
	virtual bool IsImmuneToDamage_Implementation(const FCGFDamageContext& Context) const override { return false; }

	/**
	 * Server only. A strike, in the order of the vehicle design's section 6.5: down already (Rejected_Down, nothing
	 * else); the hit checks (CanBeHit); the hurt through ApplyDamage when the strike has damage (a friendly refusal still
	 * pushes); out of health, the death or the downing as for any hit, the death carrying the push for the ragdoll;
	 * otherwise the launch, and the knock-down when the strike asks for one and CanBeKnockedDown allows it.
	 * @param Strike The hurt, the push and the knock-down asked for.
	 * @return The checks' refusal, Rejected_Down, Rejected_Friendly, what ApplyDamage returned, or Applied for a strike
	 *         with no damage; bPushed when the character was launched, bKnockedDown when it went down.
	 */
	virtual FCGFStrikeResult ReceiveStrike_Implementation(const FCGFStrike& Strike) override;

	// =================================================================
	// UActorComponent
	// =================================================================

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	friend struct FVCStrikeTestAccess; // the strike tests set the replicated knock-down as a client receives it

	/**
	 * The knock-down (vehicle P5c): set on the server by a strike and cleared when the get-up ends; a client reacts to it
	 * in OnRep_KnockDown, a machine that learns of it late included.
	 */
	UPROPERTY(ReplicatedUsing = OnRep_KnockDown)
	FVCKnockDown KnockDown;

	/**
	 * A client: the knock-down arrived. Broadcasts OnKnockDownChanged when down changed; nothing when it did not.
	 * @param Previous The value before it
	 */
	UFUNCTION()
	void OnRep_KnockDown(const FVCKnockDown& Previous);

	/**
	 * Server: puts this combatant down for a time: the state, the tag, Event.Combat.KnockedDown, its abilities cancelled,
	 * OnKnockDownChanged, and the timer of its seconds.
	 * @param Side       The side the push came from
	 * @param Seconds    The seconds it lies (ClampDownSeconds already)
	 * @param Instigator Who struck, for the event; may be null
	 */
	void EnterKnockDown(EVCHitDirection Side, float Seconds, AActor* Instigator);

	/**
	 * Server: the knock-down's timer. Its seconds over: on the ground the get-up is sent and the state ends its length
	 * later; in the air it waits for the ground (looked at every LandPollSeconds; one that never lands is the world's
	 * fall rule's, which destroys it); in any other mode (water, no movement) it ends at once. The get-up over: the
	 * state ends.
	 */
	void HandleKnockDownTimer();

	/**
	 * Every machine, at each change of the knock-down: the owner's movement takes no input while it is down
	 * (UVCMovementComponent::SetMoveInputLocked, G551), on the server as on a client that learns it by replication.
	 */
	void ApplyKnockDownToMovement() const;

	/**
	 * The side a strike came from for this combatant: the source placed against the push, else the strike's causer,
	 * instigator or hit location; Front with none.
	 * @param Strike The strike
	 * @param Push   Its push as used (finite, clamped), cm/s
	 * @return The side about the combatant's up
	 */
	EVCHitDirection SideOfStrike(const FCGFStrike& Strike, const FVector& Push) const;

	/** Server: the knock-down is in its get-up (the state ends when it does). */
	bool bGettingUp = false;
	FTimerHandle KnockDownTimerHandle;

	/**
	 * The push of the strike that killed this combatant, cm/s (GetDeathPush). Set on the server before bIsDead, in the
	 * same function, so it travels in the same update and is here when OnRep_IsDead starts a client's ragdoll.
	 */
	UPROPERTY(Replicated)
	FVector_NetQuantize10 DeathPush = FVector::ZeroVector;

	/** Replicated so clients can play death visuals without reading the ASC. */
	UPROPERTY(ReplicatedUsing = OnRep_IsDead)
	bool bIsDead = false;

	UPROPERTY(ReplicatedUsing = OnRep_IsDowned)
	bool bIsDowned = false;

	UFUNCTION()
	void OnRep_IsDead();

	UFUNCTION()
	void OnRep_IsDowned();

	/** Health attribute delegate target. */
	void HandleHealthChanged(const FOnAttributeChangeData& Data);

	/** MaxHealth attribute delegate target: re-broadcast OnHealthChanged so health readouts follow armour changes. */
	void HandleMaxHealthChanged(const FOnAttributeChangeData& Data);

	/** Authority: Health hit zero while alive. Routes to EnterDowned / EnterDead per policy. */
	void HandleOutOfHealth();

	void EnterDowned();
	void EnterDead();
	void HandleDownedTimeout();

	bool HasAuthority() const;

	/**
	 * Authority: launch the owning character with a strike's push (ACharacter::LaunchCharacter, both overrides). A
	 * movement that ticks slowly (an NPC brain's rest or far rate) is woken to tick every frame from the next one, a frame
	 * long, so the launch is taken then and not at the end of the interval.
	 * @param Push The push, finite and cut to MaxStrikePushSpeed already, cm/s.
	 * @return True when launched: false for a zero push, an owner that is not a character, or a movement mode of none
	 *         (seated, dead).
	 */
	bool LaunchOwner(const FVector& Push);

	/** The push of the strike being received, for EnterDead to keep as DeathPush; zero outside ReceiveStrike. */
	FVector PendingStrikePush = FVector::ZeroVector;

	/** ASC the Health delegate is bound on. */
	TWeakObjectPtr<UAbilitySystemComponent> BoundASC;
	FDelegateHandle HealthChangedHandle;
	FDelegateHandle MaxHealthChangedHandle;
	FTimerHandle DownedTimerHandle;

	/** The hit that most recently got through ApplyDamage; reported as the killing/downing hit. */
	FCGFDamageContext LastDamageContext;
};
