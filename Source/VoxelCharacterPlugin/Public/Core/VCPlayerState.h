// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerState.h"
#include "AbilitySystemInterface.h"
#include "GameplayTagContainer.h"
#include "Core/VCTypes.h"
#include "VCPlayerState.generated.h"

class UAbilitySystemComponent;
class UVCCharacterAttributeSet;
class UVCCombatAttributeSet;
class UGameplayEffect;
class UGameplayAbility;
class UVCCharacterAppearance;

/** The player's appearance changed (the server when it resolves one, clients when it replicates). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnVCAppearanceChanged);

/**
 * Player state that owns the Ability System Component.
 *
 * Hosting the ASC here means attributes, cooldowns, and persistent
 * gameplay effects survive character death and respawn.
 */
UCLASS()
class VOXELCHARACTERPLUGIN_API AVCPlayerState : public APlayerState, public IAbilitySystemInterface
{
	GENERATED_BODY()

public:
	AVCPlayerState();

	// --- IAbilitySystemInterface ---
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

	/** Direct access to the character attribute set. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|GAS")
	UVCCharacterAttributeSet* GetCharacterAttributes() const { return CharacterAttributes; }

	/** Direct access to the combat attribute set (AttackPower, Defense). */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|GAS")
	UVCCombatAttributeSet* GetCombatAttributes() const { return CombatAttributes; }

	/**
	 * Melee attack ability granted alongside DefaultAbilities. Defaults to UVCMeleeAttackAbility
	 * in C++ so the demo needs no Blueprint edit; None disables the native melee attack.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|GAS")
	TSubclassOf<UGameplayAbility> MeleeAttackAbilityClass;

	/**
	 * The bow's attack, granted with the melee attack (ranged combat plan B3). Defaults to UVCRangedAttackAbility; None
	 * disables shooting.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|GAS")
	TSubclassOf<UGameplayAbility> RangedAttackAbilityClass;

	/** The shield's guard, granted with the attacks (D94). Defaults to UVCBlockAbility; None disables blocking. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|GAS")
	TSubclassOf<UGameplayAbility> BlockAbilityClass;

	/**
	 * The dodge and the roll (the sword moves plan, D170), granted with the attacks. Defaults to UVCDodgeAbility; None
	 * disables them.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|GAS")
	TSubclassOf<UGameplayAbility> DodgeAbilityClass;

	// --- Death / Respawn ---

	/** GameplayEffect applied on respawn to reset vitals to max. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|GAS|Respawn")
	TSubclassOf<UGameplayEffect> RespawnResetEffect;

	/** GEs tagged with any of these are removed on death (temporary buffs). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|GAS|Respawn")
	FGameplayTagContainer DeathCleanseTags;

	/** Strip death-cleansable effects and apply the respawn reset GE. */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|GAS|Respawn")
	void HandleRespawnAttributeReset();

	/** Default abilities granted once on first possession. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|GAS")
	TArray<TSubclassOf<UGameplayAbility>> DefaultAbilities;

	/** True after default abilities have been granted (prevents re-grant). */
	bool bAbilitiesGranted = false;

	// --- Items across death ---

	/** Items the dying avatar was carrying; consumed by the next avatar's PossessedBy. Server only. */
	UPROPERTY(BlueprintReadOnly, Category = "VoxelCharacter|Items")
	FVCItemSnapshot PendingItemSnapshot;

	/** True while PendingItemSnapshot waits for a new avatar. */
	UPROPERTY(BlueprintReadOnly, Category = "VoxelCharacter|Items")
	bool bHasPendingItemSnapshot = false;

	/**
	 * The game mode's starting items were given to this player (AVCGameModeBase::GiveStartingItems, G406): a respawned
	 * avatar gets none again. Saved and loaded with the player (ExportSaveState, ImportSaveState). Server only, never
	 * replicated.
	 */
	bool bStartingItemsGiven = false;

	/**
	 * The starting item lines given so far while bStartingItemsGiven is false (a line the bag had no room for is given at a
	 * later possession): GiveStartingItems skips these, so no line is given twice. A line is its name and count, so a list
	 * changed between sessions can give a changed line again. Empty once the gift is done. Saved and loaded with the
	 * player; server only, never replicated.
	 */
	TArray<FVCStartingItem> StartingItemsGivenLines;

	/**
	 * An avatar of this player has done its possession item work this session (AVCCharacterBase: the snapshot restored,
	 * the starting items given, the saved vitals applied). A save imported after it wins (ImportSaveState): its record of
	 * the gift is taken whole and its bag replaces the avatar's, an empty one too, and the starting items it still owes
	 * are given then. Server only, not replicated, not saved.
	 */
	bool bPossessionItemWorkDone = false;

	// --- Rest point (feature 8: campsites) ---

	/** Authority: remember where the player last rested (the AtLastRest respawn policy uses it). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Rest")
	void SetRespawnPoint(const FTransform& Point);

	/** Authority: forget the rest point (back to the policy's fallback). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Rest")
	void ClearRespawnPoint();

	/** @return True and the point when the player has rested somewhere. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Rest")
	bool GetRespawnPoint(FTransform& OutPoint) const;

	// --- Save (feature 9) ---

	/**
	 * Stable key a save file stores this player under: the unique net id, or Local0 without one. A Null online
	 * subsystem id keeps its machine part, with the save key suffix (SetSaveKeySuffix) after it. Meaningful on the server.
	 */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Save")
	FString GetSaveKey() const;

	/**
	 * Pure: the save key for a net id (GetSaveKey).
	 * @param NetId   The unique net id as a string; empty: no id
	 * @param bNullId True when the id is the Null online subsystem's ("<machine>-<32 hex>", a fresh GUID per session)
	 * @param Suffix  Appended to a Null id's machine part after a dash (the PIE instance, G271); empty: none
	 * @return The key: a Null id's machine part with the suffix, any other id as it is, Local0 without one
	 */
	static FString ComposeSaveKey(const FString& NetId, bool bNullId, const FString& Suffix);

	/**
	 * Authority: a suffix for the save key of a Null id (the game mode sets "PIE<n>" for a play-in-editor instance
	 * after the first, so two players on one machine do not share one save entry; G271).
	 * @param Suffix The suffix; empty: none
	 */
	void SetSaveKeySuffix(const FString& Suffix) { SaveKeySuffix = Suffix; }

	/**
	 * Authority: the player's map exploration, as the owning client reported it (UVCMapExplorationComponent) or a
	 * save restored it; ExportSaveState writes it for a remote player (a local player's comes from its own map).
	 * @param Encoded   The explored mask (UVoxelMapSubsystem::ExportExploredTiles)
	 * @param TileCount The tiles it holds
	 */
	void SetMapExplored(const FString& Encoded, int32 TileCount);

	/** @return The tiles of the last explored mask SetMapExplored kept (server only). */
	int32 GetMapExploredTileCount() const { return MapExploredTileCount; }

	/** Authority: everything about this player worth saving, including the live avatar's items, position and vitals. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "VoxelCharacter|Save")
	void ExportSaveState(FVCPlayerSaveState& OutState) const;

	/**
	 * Authority: apply a saved state. Progression and the rest point apply now. Items become the
	 * pending snapshot, the last transform the pending spawn transform and the vitals pending: a
	 * possessed avatar takes them immediately (AVCCharacterBase::ApplyPendingSaveState), otherwise
	 * the next spawn / possess does.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "VoxelCharacter|Save")
	void ImportSaveState(const FVCPlayerSaveState& State);

	/** Authority: where the next spawned pawn should stand (consumed by the game mode). */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Save")
	void SetPendingSpawnTransform(const FTransform& Transform);

	/** Authority: take the pending spawn transform. @return False when none is pending. */
	bool ConsumePendingSpawnTransform(FTransform& OutTransform);

	/** Authority: apply pending saved vitals to the ability system (the character calls this after restoring items). */
	void ApplyPendingVitals();

	/**
	 * Authority: remember the live avatar's items, transform and vitals so ExportSaveState still has
	 * them once the pawn is gone (the controller calls this from PawnLeavingGame: on PIE stop and on
	 * disconnect the engine destroys the pawn before Logout).
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "VoxelCharacter|Save")
	void CaptureAvatarState();

	// --- Progression (feature 4: dungeon objectives) ---

	/** @return The replicated progression counters. */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Progression")
	const FVCProgressionStats& GetProgression() const { return Progression; }

	/**
	 * Authority: record a cleared dungeon objective for this player.
	 * @param bBossKilled True when this player landed the killing blow on the boss.
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Progression")
	void AddDungeonCleared(bool bBossKilled = true);

	/** Fires on the server when counters change and on every client when they replicate. */
	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Progression")
	FOnVCProgressionChanged OnProgressionChanged;

	// --- Appearance (character animation P6) ---

	/** @return The body the player wears: resolved on the server, replicated (null: the pawn Blueprint's own body) */
	const TSoftObjectPtr<UVCCharacterAppearance>& GetAppearance() const { return Appearance; }

	/**
	 * Authority: the player's own choice of body, saved with the player; null leaves it to the game mode and the settings.
	 * Resolves the appearance again.
	 * @param Choice The appearance, or null
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "VoxelCharacter|Appearance")
	void SetChosenAppearance(const TSoftObjectPtr<UVCCharacterAppearance>& Choice);

	/**
	 * Authority: works out the body the player wears: its own choice, else the game mode's PlayerAppearance, else the
	 * project settings' for the voxel world's meshing mode, else their default (null: the pawn Blueprint's own body).
	 */
	void ResolveAppearance();

	/** Fires on the server when the appearance changes and on every client when it replicates. */
	UPROPERTY(BlueprintAssignable, Category = "VoxelCharacter|Appearance")
	FOnVCAppearanceChanged OnAppearanceChanged;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	UFUNCTION()
	void OnRep_Progression();

	UFUNCTION()
	void OnRep_Appearance();

	/** The body the player wears (ResolveAppearance). */
	UPROPERTY(ReplicatedUsing = OnRep_Appearance)
	TSoftObjectPtr<UVCCharacterAppearance> Appearance;

	/** The player's own choice (server only; saved). */
	TSoftObjectPtr<UVCCharacterAppearance> ChosenAppearance;

	UPROPERTY(ReplicatedUsing = OnRep_Progression, BlueprintReadOnly, Category = "VoxelCharacter|Progression")
	FVCProgressionStats Progression;

	/** Last rest point (server only; survives the avatar like the item snapshot). */
	FTransform RespawnPoint;
	bool bHasRespawnPoint = false;

	/** Loaded save: spawn here next (server only). */
	FTransform PendingSpawnTransform;
	bool bHasPendingSpawnTransform = false;

	/** Loaded save: vitals to set once the next avatar is up (server only). */
	float PendingHealth = 0.f;
	float PendingStamina = 0.f;
	bool bHasPendingVitals = false;

	/** @return True when this player is the local player of this machine (standalone, a listen server's host). */
	bool IsOwnedByLocalPlayer() const;

	/** The save key's suffix for a Null id (SetSaveKeySuffix; server only). */
	FString SaveKeySuffix;

	/** The player's explored mask and its tile count (SetMapExplored; server only). */
	FString MapExploredTiles;
	int32 MapExploredTileCount = 0;

	/** Last avatar's transform / vitals (CaptureAvatarState, ImportSaveState): what a save stores without a pawn. */
	FTransform LastKnownTransform;
	bool bHasLastKnownTransform = false;
	float LastKnownHealth = 0.f;
	float LastKnownStamina = 0.f;
	bool bHasLastKnownVitals = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "VoxelCharacter|GAS")
	TObjectPtr<UAbilitySystemComponent> AbilitySystemComponent;

	UPROPERTY()
	TObjectPtr<UVCCharacterAttributeSet> CharacterAttributes;

	UPROPERTY()
	TObjectPtr<UVCCombatAttributeSet> CombatAttributes;
};
