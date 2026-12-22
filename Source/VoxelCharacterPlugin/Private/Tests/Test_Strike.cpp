// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Testing/VCTestWorld.h"

#if WITH_AUTOMATION_TESTS

#include "Tests/VCStrikeTestActors.h"
#include "Utilities/CGFCombatStatics.h"
#include "Tags/CGFGameplayTags.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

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

#endif // WITH_AUTOMATION_TESTS
