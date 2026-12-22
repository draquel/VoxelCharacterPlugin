// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "Interfaces/CGFDamageableInterface.h"
#include "Combat/VCCombatComponent.h"
#include "Core/VCNPCCharacterBase.h"
#include "VCStrikeTestActors.generated.h"

/**
 * Test-only damageable actor for the VoxelCharacter.Strike tests: it implements ICGFDamageableInterface and overrides
 * nothing, so a strike meets the interface's defaults. Lives outside the WITH_AUTOMATION_TESTS guard because UHT
 * cannot skip a conditional UCLASS.
 */
UCLASS(NotBlueprintable, NotPlaceable)
class AVCStrikeTestDamageableActor : public AActor, public ICGFDamageableInterface
{
	GENERATED_BODY()
};

/**
 * Test-only damageable component for the VoxelCharacter.Strike tests: it implements ICGFDamageableInterface and
 * overrides nothing, so a strike on its owner is found on the component and meets the interface's defaults.
 */
UCLASS(NotBlueprintable)
class UVCStrikeTestDamageableComponent : public UActorComponent, public ICGFDamageableInterface
{
	GENERATED_BODY()
};

/**
 * Test-only combat component for the VoxelCharacter.Strike tests: immune to every hit through the interface
 * (IsImmuneToDamage true), so a strike meets the immunity check and nothing else.
 */
UCLASS(NotBlueprintable)
class UVCStrikeTestImmuneCombatComponent : public UVCCombatComponent
{
	GENERATED_BODY()

public:
	virtual bool IsImmuneToDamage_Implementation(const FCGFDamageContext& Context) const override { return true; }
};

/** Test-only NPC for the VoxelCharacter.Strike tests: an NPC whose combat component is the immune one. */
UCLASS(NotBlueprintable, NotPlaceable)
class AVCStrikeTestImmuneNPC : public AVCNPCCharacterBase
{
	GENERATED_BODY()

public:
	AVCStrikeTestImmuneNPC(const FObjectInitializer& ObjectInitializer)
		: Super(ObjectInitializer.SetDefaultSubobjectClass<UVCStrikeTestImmuneCombatComponent>(TEXT("CombatComponent")))
	{
	}
};

/** Test-only listener for the VoxelCharacter.Strike tests: counts a combat component's OnDamaged broadcasts. */
UCLASS()
class UVCStrikeTestDamageListener : public UObject
{
	GENERATED_BODY()

public:
	/** How many times OnDamaged was broadcast to this listener. */
	int32 DamagedCount = 0;

	/** OnDamaged's target. @param Context The hit that landed. */
	UFUNCTION()
	void HandleDamaged(const FCGFDamageContext& Context) { ++DamagedCount; }
};
