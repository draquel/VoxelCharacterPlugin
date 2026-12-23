// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "VCInputConfig.generated.h"

/**
 * DataAsset that holds references to all Enhanced Input actions and mapping
 * contexts used by the character controller.
 *
 * Create an instance in the editor, assign your input action and mapping
 * context assets, then reference it from AVCPlayerController::InputConfig.
 */
UCLASS(BlueprintType)
class VOXELCHARACTERPLUGIN_API UVCInputConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	// ==================== Input Actions ====================

	/** 2D axis — WASD / left stick. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Move;

	/** 2D axis — mouse delta / right stick. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Look;

	/** Digital — spacebar. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Jump;

	/** Digital — E key / gamepad face button. Down uses the targeted point's first option; a hold option runs while it stays down. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Interact;

	/** Digital — G key. The targeted point's alternate option (siphon at a fuel cap), as IA_Interact does its first. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_InteractAlt;

	/** Digital — LMB — attack / mine / use. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_PrimaryAction;

	/** Digital — RMB — place / aim / alt-use. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_SecondaryAction;

	/**
	 * Digital — middle mouse button / gamepad right shoulder — the sword's secondary attack, the combo's other branch
	 * (the sword moves plan, D166); RMB stays the guard.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_SecondaryAttack;

	/** Digital — V key — switch FP / TP. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_ToggleView;

	/** Digital — Tab / I — open inventory UI. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_OpenInventory;

	/** Digital — M key — toggle world map UI. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_OpenMap;

	/** Digital — 1-9 number keys — select hotbar slot. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_HotbarSlot;

	/** 1D axis — mouse wheel — cycle hotbar. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_ScrollHotbar;

	/** Digital — Q key — drop active hotbar item. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Drop;

	/** Digital — F key — use (consume) the active hotbar item. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Use;

	/** Digital — R key — sheathe the drawn weapon, or draw the last one (the equipment sheathing plan, D79). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Sheathe;

	/** Digital — X key — sheathe the drawn weapon and draw the next carried one (D79). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_CycleWeapon;

	/** Digital — B key — toggle voxel edit mode (dig / place on the primary / secondary actions). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_ToggleEditMode;

	/** Digital — C key — open / close the hand-crafting panel (feature 8). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Craft;

	/** Hold to sprint (spends stamina). LeftShift in IMC_Gameplay. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Sprint;

	/**
	 * The dodge and the roll (the sword moves plan, D170): a roll toward the movement input, a step back without it.
	 * LeftAlt and Gamepad_FaceButton_Right in IMC_Gameplay.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Dodge;

	/** Hold to crouch (slow walk); dives while swimming. LeftCtrl in IMC_Gameplay. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Crouch;

	/** Open / close the pause menu (QA R20). P in IMC_Gameplay; the action triggers while paused. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Actions")
	TObjectPtr<UInputAction> IA_Pause;

	// ==================== Mapping Contexts ====================

	/** Base gameplay context — always active at priority 0. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Contexts")
	TObjectPtr<UInputMappingContext> IMC_Gameplay;

	/** UI overlay context — active when inventory / menus are open (priority 1). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VoxelCharacter|Input|Contexts")
	TObjectPtr<UInputMappingContext> IMC_UI;
};
