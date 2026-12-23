// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "AbilitySystemInterface.h"
#include "GameplayTagContainer.h"
#include "Types/CGFCombatTypes.h"
#include "Core/VCAnimatedCharacter.h"
#include "Effects/VCRagdollBuoyancy.h"
#include "VCNPCCharacterBase.generated.h"

class UAbilitySystemComponent;
class UVCCharacterAttributeSet;
class UVCCombatAttributeSet;
class UVCCombatComponent;
class UVCActionMontageComponent;
class UVCAppearanceComponent;
class UVCCharacterAppearance;
class UVCLocomotionAnimSet;
class UPrimaryDataAsset;
class UStaticMeshComponent;
class UGameplayAbility;
class UWidgetComponent;
class UVCNPCHealthBarWidget;

/**
 * Base pawn for anything that fights but is not a player: dungeon enemies,
 * bosses, training dummies, later surface NPCs.
 *
 * Unlike AVCCharacterBase (ASC on the player state so attributes survive
 * respawn), an NPC owns its ability system component and attribute sets
 * directly — there is no player state and death is final for the pawn.
 *
 * Provides health, combat attributes, faction and the death flow. Movement is
 * the stock character movement component; AI controllers, abilities and
 * voxel-terrain awareness are added by subclasses / later features.
 */
UCLASS()
class VOXELCHARACTERPLUGIN_API AVCNPCCharacterBase : public ACharacter, public IAbilitySystemInterface,
	public IVCAnimatedCharacter
{
	GENERATED_BODY()

public:
	AVCNPCCharacterBase(const FObjectInitializer& ObjectInitializer);

	// --- IAbilitySystemInterface ---
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

	/**
	 * Move input is ignored by the controller's rule and while knocked down (vehicle P5c): the brain's AddMovementInput
	 * moves nothing until the NPC is up.
	 * @return Whether move input is ignored now
	 */
	virtual bool IsMoveInputIgnored() const override;

	// --- IVCAnimatedCharacter (character animation P2): an NPC is always drawn in third person ---
	virtual EVCViewMode GetAnimViewMode() const override { return EVCViewMode::ThirdPerson; }
	virtual FGameplayTag GetAnimActionSet() const override;
	virtual const UVCCombatComponent* GetAnimCombatComponent() const override;
	virtual const UVCLocomotionAnimSet* GetAnimLocomotionSet() const override { return LocomotionAnimSet; }

	// =================================================================
	// Components
	// =================================================================

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|GAS")
	TObjectPtr<UAbilitySystemComponent> AbilitySystemComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Combat")
	TObjectPtr<UVCCombatComponent> CombatComponent;

	/** Plays the NPC's action montages for every machine (character animation P3). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Animation")
	TObjectPtr<UVCActionMontageComponent> ActionMontages;

	/** Dresses the mesh in Appearance on every machine (character animation P6). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Animation")
	TObjectPtr<UVCAppearanceComponent> AppearanceComponent;

	/** The NPC's body (character animation P6); empty: the Blueprint's own mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Appearance")
	TSoftObjectPtr<UVCCharacterAppearance> Appearance;

	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|GAS")
	UVCCharacterAttributeSet* GetCharacterAttributes() const { return CharacterAttributes; }

	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|GAS")
	UVCCombatAttributeSet* GetCombatAttributes() const { return CombatAttributes; }

	// =================================================================
	// Configuration
	// =================================================================

	/** Health and MaxHealth at spawn. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Combat", meta = (ClampMin = "1"))
	float StartingMaxHealth = 100.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Combat", meta = (ClampMin = "0"))
	float StartingAttackPower = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Combat", meta = (ClampMin = "0"))
	float StartingDefense = 0.f;

	/** Abilities granted on the server at BeginPlay. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|GAS")
	TArray<TSubclassOf<UGameplayAbility>> DefaultAbilities;

	/** Seconds after death before the actor is destroyed. 0 = leave the corpse. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Combat", meta = (ClampMin = "0"))
	float DestroyAfterDeathDelay = 10.f;

	/** Let the possessing AVCNPCAIController think and move (feature 5). False = a training dummy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|AI")
	bool bAIEnabled = true;

	/** The action set the NPC animates with (Equipment.AnimSet.*): what it fights with. Unset = HeldItem's, else Unarmed. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Animation", meta = (Categories = "Equipment.AnimSet"))
	FGameplayTag ActionSet;

	/**
	 * The item the NPC holds in its main hand, as the player would hold it (character animation P7): its Equipment
	 * fragment's mesh on the hand (the fragment's bone, else hand_r, at its attach offset), its stance layer linked and its
	 * action set (when ActionSet is unset). An ItemInventoryPlugin item definition; without that plugin it holds nothing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Animation", meta = (AllowedClasses = "/Script/ItemInventoryPlugin.ItemDefinition"))
	TSoftObjectPtr<UPrimaryDataAsset> HeldItem;

	/** The body's own locomotion for the creature template AnimBP (an animal's, P7); null for a Mannequin body. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Animation")
	TObjectPtr<UVCLocomotionAnimSet> LocomotionAnimSet;

	/** Faction applied to the combat component at BeginPlay when set (Faction.Animal for wildlife); unset = the component's default (Monster). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Combat", meta = (Categories = "Faction"))
	FGameplayTag Faction;

	/** Hostile hunts, Prey flees (feature 10). The AI controller reads it on possess. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|AI")
	EVCNPCBehavior Behavior = EVCNPCBehavior::Hostile;

	/** Roam this far around the spawn point when there is nothing to do (0 = stand still; dungeon enemies patrol instead). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|AI", meta = (ClampMin = "0"))
	float WanderRadius = 0.f;

	/** Hostiles: idle NPCs of this class within the radius join a chase this one starts (0 = lone hunter). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|AI", meta = (ClampMin = "0"))
	float PackRadius = 0.f;

	/** Perception radius for this creature (0 = the controller's default, 1200). Wolves hunt from further out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|AI", meta = (ClampMin = "0"))
	float SightRadius = 0.f;

	/** How readily it engages (hostiles). The surface spawner pushes the entry's day / night value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|AI")
	EVCNPCTemperament Temperament = EVCNPCTemperament::Aggressive;

	/** Wary temperament: a hostile this close is engaged anyway. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|AI", meta = (ClampMin = "0"))
	float WaryEngageRadius = 400.f;

	/**
	 * Keeps away from a target carrying a lit light (a torch, ICGFLightBearerInterface): holds at the light's edge,
	 * backs off inside it, never attacks it, and gets no sight bonus from it (QA R16).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|AI")
	bool bFearsLight = false;

	/** How close a carried light keeps it (bFearsLight). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VoxelCharacter|AI", meta = (ClampMin = "0"))
	float LightFearRadius = 600.f;

	/** Group id shared by NPCs spawned together (0 = none): a hit on one alerts the whole pack. Set by the spawner. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "VoxelCharacter|AI")
	int32 PackId = 0;

	/**
	 * Change the temperament at runtime (forwarded to the AI controller).
	 * @param InTemperament New temperament
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|AI")
	void SetTemperament(EVCNPCTemperament InTemperament);

	/**
	 * Hold for the weather (the weather plan's P5; forwarded to the AI controller, and read by it when it possesses):
	 * prey stands where it is in a storm. The surface spawner sets it for the entries that hide in storms.
	 * @param bHold Whether to hold
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|AI")
	void SetWeatherHold(bool bHold);

	/** Holding for the weather (set by the surface spawner in a storm, for entries that hide in them). */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "VoxelCharacter|AI")
	bool bHoldsForWeather = false;

	/**
	 * Death visual when there is no physics asset to ragdoll (static-mesh placeholders): the body
	 * topples over ToppleSeconds and sinks a little. 0 disables.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|Combat", meta = (ClampMin = "0"))
	float ToppleSeconds = 0.4f;

	/** True after the death flow ran on this machine (authority or via replication). */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Combat")
	bool IsDead() const;

	/**
	 * Show a floating health bar over this NPC on screens that render it (not on dedicated servers): hidden until its
	 * health first changes, then shown for HealthBarVisibleSeconds after each change, removed on death. Off by default
	 * (a per-NPC choice, maybe a skill later); the training dummy turns it on. vc.UI.NPCHealthBars: 0 = never,
	 * 1 = this flag (default), 2 = every NPC.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|UI")
	bool bShowHealthBar = false;

	/** Seconds the bar stays up after the last health change. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|UI", meta = (ClampMin = "0.5"))
	float HealthBarVisibleSeconds = 5.f;

	/**
	 * Turn the floating health bar on or off at runtime (creates it when needed).
	 * @param bShow True to show the bar on health changes
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|UI")
	void SetShowHealthBar(bool bShow);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	/** The engine's, then a base no client can resolve (the terrain's collision) is not replicated (FVCReplicatedBase, G221). */
	virtual void PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker) override;

	/**
	 * The eyes: BaseEyeHeight along local up (spherical Phase 4, WM-SY12): sight traces and the melee sweep start at the
	 * head on a planet too. Without custom gravity this is the engine's location.
	 */
	virtual FVector GetPawnViewLocation() const override;

	/** Holds HeldItem: its mesh on the hand where something draws it, its stance layer linked, its action set kept. */
	void ApplyHeldItem();

	/** The held item's mesh, made at BeginPlay. */
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> HeldMeshComponent;

	/** The held item's action set (its Equipment fragment's ActionSetTag). */
	FGameplayTag HeldActionSet;

	/** A planet's ragdoll pull (AVCCharacterBase::StartRadialRagdoll); zero = none. */
	FVector RagdollGravityDirection = FVector::ZeroVector;

	/** The ragdoll's buoyancy between ticks on this machine (FVCRagdollBuoyancy: a body in water floats). */
	FVCRagdollBuoyancyState RagdollBuoyancy;

	/** Death visuals + cleanup; runs on every machine from the combat component's OnDied. */
	UFUNCTION()
	virtual void HandleDied(const FCGFDamageContext& Context);

	/** Blueprint hook for death presentation (ragdoll, VFX, loot). Called after the C++ cleanup. */
	UFUNCTION(BlueprintImplementableEvent, Category = "VoxelCharacter|Combat", meta = (DisplayName = "On Died"))
	void BP_OnDied(const FCGFDamageContext& Context);

	UPROPERTY()
	TObjectPtr<UVCCharacterAttributeSet> CharacterAttributes;

	UPROPERTY()
	TObjectPtr<UVCCombatAttributeSet> CombatAttributes;

	FTimerHandle DestroyTimerHandle;

	/** Screen-space host of the floating health bar (created at runtime while a bar is wanted). */
	UPROPERTY(Transient)
	TObjectPtr<UWidgetComponent> HealthBarComponent;

	/** Hides the bar HealthBarVisibleSeconds after the last change. */
	FTimerHandle HealthBarHideTimer;

	/** Create / remove the bar to match bShowHealthBar and vc.UI.NPCHealthBars. */
	void UpdateHealthBar();

	/** Health changed: update the bar, show it and restart the hide timer. */
	UFUNCTION()
	void HandleHealthBarHealthChanged(float NewHealth, float OldHealth, float MaxHealth);

	/** Hide the bar (timer). */
	void HideHealthBar();

	// Topple animation state (every machine; starts in HandleDied when no physics asset exists).
	bool bToppling = false;
	float ToppleElapsed = 0.f;
	FRotator ToppleStartRotation = FRotator::ZeroRotator;
	FVector ToppleStartLocation = FVector::ZeroVector;
};
