// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Testing/VCTestWorld.h"

#if WITH_AUTOMATION_TESTS

#include "Tests/VCStrikeTestActors.h"
#include "Abilities/GameplayAbility.h"
#include "AI/VCNPCAIController.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/VCActionAnimSet.h"
#include "Animation/VCActionMontageComponent.h"
#include "Combat/VCBlockAbility.h"
#include "Combat/VCCombatComponent.h"
#include "Combat/VCCombatStatics.h"
#include "Combat/VCDodgeAbility.h"
#include "Combat/VCMeleeAttackAbility.h"
#include "Combat/VCRangedAttackAbility.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/VCGameplayTags.h"
#include "Core/VCCharacterBase.h"
#include "Core/VCNPCCharacterBase.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Movement/VCMovementComponent.h"
#include "Utilities/CGFCombatStatics.h"
#include "Tags/CGFGameplayTags.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Interfaces/CGFSeatOccupantInterface.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeLock.h"
#include "Net/UnrealNetwork.h"
#include "VCSeatTestSupport.h"
#include <limits>

#if WITH_EDITOR
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#endif

#if WITH_INTERACTION_PLUGIN
#include "Components/InteractableComponent.h"
#include "Components/InteractionComponent.h"
#include "Types/CGFInteractionTypes.h"
#endif

#if WITH_EQUIPMENT_PLUGIN && WITH_INVENTORY_PLUGIN
#include "Components/EquipmentManagerComponent.h"
#include "Data/Fragments/ItemFragment_Equipment.h"
#include "Data/Fragments/ItemFragment_Shield.h"
#include "Data/ItemDefinition.h"
#include "Subsystems/ItemDatabaseSubsystem.h"
#include "Testing/CGFTestGameInstance.h"
#include "Types/CGFEquipmentTypes.h"
#include "EngineUtils.h"
#include "UObject/StrongObjectPtr.h"
#endif

// ---------------------------------------------------------------------------
// Harness: a standalone Game world (authority) with begun play, torn down per test.
// ---------------------------------------------------------------------------
namespace VCStrikeTestHelpers
{
	/** A game world that has begun play (VCTesting::FPlayWorld), destroyed as it is. */
	struct FWorldHarness : VCTesting::FPlayWorld
	{
		FWorldHarness() : VCTesting::FPlayWorld(TEXT("VCStrikeTestWorld"), /*bDestroyActorsFirst=*/false) {}
	};

	/** A strike with something in every part: a hurt, a push and a knock-down. */
	FCGFStrike FullStrike()
	{
		FCGFStrike Strike;
		Strike.Damage.BaseDamage = 40.f;
		Strike.PushVelocity = FVector(800.f, 0.f, 300.f);
		Strike.bKnockDown = true;
		Strike.DownSeconds = 2.5f;
		return Strike;
	}

	/** Test that a strike's result is the given damage result with nothing pushed and nothing put down. */
	void TestRefused(FAutomationTestBase& Test, const TCHAR* What, const FCGFStrikeResult& Result, ECGFDamageResult Expected)
	{
		Test.TestEqual(FString::Printf(TEXT("%s: damage result"), What),
			StaticEnum<ECGFDamageResult>()->GetNameStringByValue(static_cast<int64>(Result.Damage)),
			StaticEnum<ECGFDamageResult>()->GetNameStringByValue(static_cast<int64>(Expected)));
		Test.TestFalse(FString::Printf(TEXT("%s: not pushed"), What), Result.bPushed);
		Test.TestFalse(FString::Printf(TEXT("%s: not knocked down"), What), Result.bKnockedDown);
	}

	/** The name of a damage result, for messages and comparisons. */
	FString ResultName(ECGFDamageResult Result)
	{
		return StaticEnum<ECGFDamageResult>()->GetNameStringByValue(static_cast<int64>(Result));
	}

	/** Spawn an NPC combatant of the given class with the given stats, AI off; BeginPlay has run on return. */
	template <typename TNPC = AVCNPCCharacterBase>
	TNPC* SpawnCombatant(UWorld* World, FGameplayTag Faction, float MaxHealth, float AttackPower, float Defense,
		const FVector& Location = FVector::ZeroVector)
	{
		const FTransform Transform(Location);
		TNPC* NPC = World->SpawnActorDeferred<TNPC>(TNPC::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!NPC)
		{
			return nullptr;
		}
		NPC->StartingMaxHealth = MaxHealth;
		NPC->StartingAttackPower = AttackPower;
		NPC->StartingDefense = Defense;
		NPC->DestroyAfterDeathDelay = 0.f;
		NPC->bAIEnabled = false;
		NPC->CombatComponent->FactionTag = Faction;
		NPC->FinishSpawning(Transform);
		return NPC;
	}

	/** A strike by Instigator with the given base damage and push, attack power left out as a vehicle's is; no knock-down. */
	FCGFStrike MakeStrike(AActor* Instigator, float BaseDamage, const FVector& Push, bool bIgnoreFaction = false)
	{
		FCGFStrike Strike;
		Strike.Damage = UVCCombatStatics::MakeDamageContext(Instigator, Instigator, BaseDamage, FGameplayTag(), bIgnoreFaction);
		Strike.Damage.ContextTags.AddTag(CGFGameplayTags::Damage_Trait_NoAttackPower);
		Strike.PushVelocity = Push;
		return Strike;
	}

	/** One movement tick of a character with no controller (a pending launch is taken in it). */
	void TickMovement(ACharacter* Character, float DeltaSeconds = 1.f / 60.f)
	{
		UCharacterMovementComponent* Move = Character->GetCharacterMovement();
		Move->bRunPhysicsWithNoController = true;
		Move->TickComponent(DeltaSeconds, LEVELTICK_All, nullptr);
	}

	/** Test that a character has no velocity and no launch waiting. */
	void TestNotMoved(FAutomationTestBase& Test, const TCHAR* What, const ACharacter* Character)
	{
		const UCharacterMovementComponent* Move = Character->GetCharacterMovement();
		Test.TestTrue(FString::Printf(TEXT("%s: velocity unchanged (%s)"), What, *Move->Velocity.ToCompactString()), Move->Velocity.IsNearlyZero());
		Test.TestTrue(FString::Printf(TEXT("%s: no launch pending (%s)"), What, *Move->PendingLaunchVelocity.ToCompactString()),
			Move->PendingLaunchVelocity.IsNearlyZero());
	}

	/** The push the strike tests use, cm/s. */
	const FVector StrikePush(600.0, 600.0, 300.0);
}

/** Test access to the knock-down as a client receives it (vehicle P5c). */
struct FVCStrikeTestAccess
{
	/** The knock-down arrives on a client that had Previous: the value is set and its notification runs. */
	static void Receive(UVCCombatComponent& Combat, bool bDown, EVCHitDirection Side, const FVCKnockDown& Previous = FVCKnockDown())
	{
		FVCKnockDown Arrived;
		Arrived.bDown = bDown;
		Arrived.Side = Side;
		Combat.KnockDown = Arrived;
		Combat.OnRep_KnockDown(Previous);
	}

	/**
	 * One move as the server runs a client's, with the acceleration the client's move carries: the movement component's
	 * own path (MoveAutonomous), not the pawn's input.
	 */
	static void ClientMove(UVCMovementComponent& Movement, float DeltaSeconds, const FVector& Acceleration)
	{
		Movement.MoveAutonomous(Movement.GetWorld() ? Movement.GetWorld()->GetTimeSeconds() : 0.f, DeltaSeconds, 0, Acceleration);
	}
};

// ---------------------------------------------------------------------------
// The knock-down (vehicle P5c): what the down state's tests share.
// ---------------------------------------------------------------------------
namespace VCStrikeDownHelpers
{
	using namespace VCStrikeTestHelpers;

	constexpr float Dt = 1.f / 60.f;

	/** The get-up's length in the tests' set, seconds. */
	constexpr float GetUpLength = 1.25f;

	/** A transient montage of a length; with bBody on the skeletal cube's skeleton, holding its last pose (the recipe's falls). */
	UAnimMontage* MakeDownMontage(float Length, bool bBody)
	{
		UAnimMontage* Montage = NewObject<UAnimMontage>(GetTransientPackage());
		Montage->SetCompositeLength(Length);
		// One section over the whole, as every authored montage has: with none, a montage stops on its first advance.
		// By hand: AddAnimCompositeSection is editor-only, and the Game target compiles this file too
		FCompositeSection Section;
		Section.SectionName = TEXT("Default");
		Section.Link(Montage, 0.f);
		Montage->CompositeSections.Add(Section);
		if (bBody)
		{
			USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
			Montage->SetSkeleton(Cube ? Cube->GetSkeleton() : nullptr);
			Montage->bEnableAutoBlendOut = false;
		}
		return Montage;
	}

	/** An Unarmed set with a fall for each side, a front get-up and one attack. */
	UVCActionAnimSet* MakeDownSet(bool bBody = false)
	{
		UVCActionAnimSet* Set = NewObject<UVCActionAnimSet>(GetTransientPackage());
		Set->ActionSet = VCGameplayTags::Equipment_AnimSet_Unarmed;
		Set->KnockDown.Front = MakeDownMontage(2.f, bBody);
		Set->KnockDown.Back = MakeDownMontage(2.f, bBody);
		Set->KnockDown.Left = MakeDownMontage(2.f, bBody);
		Set->KnockDown.Right = MakeDownMontage(2.f, bBody);
		UAnimMontage* GetUp = MakeDownMontage(GetUpLength, bBody);
		GetUp->bEnableAutoBlendOut = true;
		Set->GetUp.Front = GetUp;
		Set->AttackCombo = { MakeDownMontage(1.5f, bBody) };
		return Set;
	}

	/** An Unarmed set with neither a fall nor a get-up, as an animal's. */
	UVCActionAnimSet* MakeBareSet()
	{
		UVCActionAnimSet* Set = NewObject<UVCActionAnimSet>(GetTransientPackage());
		Set->ActionSet = VCGameplayTags::Equipment_AnimSet_Unarmed;
		return Set;
	}

	/** Gives a character a body that plays montages headless: the engine's skeletal cube and a plain anim instance. */
	UAnimInstance* GiveBody(ACharacter* Character)
	{
		USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
		USkeletalMeshComponent* Mesh = Character ? Character->GetMesh() : nullptr;
		if (!Cube || !Mesh)
		{
			return nullptr;
		}
		Mesh->SetSkeletalMeshAsset(Cube);
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Mesh->SetAnimInstanceClass(UAnimInstance::StaticClass());
		return Mesh->GetAnimInstance();
	}

	/** An NPC of the monsters that can go down (the down set unless another is given), 100 health, no attack power. */
	AVCNPCCharacterBase* SpawnDowner(UWorld* World, const FVector& Location, UVCActionAnimSet* Set = nullptr)
	{
		AVCNPCCharacterBase* NPC = SpawnCombatant(World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, Location);
		if (NPC)
		{
			NPC->ActionMontages->ActionAnimSets.Add(Set ? Set : MakeDownSet());
		}
		return NPC;
	}

	/** The one who strikes: of the players' faction, far from everything. */
	AVCNPCCharacterBase* SpawnAttacker(UWorld* World)
	{
		return SpawnCombatant(World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-50000.0, 0.0, 0.0));
	}

	/** A strike that asks to knock down for the given seconds. */
	FCGFStrike DownStrike(AActor* Instigator, float BaseDamage, const FVector& Push, float Seconds = 2.5f)
	{
		FCGFStrike Strike = MakeStrike(Instigator, BaseDamage, Push);
		Strike.bKnockDown = true;
		Strike.DownSeconds = Seconds;
		return Strike;
	}

	/** A slab 200 m square whose top is at Z 0, around the origin. */
	AStaticMeshActor* SpawnFloor(UWorld* World)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		AStaticMeshActor* Floor = Cube ? World->SpawnActor<AStaticMeshActor>(FVector(0.0, 0.0, -50.0), FRotator::ZeroRotator) : nullptr;
		if (!Floor)
		{
			return nullptr;
		}
		UStaticMeshComponent* Mesh = Floor->GetStaticMeshComponent();
		Mesh->SetMobility(EComponentMobility::Movable); // a static mesh can only be set at runtime on a movable component
		Mesh->SetStaticMesh(Cube);
		Floor->SetActorScale3D(FVector(200.0, 200.0, 1.0));
		Mesh->SetCollisionProfileName(TEXT("BlockAll"));
		return Floor;
	}

	/** World frames as their own engine frames (the timer manager ticks once a frame). */
	void Step(UWorld* World, int32 Frames, float DeltaSeconds = Dt)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			++GFrameCounter;
			World->Tick(LEVELTICK_All, DeltaSeconds);
		}
	}

	/** Whether an actor's ability system carries State.KnockedDown. */
	bool HasDownTag(const AActor* Actor)
	{
		const UAbilitySystemComponent* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Actor, false);
		return ASC && ASC->HasMatchingGameplayTag(CGFGameplayTags::State_KnockedDown);
	}

	/** The name of a side, for messages and comparisons. */
	FString SideName(EVCHitDirection Side)
	{
		return StaticEnum<EVCHitDirection>()->GetNameStringByValue(static_cast<int64>(Side));
	}

	int32 ModeOf(const ACharacter* Character)
	{
		return static_cast<int32>(Character->GetCharacterMovement()->MovementMode.GetValue());
	}

	/** Every line logged at Warning or worse while it lives, from any category. */
	struct FWarningCapture : public FOutputDevice
	{
		FCriticalSection Lock;
		TArray<FString> Lines;

		FWarningCapture() { GLog->AddOutputDevice(this); }
		virtual ~FWarningCapture() override { GLog->RemoveOutputDevice(this); }

		virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
			if (Level != ELogVerbosity::NoLogging && Level <= ELogVerbosity::Warning)
			{
				FScopeLock Guard(&Lock);
				Lines.Add(FString::Printf(TEXT("%s: %s"), *Category.ToString(), Text));
			}
		}
		virtual bool CanBeUsedOnAnyThread() const override { return true; }
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

		/** @return The lines so far, joined, after the log's buffer is flushed */
		FString Joined()
		{
			GLog->Flush();
			FScopeLock Guard(&Lock);
			return FString::Join(Lines, TEXT(" | "));
		}
	};
}

#define VC_STRIKE_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_NoTarget, "VoxelCharacter.Strike.NoTarget", VC_STRIKE_FLAGS)
bool FVCStrike_NoTarget::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers; // in the body, not at file scope: a unity blob shares it with the next file
	FWorldHarness H;
	if (!TestNotNull(TEXT("World"), H.World))
	{
		return false;
	}

	TestRefused(*this, TEXT("Null target"), UCGFCombatStatics::StrikeActor(nullptr, FullStrike()), ECGFDamageResult::Rejected_NoTarget);

	AActor* Plain = H.World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("Plain actor"), Plain))
	{
		return false;
	}
	TestRefused(*this, TEXT("Plain actor"), UCGFCombatStatics::StrikeActor(Plain, FullStrike()), ECGFDamageResult::Rejected_NoTarget);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_DefaultRefuses, "VoxelCharacter.Strike.DefaultRefuses", VC_STRIKE_FLAGS)
bool FVCStrike_DefaultRefuses::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	if (!TestNotNull(TEXT("World"), H.World))
	{
		return false;
	}

	// The actor itself is the damageable and keeps the interface's default.
	AVCStrikeTestDamageableActor* Damageable = H.World->SpawnActor<AVCStrikeTestDamageableActor>(
		AVCStrikeTestDamageableActor::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("Damageable actor"), Damageable))
	{
		return false;
	}
	TestRefused(*this, TEXT("Damageable actor"), UCGFCombatStatics::StrikeActor(Damageable, FullStrike()), ECGFDamageResult::Rejected_ByTarget);

	// The damageable is one of the actor's components: the static finds it as FindDamageable does.
	AActor* Owner = H.World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("Owner"), Owner))
	{
		return false;
	}
	UVCStrikeTestDamageableComponent* Component = NewObject<UVCStrikeTestDamageableComponent>(Owner);
	Component->RegisterComponent();
	TestTrue(TEXT("FindDamageable finds the component"), UCGFCombatStatics::FindDamageable(Owner).GetObject() == Component);
	TestRefused(*this, TEXT("Damageable component"), UCGFCombatStatics::StrikeActor(Owner, FullStrike()), ECGFDamageResult::Rejected_ByTarget);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_TagsExist, "VoxelCharacter.Strike.TagsExist", VC_STRIKE_FLAGS)
bool FVCStrike_TagsExist::RunTest(const FString& Parameters)
{
	struct FNamedTag
	{
		const TCHAR* Name;
		FGameplayTag Native;
	};
	const FNamedTag Tags[] = {
		{ TEXT("State.KnockedDown"), CGFGameplayTags::State_KnockedDown },
		{ TEXT("Event.Combat.KnockedDown"), CGFGameplayTags::Event_Combat_KnockedDown },
		{ TEXT("Damage.Source.Vehicle"), CGFGameplayTags::Damage_Source_Vehicle },
		{ TEXT("Damage.Trait.NoAttackPower"), CGFGameplayTags::Damage_Trait_NoAttackPower },
	};
	for (const FNamedTag& Entry : Tags)
	{
		const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(Entry.Name), /*ErrorIfNotFound=*/false);
		TestTrue(FString::Printf(TEXT("%s is a registered tag"), Entry.Name), Tag.IsValid());
		TestTrue(FString::Printf(TEXT("%s is the native tag"), Entry.Name), Tag == Entry.Native);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Refusals, "VoxelCharacter.Strike.Refusals", VC_STRIKE_FLAGS)
bool FVCStrike_Refusals::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Remote = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0, 0, 0));
	AVCNPCCharacterBase* Dead = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(1000, 0, 0));
	AVCNPCCharacterBase* Invulnerable = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(2000, 0, 0));
	AVCStrikeTestImmuneNPC* Immune = SpawnCombatant<AVCStrikeTestImmuneNPC>(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(3000, 0, 0));
	if (!Attacker || !Remote || !Dead || !Invulnerable || !Immune) { AddError(TEXT("Spawn failed")); return false; }
	TestTrue(TEXT("The immune NPC has the immune component"), Immune->CombatComponent->IsA<UVCStrikeTestImmuneCombatComponent>());

	struct FCase
	{
		const TCHAR* Name;
		AVCNPCCharacterBase* Target;
		ECGFDamageResult Expected;
	};
	Dead->CombatComponent->Kill(FCGFDamageContext());
	Invulnerable->GetAbilitySystemComponent()->AddLooseGameplayTag(CGFGameplayTags::State_Invulnerable);
	const FCase Cases[] = {
		{ TEXT("No authority"), Remote, ECGFDamageResult::Rejected_NotAuthority },
		{ TEXT("Dead"), Dead, ECGFDamageResult::Rejected_Dead },
		{ TEXT("Invulnerable by the tag"), Invulnerable, ECGFDamageResult::Rejected_Invulnerable },
		{ TEXT("Immune by the interface"), Immune, ECGFDamageResult::Rejected_ByTarget },
	};
	for (const FCase& Case : Cases)
	{
		const float HealthBefore = Case.Target->CombatComponent->GetHealth();
		if (Case.Target == Remote)
		{
			Remote->SetRole(ROLE_SimulatedProxy);
		}
		const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Case.Target, MakeStrike(Attacker, 51.f, StrikePush));
		if (Case.Target == Remote)
		{
			Remote->SetRole(ROLE_Authority);
		}
		TestRefused(*this, Case.Name, Result, Case.Expected);
		TestEqual(FString::Printf(TEXT("%s: health unchanged"), Case.Name), Case.Target->CombatComponent->GetHealth(), HealthBefore);
		TestNotMoved(*this, Case.Name, Case.Target);
		TestTrue(FString::Printf(TEXT("%s: no death push"), Case.Name), Case.Target->CombatComponent->GetDeathPush().IsZero());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_HurtAndPush, "VoxelCharacter.Strike.HurtAndPush", VC_STRIKE_FLAGS)
bool FVCStrike_HurtAndPush::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	// The attacker's attack power (20) is left out by the strike's tag: the fall is 51 less the defence (3).
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 20.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 3.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 51.f, StrikePush));
	TestEqual(TEXT("Damage applied"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Applied));
	TestEqual(TEXT("100 - (51 - 3)"), Target->CombatComponent->GetHealth(), 52.f);
	TestTrue(TEXT("Pushed"), Result.bPushed);
	TestFalse(TEXT("Not knocked down: the strike asked for none"), Result.bKnockedDown);
	TestFalse(TEXT("Alive"), Target->IsDead());

	TestTrue(TEXT("The launch is the push, both parts overridden"), Target->GetCharacterMovement()->PendingLaunchVelocity.Equals(StrikePush, 1.0e-3));

	// The movement tick takes the launch, then falls for 1/60 s under gravity alone: a strike's flight is not braked by
	// the movement's air braking (the NPC's BrakingFriction 1 times BrakingFrictionFactor 3 took 5% of the level speed a tick).
	const UCharacterMovementComponent* Move = Target->GetCharacterMovement();
	TickMovement(Target);
	const FVector Velocity = Move->Velocity;
	TestEqual(TEXT("After the tick: X is the push's, unbraked"), Velocity.X, StrikePush.X, 1.0);
	TestEqual(TEXT("After the tick: Y is the push's, unbraked"), Velocity.Y, StrikePush.Y, 1.0);
	TestEqual(TEXT("After the tick: Z is the push's, less a tick of gravity"), Velocity.Z, StrikePush.Z + Move->GetGravityZ() / 60.0, 2.0);
	TestEqual(TEXT("Falling after the launch"), static_cast<int32>(Move->MovementMode.GetValue()), static_cast<int32>(MOVE_Falling));
	TestTrue(TEXT("A living target keeps no death push"), Target->CombatComponent->GetDeathPush().IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_FriendlyStillPushed, "VoxelCharacter.Strike.FriendlyStillPushed", VC_STRIKE_FLAGS)
bool FVCStrike_FriendlyStillPushed::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 51.f, StrikePush, /*bIgnoreFaction=*/false));
	TestEqual(TEXT("Refused as friendly"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Rejected_Friendly));
	TestEqual(TEXT("Health unchanged"), Target->CombatComponent->GetHealth(), 100.f);
	TestTrue(TEXT("Still pushed"), Result.bPushed);
	TestTrue(TEXT("The launch is the push"), Target->GetCharacterMovement()->PendingLaunchVelocity.Equals(StrikePush, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_NoDamageOnlyPushes, "VoxelCharacter.Strike.NoDamageOnlyPushes", VC_STRIKE_FLAGS)
bool FVCStrike_NoDamageOnlyPushes::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	int32 DamagedEvents = 0;
	Target->GetAbilitySystemComponent()->GenericGameplayEventCallbacks.FindOrAdd(CGFGameplayTags::Event_Combat_Damaged)
		.AddLambda([&DamagedEvents](const FGameplayEventData*) { ++DamagedEvents; });
	const TStrongObjectPtr<UVCStrikeTestDamageListener> Listener(NewObject<UVCStrikeTestDamageListener>()); // held for the test (G547)
	Target->CombatComponent->OnDamaged.AddDynamic(Listener.Get(), &UVCStrikeTestDamageListener::HandleDamaged);

	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 0.f, StrikePush));
	TestEqual(TEXT("Applied"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Applied));
	TestTrue(TEXT("Pushed"), Result.bPushed);
	TestEqual(TEXT("Health unchanged"), Target->CombatComponent->GetHealth(), 100.f);
	TestEqual(TEXT("No Event.Combat.Damaged"), DamagedEvents, 0);
	TestEqual(TEXT("OnDamaged not broadcast"), Listener->DamagedCount, 0);

	// The control: a strike with damage in it raises both, once.
	UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 10.f, StrikePush));
	TestEqual(TEXT("Control: one Event.Combat.Damaged"), DamagedEvents, 1);
	TestEqual(TEXT("Control: OnDamaged once"), Listener->DamagedCount, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Kills, "VoxelCharacter.Strike.Kills", VC_STRIKE_FLAGS)
bool FVCStrike_Kills::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }
	UVCCombatComponent* Combat = Target->CombatComponent;

	FCGFStrike Strike = MakeStrike(Attacker, 1000.f, StrikePush);
	Strike.bKnockDown = true;
	Strike.DownSeconds = 2.5f;
	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Target, Strike);
	TestEqual(TEXT("Applied"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Applied));
	TestTrue(TEXT("Dead"), Target->IsDead());
	TestFalse(TEXT("Not pushed: the body takes the push"), Result.bPushed);
	TestFalse(TEXT("Not knocked down"), Result.bKnockedDown);
	TestTrue(*FString::Printf(TEXT("The death push is the push (%s)"), *Combat->GetDeathPush().ToCompactString()),
		Combat->GetDeathPush().Equals(StrikePush, 0.1));

	TestTrue(TEXT("Revive"), Combat->Revive(1.f));
	TestTrue(TEXT("A revive clears the death push"), Combat->GetDeathPush().IsZero());

	UCGFCombatStatics::StrikeActor(Target, Strike);
	TestTrue(TEXT("Killed again"), Target->IsDead());
	TestFalse(TEXT("The second death has its push"), Combat->GetDeathPush().IsZero());
	Combat->InitializeWithAbilitySystem(Target->GetAbilitySystemComponent());
	TestTrue(TEXT("A new ability system clears the death push"), Combat->GetDeathPush().IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_PlainDeathNoPush, "VoxelCharacter.Strike.PlainDeathNoPush", VC_STRIKE_FLAGS)
bool FVCStrike_PlainDeathNoPush::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* Target = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f);
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	// A strike that does not kill leaves nothing behind for a later death.
	TestTrue(TEXT("A strike that does not kill pushes"), UCGFCombatStatics::StrikeActor(Target, MakeStrike(Attacker, 10.f, StrikePush)).bPushed);
	TestEqual(TEXT("A plain lethal hit"), ResultName(UVCCombatStatics::ApplyDamageToActor(Target,
		UVCCombatStatics::MakeDamageContext(Attacker, Attacker, 1000.f, FGameplayTag(), false))), ResultName(ECGFDamageResult::Applied));
	TestTrue(TEXT("Dead"), Target->IsDead());
	TestTrue(TEXT("A plain death has no push"), Target->CombatComponent->GetDeathPush().IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Edges, "VoxelCharacter.Strike.Edges", VC_STRIKE_FLAGS)
bool FVCStrike_Edges::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	FWorldHarness H;
	AVCNPCCharacterBase* Attacker = SpawnCombatant(H.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(-2000, 0, 0));
	AVCNPCCharacterBase* NotANumber = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0, 0, 0));
	AVCNPCCharacterBase* Enormous = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(1000, 0, 0));
	AVCNPCCharacterBase* Still = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(2000, 0, 0));
	AVCNPCCharacterBase* Inactive = SpawnCombatant(H.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(3000, 0, 0));
	if (!Attacker || !NotANumber || !Enormous || !Still || !Inactive) { AddError(TEXT("Spawn failed")); return false; }

	// A push with a component that is not a number is no push; the hurt still lands.
	FVector NaNPush = StrikePush;
	NaNPush.X = std::numeric_limits<double>::quiet_NaN();
	const FCGFStrikeResult NaNResult = UCGFCombatStatics::StrikeActor(NotANumber, MakeStrike(Attacker, 10.f, NaNPush));
	TestEqual(TEXT("Not a number: the hurt applies"), ResultName(NaNResult.Damage), ResultName(ECGFDamageResult::Applied));
	TestFalse(TEXT("Not a number: not pushed"), NaNResult.bPushed);
	TestNotMoved(*this, TEXT("Not a number"), NotANumber);
	TickMovement(NotANumber);
	TestFalse(TEXT("Not a number: the velocity stays a number"), NotANumber->GetCharacterMovement()->Velocity.ContainsNaN());

	// An enormous push is cut to the most a strike launches.
	const FCGFStrikeResult BigResult = UCGFCombatStatics::StrikeActor(Enormous, MakeStrike(Attacker, 10.f, FVector(1.0e9, 0.0, 1.0e9)));
	TestTrue(TEXT("Enormous: pushed"), BigResult.bPushed);
	const FVector Launch = Enormous->GetCharacterMovement()->PendingLaunchVelocity;
	TestTrue(*FString::Printf(TEXT("Enormous: the launch is at most 3000 cm/s (%.1f)"), Launch.Size()), Launch.Size() <= 3000.0 + 0.01);
	TestTrue(TEXT("Enormous: the launch keeps its direction"), Launch.GetSafeNormal().Equals(FVector(1.0, 0.0, 1.0).GetSafeNormal(), 1.0e-4));
	TickMovement(Enormous);
	const double SpeedAfter = Enormous->GetCharacterMovement()->Velocity.Size();
	TestTrue(*FString::Printf(TEXT("Enormous: the speed after is at most 3000 cm/s (%.1f)"), SpeedAfter), SpeedAfter <= 3000.0 && SpeedAfter > 2000.0);

	// A movement mode of none (seated, dead) is not pushed.
	Still->GetCharacterMovement()->DisableMovement();
	const FCGFStrikeResult StillResult = UCGFCombatStatics::StrikeActor(Still, MakeStrike(Attacker, 10.f, StrikePush));
	TestEqual(TEXT("Movement none: the hurt applies"), ResultName(StillResult.Damage), ResultName(ECGFDamageResult::Applied));
	TestFalse(TEXT("Movement none: not pushed"), StillResult.bPushed);
	TestNotMoved(*this, TEXT("Movement none"), Still);

	// A movement component that is not active drops the launch: the result says so (no push it did not take).
	Inactive->GetCharacterMovement()->Deactivate();
	const FCGFStrikeResult InactiveResult = UCGFCombatStatics::StrikeActor(Inactive, MakeStrike(Attacker, 10.f, StrikePush));
	TestEqual(TEXT("Movement inactive: the hurt applies"), ResultName(InactiveResult.Damage), ResultName(ECGFDamageResult::Applied));
	TestFalse(TEXT("Movement inactive: not pushed"), InactiveResult.bPushed);
	TestNotMoved(*this, TEXT("Movement inactive"), Inactive);
	return true;
}

#if WITH_EQUIPMENT_PLUGIN && WITH_INVENTORY_PLUGIN
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_GuardKeepsPush, "VoxelCharacter.Strike.GuardKeepsPush", VC_STRIKE_FLAGS)
bool FVCStrike_GuardKeepsPush::RunTest(const FString& Parameters)
{
	using namespace VCStrikeTestHelpers;
	// A game instance for the item database (the shield's definition), its world begun play.
	CGFTesting::FTestGameInstance Game;
	UWorld* World = Game.World;
	World->InitializeActorsForPlay(FURL());
	if (AWorldSettings* Settings = World->GetWorldSettings())
	{
		Settings->NotifyBeginPlay();
	}
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return false;
	}
	UItemDefinition* ShieldDef = NewObject<UItemDefinition>(GetTransientPackage(), TEXT("StrikeTestShield"));
	ShieldDef->AddToRoot();
	ShieldDef->MaxStackSize = 1;
	ShieldDef->ItemTags = FGameplayTagContainer(CGFGameplayTags::Item_Category_Weapon);
	{
		UItemFragment_Equipment* Equip = NewObject<UItemFragment_Equipment>(ShieldDef);
		Equip->EquipmentSlotTag = CGFGameplayTags::Equipment_Slot_OffHand;
		UItemFragment_Shield* Shield = NewObject<UItemFragment_Shield>(ShieldDef);
		Shield->BlockDamageReduction = 0.8f;
		Shield->BlockHalfAngle = 60.f;
		ShieldDef->Fragments = { Equip, Shield };
	}
	Database->RegisterDefinition(ShieldDef->GetPrimaryAssetId(), ShieldDef);

	bool bOk = true;
	{
		// The source stands 2 m before the guard, which faces +X.
		AVCNPCCharacterBase* Attacker = SpawnCombatant(World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(200, 0, 1000));
		AVCNPCCharacterBase* Guard = SpawnCombatant(World, CGFGameplayTags::Faction_Monster, 1000.f, 0.f, 0.f, FVector(0, 0, 1000));
		if (!Attacker || !Guard)
		{
			AddError(TEXT("Spawn failed"));
			bOk = false;
		}
		else
		{
			UEquipmentManagerComponent* Equipment = NewObject<UEquipmentManagerComponent>(Guard, TEXT("StrikeTestEquipment"));
			FEquipmentSlotDefinition OffHand;
			OffHand.SlotTag = CGFGameplayTags::Equipment_Slot_OffHand;
			Equipment->AvailableSlots.Add(OffHand);
			Equipment->RegisterComponent();
			TestTrue(TEXT("The shield equips into the off hand"), Equipment->TryEquipToSlot(Database->CreateItemInstance(ShieldDef->GetPrimaryAssetId()),
				CGFGameplayTags::Equipment_Slot_OffHand) == EEquipmentResult::Success);
			UVCCombatComponent* Combat = Guard->CombatComponent;
			UCharacterMovementComponent* Move = Guard->GetCharacterMovement();

			const auto StrikeFromFront = [&](FCGFStrikeResult& OutResult)
			{
				const float Before = Combat->GetHealth();
				Move->PendingLaunchVelocity = FVector::ZeroVector;
				OutResult = UCGFCombatStatics::StrikeActor(Guard, MakeStrike(Attacker, 50.f, StrikePush));
				return Before - Combat->GetHealth();
			};
			FCGFStrikeResult Unguarded;
			const float UnguardedHurt = StrikeFromFront(Unguarded);
			TestTrue(*FString::Printf(TEXT("Unguarded: hurt (%.2f)"), UnguardedHurt), UnguardedHurt > 0.f);
			TestTrue(TEXT("Unguarded: pushed whole"), Unguarded.bPushed && Move->PendingLaunchVelocity.Equals(StrikePush, 1.0));

			// The guard raised: the block's tag on the body with the shield in the off hand.
			Guard->GetAbilitySystemComponent()->AddLooseGameplayTag(CGFGameplayTags::State_Blocking);
			FCGFStrikeResult Guarded;
			const float GuardedHurt = StrikeFromFront(Guarded);
			TestTrue(*FString::Printf(TEXT("Guarded: less hurt (%.2f against %.2f)"), GuardedHurt, UnguardedHurt), GuardedHurt < UnguardedHurt);
			TestEqual(TEXT("Guarded: applied"), ResultName(Guarded.Damage), ResultName(ECGFDamageResult::Applied));
			TestTrue(*FString::Printf(TEXT("Guarded: the push is whole (%s)"), *Move->PendingLaunchVelocity.ToCompactString()),
				Guarded.bPushed && Move->PendingLaunchVelocity.Equals(StrikePush, 1.0));

			// A strike that knocks down, into the raised guard: less hurt, pushed whole, and down all the same (vehicle P5c).
			Guard->ActionMontages->ActionAnimSets.Add(VCStrikeDownHelpers::MakeDownSet());
			FCGFStrike Down = MakeStrike(Attacker, 50.f, StrikePush);
			Down.bKnockDown = true;
			Down.DownSeconds = 2.5f;
			Move->PendingLaunchVelocity = FVector::ZeroVector;
			const FCGFStrikeResult GuardedDown = UCGFCombatStatics::StrikeActor(Guard, Down);
			TestTrue(TEXT("Guarded knock-down: pushed whole"), GuardedDown.bPushed && Move->PendingLaunchVelocity.Equals(StrikePush, 1.0));
			TestTrue(TEXT("Guarded knock-down: down"), GuardedDown.bKnockedDown && Combat->IsKnockedDown());
		}
	}

	// EndPlay while the world still exists.
	TArray<AActor*> Actors;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		Actors.Add(*It);
	}
	for (AActor* Actor : Actors)
	{
		World->DestroyActor(Actor);
	}
	ShieldDef->RemoveFromRoot();
	return bOk;
}
#endif // WITH_EQUIPMENT_PLUGIN && WITH_INVENTORY_PLUGIN

// ---------------------------------------------------------------------------
// Down, and up again (vehicle P5c, the design's section 6.5).
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Down, "VoxelCharacter.Strike.Down", VC_STRIKE_FLAGS)
bool FVCStrike_Down::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeDownWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCNPCCharacterBase* Behind = SpawnDowner(W.World, FVector(0.0, 0.0, 1000.0));
	AVCNPCCharacterBase* FromLeft = SpawnDowner(W.World, FVector(1000.0, 0.0, 1000.0));
	if (!Attacker || !Behind || !FromLeft) { AddError(TEXT("Spawn failed")); return false; }

	int32 Events = 0;
	Behind->GetAbilitySystemComponent()->GenericGameplayEventCallbacks.FindOrAdd(CGFGameplayTags::Event_Combat_KnockedDown)
		.AddLambda([&Events](const FGameplayEventData*) { ++Events; });

	// Both face +X. A push along the facing came from behind.
	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Behind, DownStrike(Attacker, 40.f, FVector(800.0, 0.0, 300.0)));
	TestEqual(TEXT("Hurt: applied"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Applied));
	TestEqual(TEXT("Hurt: 100 - 40"), Behind->CombatComponent->GetHealth(), 60.f);
	TestTrue(TEXT("Pushed"), Result.bPushed);
	TestTrue(TEXT("The result says knocked down"), Result.bKnockedDown);
	TestTrue(TEXT("IsKnockedDown"), Behind->CombatComponent->IsKnockedDown());
	TestTrue(TEXT("State.KnockedDown on the ability system"), HasDownTag(Behind));
	TestEqual(TEXT("Event.Combat.KnockedDown sent once"), Events, 1);
	TestEqual(TEXT("A push from behind: the side is Back"), SideName(Behind->CombatComponent->GetKnockDownSide()), SideName(EVCHitDirection::Back));
	TestTrue(TEXT("The fall was sent"), Behind->ActionMontages->GetLastAction() == EVCAnimAction::KnockDown);

	// A push toward +Y came from the left (-Y of a facing along +X).
	const FCGFStrikeResult LeftResult = UCGFCombatStatics::StrikeActor(FromLeft, DownStrike(Attacker, 40.f, FVector(0.0, 800.0, 300.0)));
	TestTrue(TEXT("From the left: down"), LeftResult.bKnockedDown && FromLeft->CombatComponent->IsKnockedDown());
	TestEqual(TEXT("From the left: the side is Left"), SideName(FromLeft->CombatComponent->GetKnockDownSide()), SideName(EVCHitDirection::Left));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_DownWithoutHurt, "VoxelCharacter.Strike.DownWithoutHurt", VC_STRIKE_FLAGS)
bool FVCStrike_DownWithoutHurt::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeDownNoHurtWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCNPCCharacterBase* Friend = SpawnCombatant(W.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(0.0, 0.0, 1000.0));
	AVCNPCCharacterBase* Unhurt = SpawnDowner(W.World, FVector(1000.0, 0.0, 1000.0));
	AVCNPCCharacterBase* Guarding = SpawnDowner(W.World, FVector(2000.0, 0.0, 1000.0));
	if (!Attacker || !Friend || !Unhurt || !Guarding) { AddError(TEXT("Spawn failed")); return false; }
	Friend->ActionMontages->ActionAnimSets.Add(MakeDownSet());
	Guarding->GetAbilitySystemComponent()->AddLooseGameplayTag(CGFGameplayTags::State_Blocking);

	struct FCase
	{
		const TCHAR* Name;
		AVCNPCCharacterBase* Target;
		float Damage;
		ECGFDamageResult Expected;
	};
	const FCase Cases[] = {
		{ TEXT("A friend, factions not ignored"), Friend, 40.f, ECGFDamageResult::Rejected_Friendly },
		{ TEXT("No damage in it"), Unhurt, 0.f, ECGFDamageResult::Applied },
		{ TEXT("Into a raised guard"), Guarding, 40.f, ECGFDamageResult::Applied },
	};
	const FVector Push(500.0, 200.0, 250.0);
	for (const FCase& Case : Cases)
	{
		const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Case.Target, DownStrike(Attacker, Case.Damage, Push));
		TestEqual(FString::Printf(TEXT("%s: the damage's result"), Case.Name), ResultName(Result.Damage), ResultName(Case.Expected));
		TestTrue(FString::Printf(TEXT("%s: pushed whole (%s)"), Case.Name, *Case.Target->GetCharacterMovement()->PendingLaunchVelocity.ToCompactString()),
			Result.bPushed && Case.Target->GetCharacterMovement()->PendingLaunchVelocity.Equals(Push, 1.0));
		TestTrue(FString::Printf(TEXT("%s: down"), Case.Name), Result.bKnockedDown && Case.Target->CombatComponent->IsKnockedDown());
	}
	TestEqual(TEXT("The friend is not hurt"), Friend->CombatComponent->GetHealth(), 100.f);
	TestEqual(TEXT("No damage: not hurt"), Unhurt->CombatComponent->GetHealth(), 100.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_CannotGoDown, "VoxelCharacter.Strike.CannotGoDown", VC_STRIKE_FLAGS)
bool FVCStrike_CannotGoDown::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeCannotDownWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCNPCCharacterBase* Animal = SpawnDowner(W.World, FVector(0.0, 0.0, 1000.0), MakeBareSet());
	AVCNPCCharacterBase* Swimmer = SpawnDowner(W.World, FVector(1000.0, 0.0, 1000.0));
	AVCNPCCharacterBase* NotAsked = SpawnDowner(W.World, FVector(2000.0, 0.0, 1000.0));
	AVCCharacterBase* Seated = VCSeatTests::SpawnPlayer(W.World, FVector(3000.0, 0.0, 1000.0));
	UVCTestSeat* Seat = VCSeatTests::SpawnSeat(W.World, FVector(3500.0, 0.0, 1000.0));
	if (!Attacker || !Animal || !Swimmer || !NotAsked || !Seated || !Seat) { AddError(TEXT("Spawn failed")); return false; }
	Swimmer->GetCharacterMovement()->SetMovementMode(MOVE_Swimming);
	Seated->ActionMontages->ActionAnimSets = { MakeDownSet() };
	TestTrue(TEXT("The player takes the seat"), ICGFSeatOccupantInterface::Execute_EnterSeat(Seated, Seat));

	const FVector Push(500.0, 0.0, 250.0);
	struct FCase
	{
		const TCHAR* Name;
		AVCNPCCharacterBase* Target;
		bool bAskDown;
	};
	const FCase Cases[] = {
		{ TEXT("A set with no fall (an animal's)"), Animal, true },
		{ TEXT("Swimming"), Swimmer, true },
		{ TEXT("The strike asks for no knock-down"), NotAsked, false },
	};
	for (const FCase& Case : Cases)
	{
		const FCGFStrike Strike = Case.bAskDown ? DownStrike(Attacker, 40.f, Push) : MakeStrike(Attacker, 40.f, Push);
		const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Case.Target, Strike);
		TestEqual(FString::Printf(TEXT("%s: hurt"), Case.Name), Case.Target->CombatComponent->GetHealth(), 60.f);
		TestTrue(FString::Printf(TEXT("%s: pushed"), Case.Name), Result.bPushed);
		TestFalse(FString::Printf(TEXT("%s: the result says not down"), Case.Name), Result.bKnockedDown);
		TestFalse(FString::Printf(TEXT("%s: not down"), Case.Name), Case.Target->CombatComponent->IsKnockedDown() || HasDownTag(Case.Target));
	}

	// Seated (the attacker is of the player's faction, so the strike is friendly and does not hurt): not pushed (its
	// movement is off) and not down.
	const FCGFStrikeResult SeatedResult = UCGFCombatStatics::StrikeActor(Seated, DownStrike(Attacker, 10.f, Push));
	TestFalse(TEXT("Seated: not pushed"), SeatedResult.bPushed);
	TestFalse(TEXT("Seated: the result says not down"), SeatedResult.bKnockedDown);
	TestFalse(TEXT("Seated: not down"), Seated->CombatComponent->IsKnockedDown() || HasDownTag(Seated));
	ICGFSeatOccupantInterface::Execute_LeaveSeat(Seated, Seat->StandAt);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_SecondStrikeRefused, "VoxelCharacter.Strike.SecondStrikeRefused", VC_STRIKE_FLAGS)
bool FVCStrike_SecondStrikeRefused::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeSecondWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCNPCCharacterBase* Target = SpawnDowner(W.World, FVector(0.0, 0.0, 1000.0));
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	TestTrue(TEXT("The first strike puts it down"), UCGFCombatStatics::StrikeActor(Target, DownStrike(Attacker, 20.f, FVector(800.0, 0.0, 300.0))).bKnockedDown);
	TickMovement(Target); // the launch taken
	const UCharacterMovementComponent* Move = Target->GetCharacterMovement();
	const float Health = Target->CombatComponent->GetHealth();
	const FVector Velocity = Move->Velocity;

	const FCGFStrikeResult Second = UCGFCombatStatics::StrikeActor(Target, DownStrike(Attacker, 30.f, FVector(0.0, -900.0, 500.0)));
	TestRefused(*this, TEXT("The second strike"), Second, ECGFDamageResult::Rejected_Down);
	TestEqual(TEXT("Health unchanged"), Target->CombatComponent->GetHealth(), Health);
	TestTrue(*FString::Printf(TEXT("Velocity unchanged (%s against %s)"), *Move->Velocity.ToCompactString(), *Velocity.ToCompactString()),
		Move->Velocity.Equals(Velocity, 1.0e-3));
	TestTrue(TEXT("No launch pending"), Move->PendingLaunchVelocity.IsNearlyZero());
	TestTrue(TEXT("Still down"), Target->CombatComponent->IsKnockedDown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_PlainDamageLands, "VoxelCharacter.Strike.PlainDamageLands", VC_STRIKE_FLAGS)
bool FVCStrike_PlainDamageLands::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikePlainDamageWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCNPCCharacterBase* Target = SpawnDowner(W.World, FVector(0.0, 0.0, 1000.0));
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }

	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(Target, DownStrike(Attacker, 0.f, FVector(800.0, 0.0, 300.0))).bKnockedDown);
	const int32 Played = Target->ActionMontages->GetActionsPlayed();
	TestEqual(TEXT("A plain hit while down lands"), ResultName(UVCCombatStatics::ApplyDamageToActor(Target,
		UVCCombatStatics::MakeDamageContext(Attacker, Attacker, 25.f, FGameplayTag(), false))), ResultName(ECGFDamageResult::Applied));
	TestEqual(TEXT("and hurts"), Target->CombatComponent->GetHealth(), 75.f);
	TestTrue(TEXT("Still down"), Target->CombatComponent->IsKnockedDown());
	TestEqual(TEXT("No hit reaction stands the body up"), Target->ActionMontages->GetActionsPlayed(), Played);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_BlocksAbilities, "VoxelCharacter.Strike.BlocksAbilities", VC_STRIKE_FLAGS)
bool FVCStrike_BlocksAbilities::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeAbilitiesWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCNPCCharacterBase* Target = SpawnDowner(W.World, FVector(0.0, 0.0, 1000.0));
	if (!Attacker || !Target) { AddError(TEXT("Spawn failed")); return false; }
	const UAbilitySystemComponent& ASC = *Target->GetAbilitySystemComponent();

	struct FAbility
	{
		const TCHAR* Name;
		const UGameplayAbility* Ability;
	};
	const FAbility Abilities[] = {
		{ TEXT("Melee"), GetDefault<UVCMeleeAttackAbility>() },
		{ TEXT("Ranged"), GetDefault<UVCRangedAttackAbility>() },
		{ TEXT("Dodge"), GetDefault<UVCDodgeAbility>() },
		{ TEXT("Block"), GetDefault<UVCBlockAbility>() },
	};
	for (const FAbility& Entry : Abilities)
	{
		TestTrue(FString::Printf(TEXT("%s: its tags allow it before"), Entry.Name), Entry.Ability->DoesAbilitySatisfyTagRequirements(ASC));
	}
	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(Target, DownStrike(Attacker, 0.f, FVector(800.0, 0.0, 300.0))).bKnockedDown);
	for (const FAbility& Entry : Abilities)
	{
		TestFalse(FString::Printf(TEXT("%s: blocked while down"), Entry.Name), Entry.Ability->DoesAbilitySatisfyTagRequirements(ASC));
	}
	Target->CombatComponent->EndKnockDown();
	TestFalse(TEXT("Up again"), Target->CombatComponent->IsKnockedDown());
	for (const FAbility& Entry : Abilities)
	{
		TestTrue(FString::Printf(TEXT("%s: allowed again after"), Entry.Name), Entry.Ability->DoesAbilitySatisfyTagRequirements(ASC));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_EndsWhatItDid, "VoxelCharacter.Strike.EndsWhatItDid", VC_STRIKE_FLAGS)
bool FVCStrike_EndsWhatItDid::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeEndsWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCCharacterBase* Player = VCSeatTests::SpawnPlayer(W.World, VCSeatTests::Start);
	if (!Attacker || !Player) { AddError(TEXT("Spawn failed")); return false; }
	UVCActionAnimSet* Set = MakeDownSet(/*bBody=*/true);
	Player->ActionMontages->ActionAnimSets = { Set };
	UAnimInstance* Anim = GiveBody(Player);
	if (!TestNotNull(TEXT("A body that plays montages"), Anim))
	{
		return false;
	}

	FVCSeatTestAccess::HoldAim(*Player);
	FVCSeatTestAccess::NockArrow(*Player);
	FVCSeatTestAccess::MarkReloading(*Player);
	FVCSeatTestAccess::MarkBlocking(*Player);
	Player->ActionMontages->PlayActionLocal(EVCAnimAction::Attack, 0);
	UAnimMontage* Attack = Set->AttackCombo[0];
	TestTrue(TEXT("Before: aiming, an arrow nocked, reloading, the guard up"),
		Player->IsAiming() && Player->IsArrowNocked() && Player->IsReloading() && Player->IsBlocking());
	TestTrue(TEXT("Before: the attack plays"), Anim->Montage_IsPlaying(Attack));
#if WITH_INTERACTION_PLUGIN
	UInteractionComponent* Interaction = Player->FindComponentByClass<UInteractionComponent>();
	UInteractableComponent* Point = nullptr;
	if (TestNotNull(TEXT("The player has an interaction component"), Interaction))
	{
		AActor* Owner = W.World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Owner, TEXT("Root"));
		Owner->SetRootComponent(Root);
		Root->RegisterComponent();
		Owner->SetActorLocation(VCSeatTests::Start + FVector(100.0, 0.0, 0.0));
		Point = NewObject<UInteractableComponent>(Owner, TEXT("Point"));
		Point->RegisterComponent();
		FInteractionOption Option;
		Option.InteractionType = CGFGameplayTags::Interaction_Type_Use;
		Option.bRequiresHold = true;
		Option.HoldDuration = 1.f;
		Point->InteractionOptions.Add(Option);
		Interaction->CurrentBestTarget = Point;
		FVCSeatTestAccess::Interact(*Player);
		TestEqual(TEXT("Before: an interaction is held"), static_cast<int32>(Interaction->ChanneledState), static_cast<int32>(EChanneledState::Channeling));
	}
#endif

	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(Player, DownStrike(Attacker, 0.f, FVector(800.0, 0.0, 300.0))).bKnockedDown);
	TestFalse(TEXT("Down: not aiming"), Player->IsAiming());
	TestFalse(TEXT("Down: no draw held"), FVCSeatTestAccess::HoldsDraw(*Player));
	TestFalse(TEXT("Down: no arrow nocked"), Player->IsArrowNocked());
	TestFalse(TEXT("Down: no reload"), Player->IsReloading());
	TestFalse(TEXT("Down: the guard is down"), Player->IsBlocking());
	const FAnimMontageInstance* AttackInstance = Anim->GetActiveInstanceForMontage(Attack);
	TestTrue(TEXT("Down: the attack's montage is ended"), !AttackInstance || AttackInstance->IsStopped());
#if WITH_INTERACTION_PLUGIN
	if (Interaction)
	{
		TestEqual(TEXT("Down: the interaction's hold is ended"), static_cast<int32>(Interaction->ChanneledState), static_cast<int32>(EChanneledState::Idle));
	}
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Input, "VoxelCharacter.Strike.Input", VC_STRIKE_FLAGS)
bool FVCStrike_Input::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeInputWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCCharacterBase* Player = VCSeatTests::SpawnPlayer(W.World, VCSeatTests::Start);
	APlayerController* Controller = Player ? Cast<APlayerController>(Player->GetController()) : nullptr;
	if (!Attacker || !TestNotNull(TEXT("The player and its controller"), Controller))
	{
		return false;
	}
	Player->ActionMontages->ActionAnimSets = { MakeDownSet() };

	const auto MoveTakes = [Player]()
	{
		FVCSeatTestAccess::Move(*Player, FVector2D(0.0, 1.0));
		return !Player->ConsumeMovementInputVector().IsNearlyZero();
	};
	const auto LookTakes = [Player, Controller]()
	{
		Controller->RotationInput = FRotator::ZeroRotator;
		FVCSeatTestAccess::Look(*Player, FVector2D(3.0, 2.0));
		const bool bTurned = !Controller->RotationInput.IsNearlyZero();
		Controller->RotationInput = FRotator::ZeroRotator;
		return bTurned;
	};
	TestTrue(TEXT("Before: the move key moves"), MoveTakes());
	TestTrue(TEXT("Before: the look turns"), LookTakes());

	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(Player, DownStrike(Attacker, 0.f, FVector(800.0, 0.0, 300.0))).bKnockedDown);
	TestTrue(TEXT("Down: the move input is ignored"), Player->IsMoveInputIgnored());
	TestFalse(TEXT("Down: the move key moves nothing"), MoveTakes());
	TestTrue(TEXT("Down: the look still turns"), LookTakes());
	FVCSeatTestAccess::Jump(*Player);
	TestFalse(TEXT("Down: the jump key does nothing"), static_cast<bool>(Player->bPressedJump));

	Player->CombatComponent->EndKnockDown();
	TestFalse(TEXT("After: the move input is not ignored"), Player->IsMoveInputIgnored());
	TestTrue(TEXT("After: the move key moves"), MoveTakes());
	TestTrue(TEXT("After: the look turns"), LookTakes());
	return true;
}

// G551: the pawn's input is ignored while it lies (IsMoveInputIgnored), but that is read where the input is, on the
// player's machine; the server simulated whatever acceleration a client's move carried. The movement takes none while
// its owner is down, on the server as on the client that learns it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_DownIgnoresMoves, "VoxelCharacter.Strike.DownIgnoresMoves", VC_STRIKE_FLAGS)
bool FVCStrike_DownIgnoresMoves::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeDownIgnoresMovesWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCCharacterBase* Player = VCSeatTests::SpawnPlayer(W.World, FVector(0.0, 0.0, 150.0));
	AVCCharacterBase* Learner = VCSeatTests::SpawnPlayer(W.World, FVector(0.0, 3000.0, 150.0));
	UVCMovementComponent* PlayerMove = Player ? Cast<UVCMovementComponent>(Player->GetCharacterMovement()) : nullptr;
	UVCMovementComponent* LearnerMove = Learner ? Cast<UVCMovementComponent>(Learner->GetCharacterMovement()) : nullptr;
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !TestNotNull(TEXT("The player's movement"), PlayerMove)
		|| !TestNotNull(TEXT("The second player's movement"), LearnerMove))
	{
		return false;
	}
	Player->ActionMontages->ActionAnimSets = { MakeDownSet() };
	Learner->ActionMontages->ActionAnimSets = { MakeDownSet() };
	Step(W.World, 30);
	TestEqual(TEXT("The player stands on the floor"), ModeOf(Player), static_cast<int32>(MOVE_Walking));
	TestEqual(TEXT("The second player too"), ModeOf(Learner), static_cast<int32>(MOVE_Walking));

	// Half a second of a client's moves at full acceleration along +X: the level speed the movement gains from them.
	const auto SpeedFromMoves = [](UVCMovementComponent* Move)
	{
		Move->StopMovementImmediately();
		const FVector Acceleration(Move->GetMaxAcceleration(), 0.0, 0.0);
		for (int32 Index = 0; Index < 30; ++Index)
		{
			FVCStrikeTestAccess::ClientMove(*Move, Dt, Acceleration);
		}
		return FVector(Move->Velocity.X, Move->Velocity.Y, 0.0).Size();
	};

	// Knocked down on the server, with no push: it lies where it stood, on the ground.
	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(Player, DownStrike(Attacker, 0.f, FVector::ZeroVector)).bKnockedDown);
	TestEqual(TEXT("Down on the ground"), ModeOf(Player), static_cast<int32>(MOVE_Walking));
	const double DownSpeed = SpeedFromMoves(PlayerMove);
	TestTrue(*FString::Printf(TEXT("Down: a client's moves with acceleration give no speed along the ground (%.1f cm/s)"), DownSpeed), DownSpeed < 1.0);

	Player->CombatComponent->EndKnockDown();
	const double UpSpeed = SpeedFromMoves(PlayerMove);
	TestTrue(*FString::Printf(TEXT("Up: the same moves move it (%.1f cm/s)"), UpSpeed), UpSpeed > 100.0);

	// A client's own copy learns the knock-down by replication: its moves (the prediction and their replays) take none too.
	FVCStrikeTestAccess::Receive(*Learner->CombatComponent, true, EVCHitDirection::Front);
	const double LearnedSpeed = SpeedFromMoves(LearnerMove);
	TestTrue(*FString::Printf(TEXT("Learned down: its moves give no speed (%.1f cm/s)"), LearnedSpeed), LearnedSpeed < 1.0);
	FVCKnockDown WasDown;
	WasDown.bDown = true;
	FVCStrikeTestAccess::Receive(*Learner->CombatComponent, false, EVCHitDirection::Front, WasDown);
	const double LearnedUpSpeed = SpeedFromMoves(LearnerMove);
	TestTrue(*FString::Printf(TEXT("Learned up: they move it (%.1f cm/s)"), LearnedUpSpeed), LearnedUpSpeed > 100.0);
	AddInfo(FString::Printf(TEXT("Level speed from half a second of moves: down %.1f, up %.1f; learned down %.1f, learned up %.1f cm/s"), DownSpeed, UpSpeed,
		LearnedSpeed, LearnedUpSpeed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_NPCHolds, "VoxelCharacter.Strike.NPCHolds", VC_STRIKE_FLAGS)
bool FVCStrike_NPCHolds::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	// The decision: a visible target in reach is an attack, unless the pawn lies; then the state it had is kept.
	FVCNPCAIDecisionInput In;
	In.bAIEnabled = true;
	In.bHasTarget = true;
	In.bTargetVisible = true;
	In.DistanceToTarget = 100.f;
	const EVCNPCAIState Standing = AVCNPCAIController::DecideState(In, EVCNPCAIState::Idle, 150.f, 5.f, 3000.f);
	TestTrue(TEXT("Standing: it engages"), Standing == EVCNPCAIState::Attack || Standing == EVCNPCAIState::Chase);
	In.bPawnKnockedDown = true;
	TestTrue(TEXT("Down: from Idle it stays Idle"), AVCNPCAIController::DecideState(In, EVCNPCAIState::Idle, 150.f, 5.f, 3000.f) == EVCNPCAIState::Idle);
	TestTrue(TEXT("Down: a chase is kept, not turned into an attack"),
		AVCNPCAIController::DecideState(In, EVCNPCAIState::Chase, 150.f, 5.f, 3000.f) == EVCNPCAIState::Chase);

	// The brain: it reads its pawn down, asks for no move and keeps its target; up again it engages.
	VCTesting::FPlayWorld W(TEXT("VCStrikeNPCHoldsWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCNPCCharacterBase* NPC = SpawnDowner(W.World, FVector(0.0, 0.0, 1000.0));
	AVCNPCCharacterBase* Prey = SpawnCombatant(W.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, FVector(100.0, 0.0, 1000.0));
	AVCNPCAIController* Brain = NPC ? Cast<AVCNPCAIController>(NPC->GetController()) : nullptr;
	if (!Attacker || !Prey || !TestNotNull(TEXT("The NPC's brain"), Brain))
	{
		return false;
	}
	Brain->SetAIEnabled(true);
	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(NPC, DownStrike(Attacker, 0.f, FVector(100.0, 0.0, 0.0))).bKnockedDown);
	FVCSeatTestAccess::Remember(*Brain, Prey);
	FVCSeatTestAccess::Think(*Brain);
	TestTrue(TEXT("Down: the brain does not engage"), Brain->GetAIState() == EVCNPCAIState::Idle);
	TestTrue(TEXT("Down: the target is kept"), Brain->GetTarget() == Prey);
	static_cast<AActor*>(Brain)->Tick(Dt);
	TestTrue(TEXT("Down: no move asked for"), NPC->GetPendingMovementInputVector().IsNearlyZero());

	NPC->CombatComponent->EndKnockDown();
	FVCSeatTestAccess::Think(*Brain);
	TestTrue(TEXT("Up: it engages"), Brain->GetAIState() == EVCNPCAIState::Attack || Brain->GetAIState() == EVCNPCAIState::Chase);
	Brain->SetAIEnabled(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_GetsUp, "VoxelCharacter.Strike.GetsUp", VC_STRIKE_FLAGS)
bool FVCStrike_GetsUp::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeGetsUpWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCNPCCharacterBase* NPC = SpawnDowner(W.World, FVector(0.0, 0.0, 150.0));
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !NPC) { AddError(TEXT("Spawn failed")); return false; }
	UVCCombatComponent* Combat = NPC->CombatComponent;
	Step(W.World, 30);
	TestEqual(TEXT("On the floor before"), ModeOf(NPC), static_cast<int32>(MOVE_Walking));

	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(NPC, DownStrike(Attacker, 0.f, FVector(300.0, 0.0, 200.0), 2.5f)).bKnockedDown);
	Step(W.World, 144); // 2.4 s
	TestTrue(TEXT("At 2.4 s: still down"), Combat->IsKnockedDown());
	TestTrue(TEXT("At 2.4 s: no get-up yet"), NPC->ActionMontages->GetLastAction() != EVCAnimAction::GetUp);
	TestEqual(TEXT("At 2.4 s: landed"), ModeOf(NPC), static_cast<int32>(MOVE_Walking));
	Step(W.World, 9); // 2.55 s
	TestTrue(TEXT("Past 2.5 s on the ground: the get-up was sent"), NPC->ActionMontages->GetLastAction() == EVCAnimAction::GetUp);
	TestTrue(TEXT("In the get-up: still down"), Combat->IsKnockedDown() && HasDownTag(NPC));
	TestTrue(TEXT("In the get-up"), Combat->IsGettingUp());
	Step(W.World, 63); // 3.6 s: the get-up's 1.25 s not over
	TestTrue(TEXT("Before the get-up's end: still down"), Combat->IsKnockedDown() && HasDownTag(NPC));
	Step(W.World, 18); // 3.9 s
	TestFalse(TEXT("The get-up's length later: up"), Combat->IsKnockedDown());
	TestFalse(TEXT("The tag is off"), HasDownTag(NPC));
	TestFalse(TEXT("Not getting up any more"), Combat->IsGettingUp());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_WaitsToLand, "VoxelCharacter.Strike.WaitsToLand", VC_STRIKE_FLAGS)
bool FVCStrike_WaitsToLand::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeWaitsToLandWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	// 50 m above the floor: about 3.2 s of fall.
	AVCNPCCharacterBase* NPC = SpawnDowner(W.World, FVector(2000.0, 0.0, 5000.0));
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !NPC) { AddError(TEXT("Spawn failed")); return false; }
	UVCCombatComponent* Combat = NPC->CombatComponent;

	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(NPC, DownStrike(Attacker, 0.f, FVector(100.0, 0.0, 0.0), 2.5f)).bKnockedDown);
	int32 LandFrame = -1;
	int32 GetUpFrame = -1;
	for (int32 Frame = 1; Frame <= 360; ++Frame) // 6 s
	{
		Step(W.World, 1);
		if (LandFrame < 0 && ModeOf(NPC) == static_cast<int32>(MOVE_Walking))
		{
			LandFrame = Frame;
		}
		if (GetUpFrame < 0 && NPC->ActionMontages->GetLastAction() == EVCAnimAction::GetUp)
		{
			GetUpFrame = Frame;
		}
		if (Frame == 156) // 2.6 s
		{
			TestEqual(TEXT("At 2.6 s: still in the air"), ModeOf(NPC), static_cast<int32>(MOVE_Falling));
			TestTrue(TEXT("At 2.6 s: no get-up in the air"), GetUpFrame < 0 && Combat->IsKnockedDown());
		}
	}
	TestTrue(*FString::Printf(TEXT("It landed (frame %d)"), LandFrame), LandFrame > 156);
	TestTrue(*FString::Printf(TEXT("The get-up came once on the ground (frame %d, landed %d)"), GetUpFrame, LandFrame),
		GetUpFrame >= LandFrame && GetUpFrame <= LandFrame + 8);
	Step(W.World, 120);
	TestFalse(TEXT("Up after its get-up"), Combat->IsKnockedDown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Seconds, "VoxelCharacter.Strike.Seconds", VC_STRIKE_FLAGS)
bool FVCStrike_Seconds::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("0: 0.1"), UVCCombatComponent::ClampDownSeconds(0.f), 0.1f);
	TestEqual(TEXT("Negative: 0.1"), UVCCombatComponent::ClampDownSeconds(-4.f), 0.1f);
	TestEqual(TEXT("Huge: 30"), UVCCombatComponent::ClampDownSeconds(1.0e9f), 30.f);
	TestEqual(TEXT("In range: kept"), UVCCombatComponent::ClampDownSeconds(2.5f), 2.5f);
	TestEqual(TEXT("Not a number: 2.5"), UVCCombatComponent::ClampDownSeconds(std::numeric_limits<float>::quiet_NaN()), 2.5f);
	TestEqual(TEXT("Infinite: 2.5"), UVCCombatComponent::ClampDownSeconds(std::numeric_limits<float>::infinity()), 2.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_DeathWhileDown, "VoxelCharacter.Strike.DeathWhileDown", VC_STRIKE_FLAGS)
bool FVCStrike_DeathWhileDown::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeDeathWhileDownWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCNPCCharacterBase* NPC = SpawnDowner(W.World, FVector(0.0, 0.0, 150.0));
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !NPC) { AddError(TEXT("Spawn failed")); return false; }
	Step(W.World, 30);

	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(NPC, DownStrike(Attacker, 0.f, FVector(300.0, 0.0, 200.0))).bKnockedDown);
	Step(W.World, 30);
	UVCCombatStatics::ApplyDamageToActor(NPC, UVCCombatStatics::MakeDamageContext(Attacker, Attacker, 1000.f, FGameplayTag(), false));
	TestTrue(TEXT("Dead"), NPC->IsDead());
	TestFalse(TEXT("Dead: not knocked down"), NPC->CombatComponent->IsKnockedDown());
	TestFalse(TEXT("Dead: the tag is off"), HasDownTag(NPC));
	Step(W.World, 300); // 5 s
	TestTrue(TEXT("No get-up later"), NPC->ActionMontages->GetLastAction() != EVCAnimAction::GetUp);
	TestFalse(TEXT("Still not knocked down"), NPC->CombatComponent->IsKnockedDown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_Respawn, "VoxelCharacter.Strike.Respawn", VC_STRIKE_FLAGS)
bool FVCStrike_Respawn::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeRespawnWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AVCNPCCharacterBase* NPC = SpawnDowner(W.World, FVector(0.0, 0.0, 1000.0));
	AVCCharacterBase* Player = VCSeatTests::SpawnPlayer(W.World, VCSeatTests::Start + FVector(0.0, 2000.0, 0.0));
	AController* Controller = Player ? Player->GetController() : nullptr;
	UAbilitySystemComponent* PlayerASC = Player ? Player->GetAbilitySystemComponent() : nullptr;
	if (!Attacker || !NPC || !Controller || !TestNotNull(TEXT("The player's ability system"), PlayerASC)) { AddError(TEXT("Spawn failed")); return false; }
	Player->ActionMontages->ActionAnimSets = { MakeDownSet() };

	// A revive clears it.
	TestTrue(TEXT("Down"), UCGFCombatStatics::StrikeActor(NPC, DownStrike(Attacker, 0.f, FVector(800.0, 0.0, 300.0))).bKnockedDown);
	NPC->CombatComponent->Revive(1.f);
	TestFalse(TEXT("Revived: not down"), NPC->CombatComponent->IsKnockedDown());
	TestFalse(TEXT("Revived: the tag is off"), HasDownTag(NPC));

	// A player's body that goes while down leaves no tag on the player state's ability system.
	TestTrue(TEXT("The player down"), UCGFCombatStatics::StrikeActor(Player, DownStrike(Attacker, 0.f, FVector(800.0, 0.0, 300.0))).bKnockedDown);
	TestTrue(TEXT("The player state's ability system has the tag"), PlayerASC->HasMatchingGameplayTag(CGFGameplayTags::State_KnockedDown));
	Controller->UnPossess();
	Player->Destroy();
	TestFalse(TEXT("The body gone: the tag is off"), PlayerASC->HasMatchingGameplayTag(CGFGameplayTags::State_KnockedDown));

	// A tag left on it all the same (however it came there) goes with the next avatar.
	PlayerASC->AddLooseGameplayTag(CGFGameplayTags::State_KnockedDown, 1, EGameplayTagReplicationState::TagOnly);
	AVCCharacterBase* Next = VCSeatTests::SpawnBody(W.World, VCSeatTests::Start + FVector(0.0, 4000.0, 0.0));
	if (!TestNotNull(TEXT("The next avatar"), Next))
	{
		return false;
	}
	Controller->Possess(Next);
	TestFalse(TEXT("A new avatar: not down"), Next->CombatComponent->IsKnockedDown());
	TestFalse(TEXT("A new avatar: the leftover tag is off"), PlayerASC->HasMatchingGameplayTag(CGFGameplayTags::State_KnockedDown));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_OddStates, "VoxelCharacter.Strike.OddStates", VC_STRIKE_FLAGS)
bool FVCStrike_OddStates::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeOddStatesWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCNPCCharacterBase* Rising = SpawnDowner(W.World, FVector(0.0, 0.0, 150.0));
	AVCNPCCharacterBase* Falling = SpawnDowner(W.World, FVector(0.0, 6000.0, 3000.0)); // 30 m up: in the air at the strike
	AVCNPCCharacterBase* Flying = SpawnDowner(W.World, FVector(0.0, 2000.0, 150.0));
	AVCNPCCharacterBase* Dead = SpawnDowner(W.World, FVector(0.0, 4000.0, 150.0));
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !Rising || !Falling || !Flying || !Dead) { AddError(TEXT("Spawn failed")); return false; }
	Step(W.World, 30);
	const FVector Push(300.0, 0.0, 200.0);

	// During its own get-up: refused as down.
	TestTrue(TEXT("Rising: down"), UCGFCombatStatics::StrikeActor(Rising, DownStrike(Attacker, 0.f, Push)).bKnockedDown);
	Step(W.World, 153); // 2.55 s
	TestTrue(TEXT("Rising: in its get-up"), Rising->CombatComponent->IsGettingUp());
	TestRefused(*this, TEXT("A strike during the get-up"), UCGFCombatStatics::StrikeActor(Rising, DownStrike(Attacker, 10.f, Push)), ECGFDamageResult::Rejected_Down);

	// Already falling: it goes down. (Set so: an NPC far from any player may not have run its first movement tick yet.)
	Falling->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
	TestEqual(TEXT("Falling: in the air"), ModeOf(Falling), static_cast<int32>(MOVE_Falling));
	TestTrue(TEXT("Falling: down"), UCGFCombatStatics::StrikeActor(Falling, DownStrike(Attacker, 0.f, Push)).bKnockedDown);

	// In debug flight: hurt and pushed as it can be, not down.
	Cast<UVCMovementComponent>(Flying->GetCharacterMovement())->SetDebugFlight(true);
	TestFalse(TEXT("Debug flight: not down"), UCGFCombatStatics::StrikeActor(Flying, DownStrike(Attacker, 10.f, Push)).bKnockedDown);
	Cast<UVCMovementComponent>(Flying->GetCharacterMovement())->SetDebugFlight(false);

	// Between death and respawn: refused as dead.
	Dead->CombatComponent->Kill(FCGFDamageContext());
	TestRefused(*this, TEXT("Dead"), UCGFCombatStatics::StrikeActor(Dead, DownStrike(Attacker, 10.f, Push)), ECGFDamageResult::Rejected_Dead);

	Step(W.World, 800, 0.05f); // 40 s
	for (AVCNPCCharacterBase* NPC : { Rising, Falling, Flying, Dead })
	{
		TestFalse(*FString::Printf(TEXT("%s: not down after 40 s"), *NPC->GetName()), NPC->CombatComponent->IsKnockedDown() || HasDownTag(NPC));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_GoneWhileDown, "VoxelCharacter.Strike.GoneWhileDown", VC_STRIKE_FLAGS)
bool FVCStrike_GoneWhileDown::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeGoneWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCNPCCharacterBase* Destroyed = SpawnDowner(W.World, FVector(0.0, 0.0, 150.0));
	AVCCharacterBase* Player = VCSeatTests::SpawnPlayer(W.World, FVector(0.0, 3000.0, 150.0));
	AController* Controller = Player ? Player->GetController() : nullptr;
	UAbilitySystemComponent* PlayerASC = Player ? Player->GetAbilitySystemComponent() : nullptr;
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !Destroyed || !Controller || !PlayerASC) { AddError(TEXT("Spawn failed")); return false; }
	Player->ActionMontages->ActionAnimSets = { MakeDownSet() };
	Step(W.World, 30);

	const FVector Push(300.0, 0.0, 200.0);
	TestTrue(TEXT("The NPC down"), UCGFCombatStatics::StrikeActor(Destroyed, DownStrike(Attacker, 0.f, Push)).bKnockedDown);
	TestTrue(TEXT("The player down"), UCGFCombatStatics::StrikeActor(Player, DownStrike(Attacker, 0.f, Push)).bKnockedDown);

	FWarningCapture Warnings;
	Destroyed->Destroy();
	Controller->UnPossess();
	Step(W.World, 400, 0.05f); // 20 s: past its seconds, a wait for the ground and a get-up
	const FString Logged = Warnings.Joined();
	TestTrue(*FString::Printf(TEXT("Nothing logged at Warning (%s)"), *Logged), Logged.IsEmpty());
	TestFalse(TEXT("The body with no controller is up"), Player->CombatComponent->IsKnockedDown());
	TestFalse(TEXT("and the player state's ability system has no tag"), PlayerASC->HasMatchingGameplayTag(CGFGameplayTags::State_KnockedDown));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_LearnsLate, "VoxelCharacter.Strike.LearnsLate", VC_STRIKE_FLAGS)
bool FVCStrike_LearnsLate::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeLearnsLateWorld"), /*bDestroyActorsFirst=*/true);
	UVCActionAnimSet* Set = MakeDownSet(/*bBody=*/true);
	AVCNPCCharacterBase* NPC = SpawnDowner(W.World, FVector(0.0, 0.0, 1000.0), Set);
	AVCNPCCharacterBase* Other = SpawnDowner(W.World, FVector(1000.0, 0.0, 1000.0), MakeDownSet(/*bBody=*/true));
	UAnimInstance* Anim = NPC ? GiveBody(NPC) : nullptr;
	UAnimInstance* OtherAnim = Other ? GiveBody(Other) : nullptr;
	if (!TestNotNull(TEXT("A body"), Anim) || !TestNotNull(TEXT("Another body"), OtherAnim))
	{
		return false;
	}
	// The struct is replicated, with its notification.
	const FProperty* Property = FindFProperty<FProperty>(UVCCombatComponent::StaticClass(), TEXT("KnockDown"));
	TestTrue(TEXT("KnockDown is replicated with a notification"), Property && Property->HasAllPropertyFlags(CPF_Net | CPF_RepNotify));
	TestTrue(TEXT("notifying OnRep_KnockDown"), Property && Property->RepNotifyFunc == FName(TEXT("OnRep_KnockDown")));
	UClass* CombatClass = UVCCombatComponent::StaticClass();
	CombatClass->SetUpRuntimeReplicationData();
	TestTrue(TEXT("and among the class's replicated properties"), Property && CombatClass->ClassReps.ContainsByPredicate(
		[Property](const FRepRecord& Record) { return Record.Property == Property; }));

	// A client that learns of it with nothing playing: the lying pose, from the fall's end.
	NPC->SetRole(ROLE_SimulatedProxy);
	Other->SetRole(ROLE_SimulatedProxy);
	FVCStrikeTestAccess::Receive(*NPC->CombatComponent, true, EVCHitDirection::Back);
	UAnimMontage* Fall = Set->KnockDown.Back;
	TestTrue(TEXT("The back's fall plays"), Anim->Montage_IsPlaying(Fall));
	TestTrue(TEXT("from its end"), FMath::IsNearlyEqual(Anim->Montage_GetPosition(Fall), Fall->GetPlayLength(), 1.0e-3f));
	Step(W.World, 30);
	// Held: still active at full weight (a montage with no auto blend-out that played out no longer counts as playing).
	const FAnimMontageInstance* Held = Anim->GetActiveInstanceForMontage(Fall);
	TestTrue(*FString::Printf(TEXT("Half a second on, the lying pose is still held (instance %s, playing %d)"), Held ? TEXT("active") : TEXT("gone"),
		Held ? static_cast<int32>(Held->IsPlaying()) : -1), Held && Anim->Montage_IsActive(Fall));
	TestTrue(*FString::Printf(TEXT("at the fall's end (%.4f of %.4f)"), Anim->Montage_GetPosition(Fall), Fall->GetPlayLength()),
		FMath::IsNearlyEqual(Anim->Montage_GetPosition(Fall), Fall->GetPlayLength(), 1.0e-3f));

	// A clearing that arrives with nothing playing changes nothing.
	const int32 OtherPlayed = Other->ActionMontages->GetActionsPlayed();
	FVCKnockDown WasDown;
	WasDown.bDown = true;
	FVCStrikeTestAccess::Receive(*Other->CombatComponent, false, EVCHitDirection::Front, WasDown);
	TestEqual(TEXT("A clearing with nothing playing plays nothing"), Other->ActionMontages->GetActionsPlayed(), OtherPlayed);
	TestFalse(TEXT("and nothing plays"), OtherAnim->IsAnyMontagePlaying());

	// The clearing of the one that lies lets the pose go.
	FVCKnockDown Lying;
	Lying.bDown = true;
	Lying.Side = EVCHitDirection::Back;
	FVCStrikeTestAccess::Receive(*NPC->CombatComponent, false, EVCHitDirection::Back, Lying);
	const FAnimMontageInstance* FallInstance = Anim->GetActiveInstanceForMontage(Fall);
	TestTrue(TEXT("The clearing lets the lying pose go"), !FallInstance || FallInstance->IsStopped());

	NPC->SetRole(ROLE_Authority);
	Other->SetRole(ROLE_Authority);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_LearnsLateBeforeBeginPlay, "VoxelCharacter.Strike.LearnsLateBeforeBeginPlay", VC_STRIKE_FLAGS)
bool FVCStrike_LearnsLateBeforeBeginPlay::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	// The engine's order for an actor a client first sees (a join, relevancy; DataChannel.cpp's ProcessBunch): its
	// properties and their RepNotifies first, BeginPlay after (PostNetInit). So the first knock-down's OnRep finds nobody
	// bound, and each listener must catch up with the state when play begins.
	VCTesting::FPlayWorld W(TEXT("VCStrikeLearnsLateBeforeBeginPlayWorld"), /*bDestroyActorsFirst=*/true);
	UVCActionAnimSet* Set = MakeDownSet(/*bBody=*/true);
	USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	const FTransform Transform(FVector(0.0, 0.0, 1000.0));
	AVCNPCCharacterBase* NPC = W.World->SpawnActorDeferred<AVCNPCCharacterBase>(AVCNPCCharacterBase::StaticClass(), Transform,
		nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("The NPC"), NPC) || !TestNotNull(TEXT("The cube's mesh"), Cube))
	{
		return false;
	}
	NPC->StartingMaxHealth = 100.f;
	NPC->DestroyAfterDeathDelay = 0.f;
	NPC->bAIEnabled = false;
	NPC->CombatComponent->FactionTag = CGFGameplayTags::Faction_Monster;
	NPC->ActionMontages->ActionAnimSets.Add(Set);
	// The body as the class's defaults give it: it registers, and its anim instance is made, with the actor.
	USkeletalMeshComponent* Mesh = NPC->GetMesh();
	Mesh->SetSkeletalMeshAsset(Cube);
	Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Mesh->SetAnimationMode(EAnimationMode::AnimationBlueprint);
	Mesh->AnimClass = UAnimInstance::StaticClass();
	// A client's copy: the knock-down arrives with the actor, and its OnRep runs before play begins.
	NPC->SetRole(ROLE_SimulatedProxy);
	FVCStrikeTestAccess::Receive(*NPC->CombatComponent, true, EVCHitDirection::Back);
	TestFalse(TEXT("The OnRep came before BeginPlay"), NPC->HasActorBegunPlay());
	NPC->FinishSpawning(Transform);
	TestTrue(TEXT("Play has begun"), NPC->HasActorBegunPlay());

	UAnimInstance* Anim = Mesh->GetAnimInstance();
	if (!TestNotNull(TEXT("The body's anim instance"), Anim))
	{
		return false;
	}
	UAnimMontage* Fall = Set->KnockDown.Back;
	TestTrue(TEXT("From its first frame: the back's fall is shown"), Anim->Montage_IsActive(Fall));
	TestTrue(*FString::Printf(TEXT("at its end (%.4f of %.4f)"), Anim->Montage_GetPosition(Fall), Fall->GetPlayLength()),
		FMath::IsNearlyEqual(Anim->Montage_GetPosition(Fall), Fall->GetPlayLength(), 1.0e-3f));
	Step(W.World, 30);
	TestTrue(TEXT("Half a second on, the lying pose is still held"), Anim->Montage_IsActive(Fall));

	// The get-up as it reaches a client (the server's send), then the state's clearing.
	NPC->ActionMontages->PlayActionLocal(EVCAnimAction::GetUp, static_cast<int32>(EVCHitDirection::Back));
	TestTrue(TEXT("The get-up plays"), Anim->Montage_IsActive(Set->GetUp.Front));
	TestFalse(TEXT("and the fall gives way to it"), Anim->Montage_IsActive(Fall));
	FVCKnockDown Lying;
	Lying.bDown = true;
	Lying.Side = EVCHitDirection::Back;
	FVCStrikeTestAccess::Receive(*NPC->CombatComponent, false, EVCHitDirection::Back, Lying);
	TestFalse(TEXT("Up: no fall held"), Anim->Montage_IsActive(Fall));
	TestFalse(TEXT("Up: not knocked down"), NPC->CombatComponent->IsKnockedDown());

	NPC->SetRole(ROLE_Authority);
	return true;
}

// A strike's push on an NPC whose brain has slowed its movement (resting: a tick every vc.AI.RestTickInterval, G125; or
// far from every player, G73): the launch takes effect at the next frame's movement tick, a frame long, with or without
// a knock-down. Before, the launch waited as a pending launch for the movement's next slow tick (up to half a second, the
// pawn frozen where it stood while a car drove through it) and was then integrated over the whole wait, so the air's
// braking ate most of it; a knocked-down NPC's brain never woke its movement at all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_PushWakesSlowMovement, "VoxelCharacter.Strike.PushWakesSlowMovement", VC_STRIKE_FLAGS)
bool FVCStrike_PushWakesSlowMovement::RunTest(const FString& Parameters)
{
	using namespace VCStrikeDownHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikePushWakesWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCNPCCharacterBase* Downer = SpawnDowner(W.World, FVector(0.0, 0.0, 150.0));
	AVCNPCCharacterBase* Stander = SpawnCombatant(W.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0.0, 3000.0, 150.0));
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !Downer || !Stander) { AddError(TEXT("Spawn failed")); return false; }
	TestTrue(TEXT("The NPC that goes down has its brain"), Cast<AVCNPCAIController>(Downer->GetController()) != nullptr);
	TestTrue(TEXT("The NPC that stays up has its brain"), Cast<AVCNPCAIController>(Stander->GetController()) != nullptr);
	// The world's wind drifts a pawn in the air (WindPushFactor of the weather's wind, along +Y here): off, so the
	// velocity read is the push's and the air's braking only.
	for (AVCNPCCharacterBase* NPC : { Downer, Stander })
	{
		if (UVCMovementComponent* VCMove = Cast<UVCMovementComponent>(NPC->GetCharacterMovement()))
		{
			VCMove->WindPushFactor = 0.f;
		}
	}
	Step(W.World, 150); // 2.5 s: both stand at rest, the brain's rate decided at least twice

	const FVector Push(600.0, -600.0, 200.0);
	const struct { const TCHAR* What; AVCNPCCharacterBase* NPC; bool bDown; } Cases[] = { { TEXT("Knocked down"), Downer, true }, { TEXT("Not knocked down"), Stander, false } };
	for (const auto& Case : Cases)
	{
		UCharacterMovementComponent* Move = Case.NPC->GetCharacterMovement();
		TestTrue(*FString::Printf(TEXT("%s: before, its movement is slowed by the brain (a tick every %.2f s)"), Case.What, Move->GetComponentTickInterval()),
			Move->GetComponentTickInterval() >= 0.4f);
		FCGFStrike Strike = Case.bDown ? DownStrike(Attacker, 0.f, Push) : MakeStrike(Attacker, 0.f, Push);
		const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Case.NPC, Strike);
		TestTrue(*FString::Printf(TEXT("%s: pushed"), Case.What), Result.bPushed);
		TestEqual(*FString::Printf(TEXT("%s: knocked down as asked"), Case.What), Result.bKnockedDown, Case.bDown);
		// A strike's flight is not braked by the movement (its BrakingFriction times BrakingFrictionFactor would take 5% a frame).
		Step(W.World, 1);
		TestTrue(*FString::Printf(TEXT("%s: the next frame's movement took the launch (still waiting: %s)"), Case.What, *Move->PendingLaunchVelocity.ToCompactString()),
			Move->PendingLaunchVelocity.IsNearlyZero());
		TestEqual(*FString::Printf(TEXT("%s: after one frame, X is the push's"), Case.What), Move->Velocity.X, Push.X, 6.0);
		TestEqual(*FString::Printf(TEXT("%s: after one frame, Y is the push's"), Case.What), Move->Velocity.Y, Push.Y, 6.0);
		Step(W.World, 1);
		TestEqual(*FString::Printf(TEXT("%s: after two frames, Y is still the push's"), Case.What), Move->Velocity.Y, Push.Y, 6.0);
	}
	return true;
}

// ---------------------------------------------------------------------------
// A strike that pushes plays no flinch (D342, G545), and a strike's flight is not braked by the movement (vehicle P5c,
// the gate's correctness round): the same push carries an NPC (air braking 3/s) and a player (0) as far.
// ---------------------------------------------------------------------------
namespace VCStrikeFlightHelpers
{
	using namespace VCStrikeDownHelpers;

	/** The down set with a hit reaction from every side (a montage of 0.6 s; no body needed for the count). */
	UVCActionAnimSet* MakeFlinchSet()
	{
		UVCActionAnimSet* Set = MakeDownSet();
		UAnimMontage* Flinch = MakeDownMontage(0.6f, /*bBody=*/false);
		Set->HitReact.Front = Flinch;
		Set->HitReact.Back = Flinch;
		Set->HitReact.Left = Flinch;
		Set->HitReact.Right = Flinch;
		return Set;
	}

#if WITH_EDITOR
	/**
	 * A montage of the skeletal cube's skeleton whose one animation has root motion on and stands still: what an attack
	 * with root motion is to the movement (it takes the montage's root motion and replaces the velocity along the ground
	 * with it), with no motion of its own. Built through the animation's data controller, so the editor only.
	 * @param Seconds Its length
	 * @return The montage; null when the skeletal cube cannot be loaded
	 */
	UAnimMontage* MakeRootMotionMontage(float Seconds)
	{
		USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
		if (!Cube || !Cube->GetSkeleton())
		{
			return nullptr;
		}
		UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage());
		Sequence->SetSkeleton(Cube->GetSkeleton());
		const FFrameRate Rate(30, 1);
		IAnimationDataController& Controller = Sequence->GetController();
		Controller.OpenBracket(FText::FromString(TEXT("A root motion test animation")), false);
		Controller.InitializeModel();
		Controller.SetFrameRate(Rate, false);
		Controller.SetNumberOfFrames(FFrameNumber(FMath::Max(FMath::RoundToInt32(Seconds * 30.f), 1)), false);
		Controller.CloseBracket(false);
		Sequence->bEnableRootMotion = true;
		Sequence->WaitOnExistingCompression();
		UAnimMontage* Montage = UAnimMontage::CreateSlotAnimationAsDynamicMontage(Sequence, TEXT("DefaultSlot"), /*BlendInTime=*/0.f, /*BlendOutTime=*/0.f);
		if (Montage)
		{
			Montage->bEnableAutoBlendOut = false;
		}
		return Montage;
	}
#endif

	/** Turns the world's wind drift off on a character, so its air velocity is the push's and gravity's alone. */
	void NoWind(ACharacter* Character)
	{
		if (UVCMovementComponent* Move = Character ? Cast<UVCMovementComponent>(Character->GetCharacterMovement()) : nullptr)
		{
			Move->WindPushFactor = 0.f;
		}
	}

	/** What one flight from a strike to its landing saw. */
	struct FFlight
	{
		/** Level distance from where it stood at the strike to where it landed, uu. */
		double LevelDistance = -1.0;
		/** Its level velocity in the last frame it was still falling, uu/s. */
		FVector LastAirLevelVelocity = FVector::ZeroVector;
		/** Frames in the air; -1 when it never landed in the watch. */
		int32 AirFrames = -1;
		/** Whether the movement said it was in a strike's flight in every frame it fell. */
		bool bFlightEveryFrame = true;
	};

	/** Steps the world until Character lands (at most Frames), from a strike just made. */
	FFlight WatchFlight(UWorld* World, ACharacter* Character, const FVector& From, int32 Frames = 240)
	{
		FFlight Seen;
		const UVCMovementComponent* Move = Cast<UVCMovementComponent>(Character->GetCharacterMovement());
		for (int32 Frame = 1; Frame <= Frames; ++Frame)
		{
			Step(World, 1);
			if (Move->IsFalling())
			{
				Seen.LastAirLevelVelocity = FVector(Move->Velocity.X, Move->Velocity.Y, 0.0);
				Seen.bFlightEveryFrame &= Move->IsInStrikeFlight();
				continue;
			}
			if (Frame > 1)
			{
				Seen.AirFrames = Frame - 1;
				Seen.LevelDistance = FVector::Dist2D(Character->GetActorLocation(), From);
				return Seen;
			}
		}
		return Seen;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_PushNoFlinch, "VoxelCharacter.Strike.PushNoFlinch", VC_STRIKE_FLAGS)
bool FVCStrike_PushNoFlinch::RunTest(const FString& Parameters)
{
	using namespace VCStrikeFlightHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikePushNoFlinchWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCNPCCharacterBase* Pushed = SpawnDowner(W.World, FVector(0.0, 0.0, 150.0), MakeFlinchSet());
	AVCNPCCharacterBase* Hit = SpawnDowner(W.World, FVector(0.0, 3000.0, 150.0), MakeFlinchSet());
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !Pushed || !Hit) { AddError(TEXT("Spawn failed")); return false; }
	NoWind(Pushed);
	Step(W.World, 30);
	TestEqual(TEXT("On the floor before"), ModeOf(Pushed), static_cast<int32>(MOVE_Walking));

	// A car's strike under the knock-down's mark: hurt and pushed, no knock-down asked. The push is the reaction.
	const FVector Push(610.0, 610.0, 214.0);
	const int32 PlayedBefore = Pushed->ActionMontages->GetActionsPlayed();
	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Pushed, MakeStrike(Attacker, 10.f, Push));
	TestEqual(TEXT("Hurt"), ResultName(Result.Damage), ResultName(ECGFDamageResult::Applied));
	TestTrue(TEXT("Pushed"), Result.bPushed);
	TestFalse(TEXT("Not knocked down"), Result.bKnockedDown);
	TestEqual(*FString::Printf(TEXT("No hit reaction played (actions %d -> %d, the last %s)"), PlayedBefore, Pushed->ActionMontages->GetActionsPlayed(),
		*StaticEnum<EVCAnimAction>()->GetNameStringByValue(static_cast<int64>(Pushed->ActionMontages->GetLastAction()))),
		Pushed->ActionMontages->GetActionsPlayed(), PlayedBefore);
	Step(W.World, 1);
	const UCharacterMovementComponent* Move = Pushed->GetCharacterMovement();
	const FVector Level(Move->Velocity.X, Move->Velocity.Y, 0.0);
	TestTrue(*FString::Printf(TEXT("After the launch the level velocity is the push's (%s)"), *Level.ToCompactString()),
		Move->IsFalling() && Level.Equals(FVector(Push.X, Push.Y, 0.0), 1.0));

	// The counter-case: damage with no push still flinches.
	const int32 HitBefore = Hit->ActionMontages->GetActionsPlayed();
	const FCGFStrikeResult Plain = UCGFCombatStatics::StrikeActor(Hit, MakeStrike(Attacker, 10.f, FVector::ZeroVector));
	TestEqual(TEXT("Damage with no push: hurt"), ResultName(Plain.Damage), ResultName(ECGFDamageResult::Applied));
	TestFalse(TEXT("and not pushed"), Plain.bPushed);
	TestEqual(TEXT("and one action played"), Hit->ActionMontages->GetActionsPlayed(), HitBefore + 1);
	TestTrue(TEXT("the hit reaction"), Hit->ActionMontages->GetLastAction() == EVCAnimAction::HitReact);
	return true;
}

#if WITH_EDITOR
// The final review's Important 2: a montage with root motion already playing on a standing character with no input
// (an attack) was taken at the move that took a strike's launch, decided while the pawn still walked, and the engine then
// replaced the launch's velocity along the ground with the montage's root motion. A waiting launch counts as a fall there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_PushOverRootMotion, "VoxelCharacter.Strike.PushOverRootMotion", VC_STRIKE_FLAGS)
bool FVCStrike_PushOverRootMotion::RunTest(const FString& Parameters)
{
	using namespace VCStrikeFlightHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikePushOverRootMotionWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCNPCCharacterBase* Pushed = SpawnCombatant(W.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0.0, 0.0, 150.0));
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !Pushed) { AddError(TEXT("Spawn failed")); return false; }
	UAnimInstance* Anim = GiveBody(Pushed);
	UAnimMontage* Attack = MakeRootMotionMontage(3.f);
	if (!TestNotNull(TEXT("The body's anim instance"), Anim) || !TestNotNull(TEXT("A montage with root motion"), Attack))
	{
		return false;
	}
	NoWind(Pushed);
	Step(W.World, 30);
	TestEqual(TEXT("On the floor before"), ModeOf(Pushed), static_cast<int32>(MOVE_Walking));

	// The attack plays, standing, with no input: the movement takes its root motion (the case this guards).
	TestTrue(TEXT("The montage has root motion"), Attack->HasRootMotion());
	TestTrue(TEXT("It plays"), Anim->Montage_Play(Attack) > 0.f);
	Step(W.World, 2);
	TestTrue(TEXT("The movement takes its root motion"), Pushed->IsPlayingRootMotion());

	// A car's strike under the knock-down's mark, with a level part: hurt and pushed, not down.
	const FVector Push(610.0, 610.0, 214.0);
	const FCGFStrikeResult Result = UCGFCombatStatics::StrikeActor(Pushed, MakeStrike(Attacker, 10.f, Push));
	TestTrue(TEXT("Pushed"), Result.bPushed);
	TestFalse(TEXT("Not knocked down"), Result.bKnockedDown);
	Step(W.World, 1);
	const UCharacterMovementComponent* Move = Pushed->GetCharacterMovement();
	const FVector Level(Move->Velocity.X, Move->Velocity.Y, 0.0);
	TestTrue(TEXT("The move took the launch"), Move->IsFalling() && Move->PendingLaunchVelocity.IsNearlyZero());
	TestTrue(*FString::Printf(TEXT("After the move that took the launch the speed along the ground is the push's (%s, the push %s)"), *Level.ToCompactString(),
		*FVector(Push.X, Push.Y, 0.0).ToCompactString()), Level.Equals(FVector(Push.X, Push.Y, 0.0), 1.0));
	// One line a frame: what a failure needs to say who took the push (the brain's stop did, G570).
	const AVCNPCAIController* Brain = Cast<AVCNPCAIController>(Pushed->GetController());
	auto Trace = [this, Pushed, Move, Anim, Brain](int32 Frame)
	{
		AddInfo(FString::Printf(TEXT("Frame %d: mode %d, velocity %s, launch waiting %s, root motion mode %d, takes root motion %d, height %.2f, brain %s"), Frame, ModeOf(Pushed),
			*Move->Velocity.ToCompactString(), *Move->PendingLaunchVelocity.ToCompactString(), static_cast<int32>(Anim->RootMotionMode.GetValue()),
			Pushed->IsPlayingRootMotion() ? 1 : 0, Pushed->GetActorLocation().Z - Pushed->GetSimpleCollisionHalfHeight(),
			Brain ? *StaticEnum<EVCNPCAIState>()->GetNameStringByValue(static_cast<int64>(Brain->GetAIState())) : TEXT("none")));
	};
	Trace(0);
	for (int32 Frame = 1; Frame <= 5; ++Frame)
	{
		Step(W.World, 1);
		Trace(Frame);
	}
	const FVector LaterLevel(Move->Velocity.X, Move->Velocity.Y, 0.0);
	TestTrue(*FString::Printf(TEXT("and five frames later still (%s)"), *LaterLevel.ToCompactString()), LaterLevel.Equals(FVector(Push.X, Push.Y, 0.0), 1.0));
	AddInfo(FString::Printf(TEXT("Velocity along the ground after the launch's move %s, five frames later %s cm/s"), *Level.ToCompactString(), *LaterLevel.ToCompactString()));
	return true;
}
#endif

// G570: a struck NPC turns on whoever struck it, and its next thought (every PerceptionInterval, at a random phase) finds
// nobody in reach and stands guard. Its stop took the velocity of a pawn still in the air, and the push was lost.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_BrainLeavesFlight, "VoxelCharacter.Strike.BrainLeavesFlight", VC_STRIKE_FLAGS)
bool FVCStrike_BrainLeavesFlight::RunTest(const FString& Parameters)
{
	using namespace VCStrikeFlightHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeBrainLeavesFlightWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCNPCCharacterBase* Pushed = SpawnCombatant(W.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0.0, 0.0, 150.0));
	AVCNPCAIController* Brain = Pushed ? Cast<AVCNPCAIController>(Pushed->GetController()) : nullptr;
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !TestNotNull(TEXT("The NPC's brain"), Brain)) { return false; }
	NoWind(Pushed);
	Step(W.World, 30);
	TestEqual(TEXT("On the floor before"), ModeOf(Pushed), static_cast<int32>(MOVE_Walking));

	// The hurt turns it on its attacker, who is far out of its sight. From here it thinks only when the test makes it: a
	// thought in the strike's own frame comes before the launch's move and takes nothing, and a late one, more than twice
	// its AcceptanceRadius from home, sends it back there, which stops nothing.
	Brain->PerceptionInterval = 60.f;
	const FVector Push(610.0, 610.0, 400.0);
	const UCharacterMovementComponent* Move = Pushed->GetCharacterMovement();
	TestTrue(TEXT("Pushed"), UCGFCombatStatics::StrikeActor(Pushed, MakeStrike(Attacker, 10.f, Push)).bPushed);
	TestTrue(TEXT("Struck: it turns on its attacker"), Brain->GetAIState() == EVCNPCAIState::Chase);

	Step(W.World, 1);
	TestTrue(TEXT("The move took the launch"), Move->IsFalling() && Move->PendingLaunchVelocity.IsNearlyZero());

	// One thought in the air, one move from home, then some more of the flight (0.8 s).
	FVCSeatTestAccess::Think(*Brain);
	Step(W.World, 5);
	TestTrue(TEXT("It thought and stands guard"), Brain->GetAIState() == EVCNPCAIState::Idle);
	TestTrue(TEXT("still in the air"), Move->IsFalling());
	const FVector Level(Move->Velocity.X, Move->Velocity.Y, 0.0);
	TestTrue(*FString::Printf(TEXT("and the speed along the ground is the push's still (%s)"), *Level.ToCompactString()),
		Level.Equals(FVector(Push.X, Push.Y, 0.0), 1.0));
	Step(W.World, 120);
	TestEqual(TEXT("Landed"), ModeOf(Pushed), static_cast<int32>(MOVE_Walking));
	TestTrue(*FString::Printf(TEXT("and at rest (%s)"), *Move->Velocity.ToCompactString()), Move->Velocity.IsNearlyZero(1.0));

	// The counter-case: walking, the brain's stop is at once.
	AVCNPCCharacterBase* Prey = SpawnCombatant(W.World, CGFGameplayTags::Faction_Player, 100.f, 0.f, 0.f, Pushed->GetActorLocation() + FVector(120.0, 0.0, 0.0));
	if (!TestNotNull(TEXT("Somebody to attack"), Prey)) { return false; }
	Pushed->GetCharacterMovement()->Velocity = FVector(200.0, 0.0, 0.0);
	FVCSeatTestAccess::Remember(*Brain, Prey);
	FVCSeatTestAccess::Think(*Brain);
	TestTrue(TEXT("Somebody in reach: it attacks"), Brain->GetAIState() == EVCNPCAIState::Attack);
	TestTrue(*FString::Printf(TEXT("and stops at once (%s)"), *Move->Velocity.ToCompactString()), Move->Velocity.IsNearlyZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_FlightUnbraked, "VoxelCharacter.Strike.FlightUnbraked", VC_STRIKE_FLAGS)
bool FVCStrike_FlightUnbraked::RunTest(const FString& Parameters)
{
	using namespace VCStrikeFlightHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeFlightUnbrakedWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	AVCNPCCharacterBase* NPC = SpawnCombatant(W.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0.0, 0.0, 150.0));
	AVCCharacterBase* Player = VCSeatTests::SpawnPlayer(W.World, FVector(0.0, 3000.0, 150.0));
	AVCNPCCharacterBase* Twice = SpawnCombatant(W.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0.0, -3000.0, 150.0));
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !NPC || !Player || !Twice) { AddError(TEXT("Spawn failed")); return false; }
	for (ACharacter* Character : { static_cast<ACharacter*>(NPC), static_cast<ACharacter*>(Player), static_cast<ACharacter*>(Twice) })
	{
		NoWind(Character);
	}
	Step(W.World, 30);
	const UCharacterMovementComponent* NPCMove = NPC->GetCharacterMovement();
	const UCharacterMovementComponent* PlayerMove = Player->GetCharacterMovement();
	AddInfo(FString::Printf(TEXT("Air braking: the NPC's %.2f x %.2f, the player's %.2f x %.2f (per second)"), NPCMove->BrakingFriction, NPCMove->BrakingFrictionFactor,
		PlayerMove->BrakingFriction, PlayerMove->BrakingFrictionFactor));
	TestTrue(TEXT("The NPC brakes in the air when not struck (the case this guards)"), NPCMove->BrakingFriction * NPCMove->BrakingFrictionFactor > 1.f);
	TestEqual(TEXT("The NPC stands"), ModeOf(NPC), static_cast<int32>(MOVE_Walking));
	TestEqual(TEXT("The player stands"), ModeOf(Player), static_cast<int32>(MOVE_Walking));

	// The same push on both: the same level distance in the air, and the launch's level speed at the landing.
	const FVector Push(600.0, 0.0, 300.0);
	const FVector NPCFrom = NPC->GetActorLocation();
	const FVector PlayerFrom = Player->GetActorLocation();
	TestTrue(TEXT("The NPC pushed"), UCGFCombatStatics::StrikeActor(NPC, MakeStrike(Attacker, 0.f, Push)).bPushed);
	TestTrue(TEXT("The player pushed"), UCGFCombatStatics::StrikeActor(Player, MakeStrike(Attacker, 0.f, Push)).bPushed);
	FFlight NPCFlight;
	FFlight PlayerFlight;
	{
		// Both watched in the same frames.
		const UVCMovementComponent* A = Cast<UVCMovementComponent>(NPCMove);
		const UVCMovementComponent* B = Cast<UVCMovementComponent>(PlayerMove);
		bool bADone = false, bBDone = false;
		for (int32 Frame = 1; Frame <= 240 && !(bADone && bBDone); ++Frame)
		{
			Step(W.World, 1);
			auto Watch = [Frame](const UVCMovementComponent* Move, const ACharacter* Character, const FVector& From, FFlight& Seen, bool& bDone)
			{
				if (bDone)
				{
					return;
				}
				if (Move->IsFalling())
				{
					Seen.LastAirLevelVelocity = FVector(Move->Velocity.X, Move->Velocity.Y, 0.0);
					Seen.bFlightEveryFrame &= Move->IsInStrikeFlight();
				}
				else if (Frame > 1)
				{
					Seen.AirFrames = Frame - 1;
					Seen.LevelDistance = FVector::Dist2D(Character->GetActorLocation(), From);
					bDone = true;
				}
			};
			Watch(A, NPC, NPCFrom, NPCFlight, bADone);
			Watch(B, Player, PlayerFrom, PlayerFlight, bBDone);
		}
	}
	AddInfo(FString::Printf(TEXT("The NPC: %.1f cm in %d frames, %.1f cm/s level at the last air frame; the player: %.1f cm in %d frames, %.1f cm/s"),
		NPCFlight.LevelDistance, NPCFlight.AirFrames, NPCFlight.LastAirLevelVelocity.Size(), PlayerFlight.LevelDistance, PlayerFlight.AirFrames,
		PlayerFlight.LastAirLevelVelocity.Size()));
	TestTrue(TEXT("The NPC landed"), NPCFlight.AirFrames > 0);
	TestTrue(TEXT("The player landed"), PlayerFlight.AirFrames > 0);
	// Within 2 cm: the two land in the same frame from the same height, the capsules' sizes alike.
	TestTrue(*FString::Printf(TEXT("The same level distance in the air, within 2 cm (the NPC %.1f, the player %.1f)"), NPCFlight.LevelDistance, PlayerFlight.LevelDistance),
		NPCFlight.LevelDistance > 0.0 && FMath::Abs(NPCFlight.LevelDistance - PlayerFlight.LevelDistance) <= 2.0);
	TestTrue(*FString::Printf(TEXT("The NPC's level velocity at the landing is the launch's (%s)"), *NPCFlight.LastAirLevelVelocity.ToCompactString()),
		NPCFlight.LastAirLevelVelocity.Equals(FVector(Push.X, Push.Y, 0.0), 1.0));
	TestTrue(*FString::Printf(TEXT("The player's too (%s)"), *PlayerFlight.LastAirLevelVelocity.ToCompactString()),
		PlayerFlight.LastAirLevelVelocity.Equals(FVector(Push.X, Push.Y, 0.0), 1.0));
	TestTrue(TEXT("Both in a strike's flight every frame they fell"), NPCFlight.bFlightEveryFrame && PlayerFlight.bFlightEveryFrame);
	TestFalse(TEXT("The flight ends with the landing (the NPC)"), Cast<UVCMovementComponent>(NPCMove)->IsInStrikeFlight());
	TestFalse(TEXT("(the player)"), Cast<UVCMovementComponent>(PlayerMove)->IsInStrikeFlight());

	// Struck again in the air: the second push takes over, unbraked as well.
	const FVector TwiceFrom = Twice->GetActorLocation();
	TestTrue(TEXT("Struck once"), UCGFCombatStatics::StrikeActor(Twice, MakeStrike(Attacker, 0.f, Push)).bPushed);
	Step(W.World, 10);
	const FVector Again(0.0, -500.0, 200.0);
	TestTrue(TEXT("In the air at the second"), Twice->GetCharacterMovement()->IsFalling());
	TestTrue(TEXT("Struck again in the air"), UCGFCombatStatics::StrikeActor(Twice, MakeStrike(Attacker, 0.f, Again)).bPushed);
	const FFlight Second = WatchFlight(W.World, Twice, TwiceFrom);
	TestTrue(*FString::Printf(TEXT("After the second strike the level velocity at the landing is its push's (%s)"), *Second.LastAirLevelVelocity.ToCompactString()),
		Second.AirFrames > 0 && Second.LastAirLevelVelocity.Equals(FVector(Again.X, Again.Y, 0.0), 1.0));
	TestTrue(TEXT("in a strike's flight throughout"), Second.bFlightEveryFrame);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStrike_OrdinaryFallBraked, "VoxelCharacter.Strike.OrdinaryFallBraked", VC_STRIKE_FLAGS)
bool FVCStrike_OrdinaryFallBraked::RunTest(const FString& Parameters)
{
	using namespace VCStrikeFlightHelpers;
	VCTesting::FPlayWorld W(TEXT("VCStrikeOrdinaryFallWorld"), /*bDestroyActorsFirst=*/true);
	AVCNPCCharacterBase* Attacker = SpawnAttacker(W.World);
	AStaticMeshActor* Floor = SpawnFloor(W.World);
	// High above the floor: the fall lasts the frames read.
	AVCNPCCharacterBase* Ledge = SpawnCombatant(W.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0.0, 0.0, 3000.0));
	AVCNPCCharacterBase* Launched = SpawnCombatant(W.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0.0, 3000.0, 150.0));
	AVCNPCCharacterBase* Ended = SpawnCombatant(W.World, CGFGameplayTags::Faction_Monster, 100.f, 0.f, 0.f, FVector(0.0, -3000.0, 150.0));
	if (!Attacker || !TestNotNull(TEXT("The floor"), Floor) || !Ledge || !Launched || !Ended) { AddError(TEXT("Spawn failed")); return false; }
	for (ACharacter* Character : { static_cast<ACharacter*>(Ledge), static_cast<ACharacter*>(Launched), static_cast<ACharacter*>(Ended) })
	{
		NoWind(Character);
	}
	Step(W.World, 30);

	// Off a ledge with level speed: braked as before (BrakingFriction times BrakingFrictionFactor of the level speed a second).
	UCharacterMovementComponent* LedgeMove = Ledge->GetCharacterMovement();
	LedgeMove->SetMovementMode(MOVE_Falling);
	LedgeMove->Velocity = FVector(600.0, 0.0, 0.0);
	const double Braked = 1.0 - static_cast<double>(LedgeMove->BrakingFriction * LedgeMove->BrakingFrictionFactor) * Dt;
	Step(W.World, 1);
	TestTrue(TEXT("The ledge's fall: falling"), LedgeMove->IsFalling());
	TestFalse(TEXT("and no strike's flight"), Cast<UVCMovementComponent>(LedgeMove)->IsInStrikeFlight());
	TestEqual(TEXT("A fall off a ledge is braked a frame's worth"), LedgeMove->Velocity.X, 600.0 * Braked, 1.0);

	// A launch that is not a strike's (a jump pad, an ability): braked as before.
	UCharacterMovementComponent* LaunchedMove = Launched->GetCharacterMovement();
	Launched->LaunchCharacter(FVector(600.0, 0.0, 300.0), true, true);
	// One movement tick of a frame (the brain of an NPC at rest slows its movement's ticks; a strike's push wakes it, this does not).
	TickMovement(Launched);
	TestFalse(TEXT("Another launch is no strike's flight"), Cast<UVCMovementComponent>(LaunchedMove)->IsInStrikeFlight());
	TestEqual(TEXT("and is braked a frame's worth"), LaunchedMove->Velocity.X, 600.0 * Braked, 1.0);

	// A strike's flight that ends without a landing: the water, the movement off. Each ends it.
	UVCMovementComponent* EndedMove = Cast<UVCMovementComponent>(Ended->GetCharacterMovement());
	TestTrue(TEXT("Pushed"), UCGFCombatStatics::StrikeActor(Ended, MakeStrike(Attacker, 0.f, FVector(600.0, 0.0, 300.0))).bPushed);
	Step(W.World, 1);
	TestTrue(TEXT("In a strike's flight"), EndedMove->IsInStrikeFlight());
	EndedMove->SetMovementMode(MOVE_Swimming);
	TestFalse(TEXT("Into the water: the flight is over"), EndedMove->IsInStrikeFlight());
	EndedMove->SetMovementMode(MOVE_Falling);
	TestFalse(TEXT("and a fall after it is no strike's flight"), EndedMove->IsInStrikeFlight());
	TestTrue(TEXT("Pushed again"), UCGFCombatStatics::StrikeActor(Ended, MakeStrike(Attacker, 0.f, FVector(600.0, 0.0, 300.0))).bPushed);
	Step(W.World, 1);
	TestTrue(TEXT("In a strike's flight again"), EndedMove->IsInStrikeFlight());
	EndedMove->DisableMovement();
	TestFalse(TEXT("The movement off: the flight is over"), EndedMove->IsInStrikeFlight());

	// After a strike's flight landed, an ordinary fall is braked again.
	EndedMove->SetMovementMode(MOVE_Walking);
	TestTrue(TEXT("Pushed a third time"), UCGFCombatStatics::StrikeActor(Ended, MakeStrike(Attacker, 0.f, FVector(300.0, 0.0, 200.0))).bPushed);
	const FFlight Landed = WatchFlight(W.World, Ended, Ended->GetActorLocation());
	TestTrue(TEXT("It landed"), Landed.AirFrames > 0);
	EndedMove->SetMovementMode(MOVE_Falling);
	EndedMove->Velocity = FVector(600.0, 0.0, 0.0);
	TickMovement(Ended);
	TestEqual(TEXT("A fall after the landed flight is braked a frame's worth"), EndedMove->Velocity.X, 600.0 * Braked, 1.0);
	return true;
}

#endif // WITH_AUTOMATION_TESTS
