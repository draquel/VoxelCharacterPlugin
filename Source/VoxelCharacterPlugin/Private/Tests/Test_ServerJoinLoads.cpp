// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

// Editor builds only: the tests count a load's packages with FCoreUObjectDelegates::OnEndLoadPackage, which the engine
// declares only WITH_EDITOR (an editor binary's loader, the one these tests describe); a Development game has the
// automation tests and not the delegate, and failed to compile here (the first cooked build, 2026-12-04).
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Animation/VCActionAnimSet.h"
#include "Animation/VCAppearanceComponent.h"
#include "Animation/VCCharacterAppearance.h"
#include "Animation/VCServerJoinLoads.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/VCSettings.h"
#include "Animation/AnimInstance.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Character.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "TimerManager.h"

// ---------------------------------------------------------------------------
// What a player's join loads on a dedicated server, loaded ahead (G321, UVCServerJoinLoads):
// - The assets a join loads, gathered from the settings and the game mode: each once, no null.
// - Only a world that draws nothing (a dedicated server's) loads ahead on its own; a standalone world, a listen server and
//   a client do not, and dress as before.
// - On a world that draws nothing: after the loads ahead the player's action sets are in memory, the MetaHuman's parts
//   class (BP_Kellan: its face, grooms and outfit) is let go, and dressing the character in Kellan asks for no parts class,
//   loads no package and wears the parts class's own body mesh. With vc.Server.LoadAhead 0 (the old path, dev's) the same
//   dressing asks for the parts class and loads it with its parts (when not in memory yet): the red side.
// The frame's length is the server process's own (Scripts/qa/server_process.py, the join's frame).
//
// What a player's first spawn or first sight loads on a world that draws, loaded ahead (G330, the same subsystem):
// - What an appearance's dressing loads there (its body, its parts class kept whole, its anim class), against the body
//   alone on a world that draws nothing; the locomotion AnimBP vc.Anim.Locomotion names.
// - A world that draws loads ahead as it begins play: after the loads the action sets, the MetaHuman's parts class and the
//   locomotion AnimBP are held, and the first spawn's loads (the action sets, the dressing in Kellan with its parts, the
//   locomotion class) load no package. Red on dev's code: nothing was loaded ahead where a world draws.
// - With vc.Spawn.LoadAhead 0 nothing is loaded ahead there and the dressing asks for the parts class, as on dev.
// - A client starts nothing at its begin play: the tick after its first dressing (its own pawn's frame loads the same
//   synchronously, and loads in flight lengthened it). Red when a client starts at its begin play.
// The frames are the processes' own (Scripts/qa/server_process.py's client, Scripts/qa/spawn_frames.py).
// ---------------------------------------------------------------------------

#define VC_SERVERJOIN_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

namespace VCServerJoinLoadsTest
{
	const TCHAR* KellanPath = TEXT("/Game/CharacterAnimation/Appearances/DA_VCAppearance_Kellan.DA_VCAppearance_Kellan");
	const TCHAR* KellanPartsPackage = TEXT("/Game/GameAnimationSample/MetaHumans/Kellan/BP_Kellan");
	const TCHAR* KellanBody = TEXT("/Game/GameAnimationSample/MetaHumans/Kellan/Male/Medium/NormalWeight/Body/m_med_nrw_body.m_med_nrw_body");

	/**
	 * Counts the packages that end loading while it lives (every package of an outermost load). An editor binary loads a
	 * package asked for synchronously as an async request it flushes, so bSynchronous is not what tells it apart: inside a
	 * synchronous call every package that ends loading was waited for.
	 */
	struct FSyncLoadCounter
	{
		int32 Packages = 0;
		FDelegateHandle Handle;
		FSyncLoadCounter()
		{
			Handle = FCoreUObjectDelegates::OnEndLoadPackage.AddLambda([this](const FEndLoadPackageContext& Context)
			{
				if (Context.RecursiveDepth == 0)
				{
					Packages += Context.LoadedPackages.Num();
				}
			});
		}
		~FSyncLoadCounter() { FCoreUObjectDelegates::OnEndLoadPackage.Remove(Handle); }
	};

	bool IsPackageInMemory(const TCHAR* Name)
	{
		return FindObject<UPackage>(nullptr, Name) != nullptr;
	}

	void SetLoadAhead(int32 Value)
	{
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("vc.Server.LoadAhead")))
		{
			Var->Set(Value, ECVF_SetByCode);
		}
	}

	void SetSpawnLoadAhead(int32 Value)
	{
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("vc.Spawn.LoadAhead")))
		{
			Var->Set(Value, ECVF_SetByCode);
		}
	}

	const TCHAR* KellanPartsClass = TEXT("/Game/GameAnimationSample/MetaHumans/Kellan/BP_Kellan.BP_Kellan_C");

	/**
	 * A transient game world, its actors initialized for play but play not begun (a character in it needs no BeginPlay
	 * here), destroyed with it.
	 */
	struct FTestWorld
	{
		UWorld* World = nullptr;
		explicit FTestWorld(const TCHAR* Name)
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, Name);
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}
		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
		FTestWorld(const FTestWorld&) = delete;
		FTestWorld& operator=(const FTestWorld&) = delete;
	};

	/** The state the latent steps share. */
	struct FState
	{
		TUniquePtr<FTestWorld> Play;
		TWeakObjectPtr<UVCServerJoinLoads> Loads;
		double Deadline = 0.0;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCServerJoinLoads_GatherJoinAssets, "VoxelCharacter.ServerJoinLoads.GatherJoinAssets", VC_SERVERJOIN_FLAGS)
bool FVCServerJoinLoads_GatherJoinAssets::RunTest(const FString& Parameters)
{
	const TSoftObjectPtr<UVCActionAnimSet> SetA(FSoftObjectPath(TEXT("/Game/A/DA_SetA.DA_SetA")));
	const TSoftObjectPtr<UVCActionAnimSet> SetB(FSoftObjectPath(TEXT("/Game/A/DA_SetB.DA_SetB")));
	const TSoftObjectPtr<UVCCharacterAppearance> Look(FSoftObjectPath(TEXT("/Game/A/DA_Look.DA_Look")));
	const TArray<TSoftObjectPtr<UVCActionAnimSet>> Sets = { SetA, TSoftObjectPtr<UVCActionAnimSet>(), SetB, SetA };
	const TArray<TSoftObjectPtr<UVCCharacterAppearance>> Looks = { Look, TSoftObjectPtr<UVCCharacterAppearance>(), Look };
	const TArray<FSoftObjectPath> Paths = UVCServerJoinLoads::GatherJoinAssets(Sets, Looks);
	TestEqual(TEXT("Each asset once, no null"), Paths.Num(), 3);
	TestTrue(TEXT("The sets first, in order, then the appearances"), Paths.Num() == 3 && Paths[0] == SetA.ToSoftObjectPath()
		&& Paths[1] == SetB.ToSoftObjectPath() && Paths[2] == Look.ToSoftObjectPath());
	TestEqual(TEXT("Nothing named, nothing to load"), UVCServerJoinLoads::GatherJoinAssets({}, {}).Num(), 0);

	// The project's own: the settings name Kellan for the smooth worlds and the low-poly body for the block worlds and by
	// default, so a block world loads no MetaHuman ahead, a smooth one Kellan's, and a world whose mode is unknown both
	const TSoftObjectPtr<UVCCharacterAppearance> Kellan{FSoftObjectPath(VCServerJoinLoadsTest::KellanPath)};
	const TArray<TSoftObjectPtr<UVCCharacterAppearance>> Unknown = UVCServerJoinLoads::NamedAppearances(nullptr, false, EMeshingMode::Cubic);
	TestTrue(TEXT("A world of unknown meshing: Kellan among them"), Unknown.Contains(Kellan));
	TestTrue(TEXT("Dual Contouring: Kellan"), UVCServerJoinLoads::NamedAppearances(nullptr, true, EMeshingMode::DualContouring).Contains(Kellan));
	TestFalse(TEXT("A block world: no Kellan"), UVCServerJoinLoads::NamedAppearances(nullptr, true, EMeshingMode::Cubic).Contains(Kellan));
	TestFalse(TEXT("No null among them"), Unknown.ContainsByPredicate([](const TSoftObjectPtr<UVCCharacterAppearance>& Each) { return Each.IsNull(); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCServerJoinLoads_OnlyWhereNothingDraws, "VoxelCharacter.ServerJoinLoads.OnlyWhereNothingDraws", VC_SERVERJOIN_FLAGS)
bool FVCServerJoinLoads_OnlyWhereNothingDraws::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("No world draws"), UVCServerJoinLoads::IsDrawlessWorld(nullptr));
	VCServerJoinLoadsTest::FTestWorld Play(TEXT("VCServerJoinStandalone"));
	UVCServerJoinLoads* Loads = Play.World ? Play.World->GetSubsystem<UVCServerJoinLoads>() : nullptr;
	if (!TestNotNull(TEXT("A game world has the join loads"), Loads))
	{
		return false;
	}
	TestFalse(TEXT("A standalone world draws"), UVCServerJoinLoads::IsDrawlessWorld(Play.World));
	Loads->OnWorldBeginPlay(*Play.World); // what the world's start runs
	TestTrue(TEXT("It loaded nothing ahead on its own"), Loads->AreLoadsDone() && Loads->GetServerBodyCount() == 0);
	UVCCharacterAppearance* Kellan = LoadObject<UVCCharacterAppearance>(nullptr, VCServerJoinLoadsTest::KellanPath);
	TestNull(TEXT("It gives no body read ahead"), Kellan ? Loads->FindServerBody(Kellan) : nullptr);
	Loads->SetDrawlessForTesting(true);
	TestTrue(TEXT("Marked, it draws nothing"), UVCServerJoinLoads::IsDrawlessWorld(Play.World));
	return true;
}

/**
 * The real join's loads on a world that draws nothing, with the project's content: the old path loads the MetaHuman's parts
 * class at the dressing, the loads ahead leave nothing for it to load.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCServerJoinLoads_DressesWithoutLoading, "VoxelCharacter.ServerJoinLoads.DressesWithoutLoading", VC_SERVERJOIN_FLAGS)
bool FVCServerJoinLoads_DressesWithoutLoading::RunTest(const FString& Parameters)
{
	using namespace VCServerJoinLoadsTest;
	if (!LoadObject<UVCCharacterAppearance>(nullptr, KellanPath))
	{
		AddWarning(TEXT("No DA_VCAppearance_Kellan (Scripts/setup_character_appearances.py builds it; the content packs' junctions): skipped"));
		return true;
	}
	TSharedRef<FState> State = MakeShared<FState>();
	State->Play = MakeUnique<FTestWorld>(TEXT("VCServerJoinDrawless"));
	UVCServerJoinLoads* Loads = State->Play->World ? State->Play->World->GetSubsystem<UVCServerJoinLoads>() : nullptr;
	if (!TestNotNull(TEXT("The join loads"), Loads))
	{
		return false;
	}
	Loads->SetDrawlessForTesting(true);
	State->Loads = Loads;

	// Dresses a character in Kellan in the drawless world; returns the packages loaded synchronously by the dressing
	const bool bPartsWereOut = !IsPackageInMemory(KellanPartsPackage);
	auto Dress = [this, State, bPartsWereOut](const TCHAR* What, bool bExpectLoads)
	{
		ACharacter* Character = State->Play->World->SpawnActor<ACharacter>();
		UVCAppearanceComponent* Appearance = Character ? NewObject<UVCAppearanceComponent>(Character, TEXT("Appearance")) : nullptr;
		if (!TestNotNull(FString::Printf(TEXT("%s: a character"), What), Appearance))
		{
			return;
		}
		Appearance->RegisterComponent();
		const UVCCharacterAppearance* Kellan = LoadObject<UVCCharacterAppearance>(nullptr, KellanPath);
		int32 Packages = 0;
		const int32 RequestsBefore = UVCAppearanceComponent::GetPartsClassRequests();
		{
			FSyncLoadCounter Counter;
			TestTrue(FString::Printf(TEXT("%s: dressed"), What), Appearance->ApplyAppearance(Kellan));
			Packages = Counter.Packages;
		}
		const int32 Requests = UVCAppearanceComponent::GetPartsClassRequests() - RequestsBefore;
		AddInfo(FString::Printf(TEXT("%s: the dressing asked for the parts class %d time(s) and loaded %d packages"), What, Requests, Packages));
		if (bExpectLoads)
		{
			TestEqual(FString::Printf(TEXT("%s: the dressing asks for the parts class"), What), Requests, 1);
			if (bPartsWereOut)
			{
				TestTrue(FString::Printf(TEXT("%s: and loads it with its parts"), What), Packages > 0);
			}
		}
		else
		{
			TestEqual(FString::Printf(TEXT("%s: the dressing asks for no parts class"), What), Requests, 0);
			TestEqual(FString::Printf(TEXT("%s: the dressing loads nothing"), What), Packages, 0);
		}
		const USkeletalMesh* Body = Character->GetMesh()->GetSkeletalMeshAsset();
		TestEqual(FString::Printf(TEXT("%s: the body is the parts class's Body component's mesh"), What),
			Body ? Body->GetPathName() : FString(), FString(KellanBody));
		TestNull(FString::Printf(TEXT("%s: no parts spawned"), What), Appearance->GetPartsActor());
		Character->Destroy();
	};

	// 1. The old path (vc.Server.LoadAhead 0, dev's): the dressing asks for the parts class, and loads it with its parts when
	// it is not in memory yet (an editor keeps an asset it loaded, so a test run after one that loaded it counts no load).
	// The Game Animation Sample's face AnimBP logs one error as it loads (its Sequencer mixer extension, G308: a pack
	// asset, nothing the project changes); the old path loads it on purpose. Expected only when BP_Kellan is not in memory
	// yet (an expected error's count of 0 means at least once; a test before this one may have loaded it, G330's).
	if (bPartsWereOut)
	{
		AddExpectedError(TEXT("AnimBlueprintExtension_SequencerMixerTarget"), EAutomationExpectedErrorFlags::Contains, 0);
	}
	SetLoadAhead(0);
	if (!bPartsWereOut)
	{
		AddInfo(TEXT("BP_Kellan is already in memory: the old path's dressing is checked for its request alone"));
	}
	Dress(TEXT("vc.Server.LoadAhead 0"), true);
	SetLoadAhead(1);

	// 2. The loads ahead, then the same dressing.
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("The loads ahead start"), Loads->StartLoadsAhead());
	State->Deadline = FPlatformTime::Seconds() + 180.0;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		if (!State->Loads.IsValid())
		{
			AddError(TEXT("The world went"));
			return true;
		}
		if (!State->Loads->AreLoadsDone())
		{
			if (FPlatformTime::Seconds() > State->Deadline)
			{
				AddError(TEXT("The loads ahead did not end in 180 s"));
				return true;
			}
			return false;
		}
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Dress]()
	{
		if (!State->Loads.IsValid() || !State->Loads->AreLoadsDone())
		{
			State->Play.Reset();
			return true;
		}
		TestEqual(TEXT("One body read from a parts class (Kellan's)"), State->Loads->GetServerBodyCount(), 1);
		for (const TSoftObjectPtr<UVCActionAnimSet>& Set : UVCSettings::Get().PlayerActionAnimSets)
		{
			TestNotNull(*FString::Printf(TEXT("The action set %s is in memory"), *Set.GetAssetName()), Set.Get());
		}
		// (A dedicated server process collects the parts class once let go; an editor keeps the assets it loaded, so that is
		// the server process's to show: Scripts/qa/server_process.py, its memory.)
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		TestTrue(TEXT("The body stays"), FindObject<USkeletalMesh>(nullptr, KellanBody) != nullptr);
		Dress(TEXT("vc.Server.LoadAhead 1"), false);
		State->Play.Reset();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCServerJoinLoads_GatherSpawnAssets, "VoxelCharacter.ServerJoinLoads.GatherSpawnAssets", VC_SERVERJOIN_FLAGS)
bool FVCServerJoinLoads_GatherSpawnAssets::RunTest(const FString& Parameters)
{
	using namespace VCServerJoinLoadsTest;
	const FSoftObjectPath Body(TEXT("/Game/A/SK_Body.SK_Body"));
	const FSoftObjectPath Parts(TEXT("/Game/A/BP_Parts.BP_Parts_C"));
	const FSoftObjectPath Anim(TEXT("/Game/A/ABP_Body.ABP_Body_C"));
	UVCCharacterAppearance* Look = NewObject<UVCCharacterAppearance>(GetTransientPackage());
	Look->BodyMesh = TSoftObjectPtr<USkeletalMesh>(Body);
	Look->PartsActorClass = TSoftClassPtr<AActor>(Parts);
	Look->AnimClass = TSoftClassPtr<UAnimInstance>(Anim);
	UVCCharacterAppearance* PartsOnly = NewObject<UVCCharacterAppearance>(GetTransientPackage());
	PartsOnly->PartsActorClass = TSoftClassPtr<AActor>(Parts);

	// A world that draws nothing: the body alone, as G321 left it
	TestTrue(TEXT("Drawless, a named body: the body alone"), UVCServerJoinLoads::AppearanceAssets(*Look, false, true) == TArray<FSoftObjectPath>{ Body });
	TestTrue(TEXT("Drawless, no named body: the parts class to read it from"), UVCServerJoinLoads::AppearanceAssets(*PartsOnly, false, true) == TArray<FSoftObjectPath>{ Parts });

	// A world that draws: the dressing's every load
	TestTrue(TEXT("Draws: the body, the parts class and the anim class"), UVCServerJoinLoads::AppearanceAssets(*Look, true, true) == TArray<FSoftObjectPath>({ Body, Parts, Anim }));
	TestTrue(TEXT("Draws, the Blueprint's own locomotion: no anim class"), UVCServerJoinLoads::AppearanceAssets(*Look, true, false) == TArray<FSoftObjectPath>({ Body, Parts }));
	TestTrue(TEXT("Draws, no named body: the parts class"), UVCServerJoinLoads::AppearanceAssets(*PartsOnly, true, true) == TArray<FSoftObjectPath>{ Parts });

	// The locomotion AnimBP the switch names
	const UVCSettings& Settings = UVCSettings::Get();
	TestTrue(TEXT("vc.Anim.Locomotion 0: nothing to load"), UVCServerJoinLoads::LocomotionAnimClass(0).IsNull());
	TestEqual(TEXT("vc.Anim.Locomotion 1: the motion-matching class"), UVCServerJoinLoads::LocomotionAnimClass(1).ToSoftObjectPath(), Settings.PlayerLocomotionAnimClass.ToSoftObjectPath());
	TestEqual(TEXT("vc.Anim.Locomotion 2: the state machine's class"), UVCServerJoinLoads::LocomotionAnimClass(2).ToSoftObjectPath(), Settings.PlayerStateMachineAnimClass.ToSoftObjectPath());

	// The project's own: Kellan names no body, so a server reads it from BP_Kellan; a machine that draws keeps BP_Kellan
	if (const UVCCharacterAppearance* Kellan = LoadObject<UVCCharacterAppearance>(nullptr, KellanPath))
	{
		const FSoftObjectPath KellanClass(KellanPartsClass);
		TestTrue(TEXT("Kellan, drawless: BP_Kellan alone (its body is read from it)"), UVCServerJoinLoads::AppearanceAssets(*Kellan, false, true) == TArray<FSoftObjectPath>{ KellanClass });
		TestTrue(TEXT("Kellan, where it draws: BP_Kellan among its loads"), UVCServerJoinLoads::AppearanceAssets(*Kellan, true, true).Contains(KellanClass));
	}
	else
	{
		AddWarning(TEXT("No DA_VCAppearance_Kellan (Scripts/setup_character_appearances.py builds it): its part skipped"));
	}
	// A block world's players are not given Kellan, so a block world loads none of it ahead
	const TSoftObjectPtr<UVCCharacterAppearance> KellanPtr{FSoftObjectPath(KellanPath)};
	TestFalse(TEXT("A block world: no Kellan named"), UVCServerJoinLoads::NamedAppearances(nullptr, true, EMeshingMode::Cubic).Contains(KellanPtr));
	TestTrue(TEXT("Marching Cubes: Kellan named"), UVCServerJoinLoads::NamedAppearances(nullptr, true, EMeshingMode::MarchingCubes).Contains(KellanPtr));
	return true;
}

/**
 * A world that draws, with the project's content: its loads ahead hold what the first spawn loads, and the spawn's loads
 * (the action sets, the dressing in Kellan with its parts spawned, the locomotion AnimBP) then load no package.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCServerJoinLoads_DrawnSpawnLoadsNothing, "VoxelCharacter.ServerJoinLoads.DrawnSpawnLoadsNothing", VC_SERVERJOIN_FLAGS)
bool FVCServerJoinLoads_DrawnSpawnLoadsNothing::RunTest(const FString& Parameters)
{
	using namespace VCServerJoinLoadsTest;
	if (!LoadObject<UVCCharacterAppearance>(nullptr, KellanPath))
	{
		AddWarning(TEXT("No DA_VCAppearance_Kellan (Scripts/setup_character_appearances.py builds it; the content packs' junctions): skipped"));
		return true;
	}
	TSharedRef<FState> State = MakeShared<FState>();
	State->Play = MakeUnique<FTestWorld>(TEXT("VCSpawnLoadsDrawn"));
	UVCServerJoinLoads* Loads = State->Play->World ? State->Play->World->GetSubsystem<UVCServerJoinLoads>() : nullptr;
	if (!TestNotNull(TEXT("The loads"), Loads))
	{
		return false;
	}
	TestFalse(TEXT("A standalone world draws"), UVCServerJoinLoads::IsDrawlessWorld(State->Play->World));
	State->Loads = Loads;
	// The face AnimBP's load logs one error (its Sequencer mixer extension, G308: a pack asset): expected when BP_Kellan is
	// not in memory yet (a count of 0 means at least once)
	if (!IsPackageInMemory(KellanPartsPackage))
	{
		AddExpectedError(TEXT("AnimBlueprintExtension_SequencerMixerTarget"), EAutomationExpectedErrorFlags::Contains, 0);
	}
	SetSpawnLoadAhead(1);
	Loads->SetDrawnLoadsInTestsForTesting(true);
	Loads->OnWorldBeginPlay(*State->Play->World); // what the world's start runs
	State->Deadline = FPlatformTime::Seconds() + 180.0;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		if (!State->Loads.IsValid())
		{
			AddError(TEXT("The world went"));
			return true;
		}
		if (!State->Loads->AreLoadsDone())
		{
			if (FPlatformTime::Seconds() > State->Deadline)
			{
				AddError(TEXT("The loads ahead did not end in 180 s"));
				return true;
			}
			return false;
		}
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		UVCServerJoinLoads* Loads = State->Loads.Get();
		if (!Loads || !Loads->AreLoadsDone())
		{
			State->Play.Reset();
			return true;
		}
		const UVCSettings& Settings = UVCSettings::Get();
		for (const TSoftObjectPtr<UVCActionAnimSet>& Set : Settings.PlayerActionAnimSets)
		{
			TestTrue(*FString::Printf(TEXT("The action set %s is held"), *Set.GetAssetName()), Loads->IsHeld(Set.ToSoftObjectPath()));
		}
		TestTrue(TEXT("Kellan's parts class is held, whole"), Loads->IsHeld(FSoftObjectPath(KellanPartsClass)));
		TestEqual(TEXT("No body read from a parts class (that is a server's)"), Loads->GetServerBodyCount(), 0);
		const IConsoleVariable* LocomotionVar = IConsoleManager::Get().FindConsoleVariable(TEXT("vc.Anim.Locomotion"));
		const TSoftClassPtr<UAnimInstance> Locomotion = UVCServerJoinLoads::LocomotionAnimClass(LocomotionVar ? LocomotionVar->GetInt() : 0);
		if (!Locomotion.IsNull())
		{
			TestTrue(TEXT("The locomotion AnimBP is held"), Loads->IsHeld(Locomotion.ToSoftObjectPath()));
		}

		// The first spawn's loads: the pawn's BeginPlay's action sets, its locomotion class, its dressing in Kellan
		int32 Packages = 0;
		{
			FSyncLoadCounter Counter;
			for (const TSoftObjectPtr<UVCActionAnimSet>& Set : Settings.PlayerActionAnimSets)
			{
				TestNotNull(*FString::Printf(TEXT("The action set %s"), *Set.GetAssetName()), Set.LoadSynchronous());
			}
			if (!Locomotion.IsNull())
			{
				TestNotNull(TEXT("The locomotion AnimBP"), Locomotion.LoadSynchronous());
			}
			Packages = Counter.Packages;
		}
		TestEqual(TEXT("The action sets and the locomotion AnimBP load nothing"), Packages, 0);

		ACharacter* Character = State->Play->World->SpawnActor<ACharacter>();
		UVCAppearanceComponent* Appearance = Character ? NewObject<UVCAppearanceComponent>(Character, TEXT("Appearance")) : nullptr;
		if (TestNotNull(TEXT("A character"), Appearance))
		{
			Appearance->RegisterComponent();
			const UVCCharacterAppearance* Kellan = LoadObject<UVCCharacterAppearance>(nullptr, KellanPath);
			const int32 RequestsBefore = UVCAppearanceComponent::GetPartsClassRequests();
			{
				FSyncLoadCounter Counter;
				TestTrue(TEXT("Dressed in Kellan"), Appearance->ApplyAppearance(Kellan));
				Packages = Counter.Packages;
			}
			AddInfo(FString::Printf(TEXT("The dressing loaded %d packages"), Packages));
			TestEqual(TEXT("The dressing asks for the parts class, as before"), UVCAppearanceComponent::GetPartsClassRequests() - RequestsBefore, 1);
			TestEqual(TEXT("The dressing loads nothing"), Packages, 0);
			const AActor* PartsActor = Appearance->GetPartsActor();
			TestTrue(TEXT("Its parts are spawned (a world that draws)"), PartsActor && PartsActor->GetClass()->GetPathName() == FString(KellanPartsClass));
			const USkeletalMesh* Body = Character->GetMesh()->GetSkeletalMeshAsset();
			TestEqual(TEXT("The body is the parts' Body component's mesh"), Body ? Body->GetPathName() : FString(), FString(KellanBody));
			Character->Destroy();
		}
		State->Play.Reset();
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCServerJoinLoads_DrawnOffIsDev, "VoxelCharacter.ServerJoinLoads.DrawnOffIsDev", VC_SERVERJOIN_FLAGS)
bool FVCServerJoinLoads_DrawnOffIsDev::RunTest(const FString& Parameters)
{
	using namespace VCServerJoinLoadsTest;
	VCServerJoinLoadsTest::FTestWorld Play(TEXT("VCSpawnLoadsOff"));
	UVCServerJoinLoads* Loads = Play.World ? Play.World->GetSubsystem<UVCServerJoinLoads>() : nullptr;
	if (!TestNotNull(TEXT("The loads"), Loads))
	{
		return false;
	}
	SetSpawnLoadAhead(0);
	Loads->SetDrawnLoadsInTestsForTesting(true);
	Loads->OnWorldBeginPlay(*Play.World);
	SetSpawnLoadAhead(1);
	TestTrue(TEXT("vc.Spawn.LoadAhead 0: nothing loading"), Loads->AreLoadsDone());
	for (const TSoftObjectPtr<UVCActionAnimSet>& Set : UVCSettings::Get().PlayerActionAnimSets)
	{
		TestFalse(*FString::Printf(TEXT("The action set %s is not held"), *Set.GetAssetName()), Loads->IsHeld(Set.ToSoftObjectPath()));
	}
	TestFalse(TEXT("Kellan's parts class is not held"), Loads->IsHeld(FSoftObjectPath(KellanPartsClass)));
	TestFalse(TEXT("It starts no second time"), Loads->StartLoadsAhead());

	// Under automation tests a world that draws does not load ahead unless a test asks (as the locomotion AnimBP is not
	// loaded there either): the suite's worlds load as before
	VCServerJoinLoadsTest::FTestWorld Other(TEXT("VCSpawnLoadsUnderTests"));
	UVCServerJoinLoads* OtherLoads = Other.World ? Other.World->GetSubsystem<UVCServerJoinLoads>() : nullptr;
	if (TestNotNull(TEXT("The other world's loads"), OtherLoads))
	{
		OtherLoads->OnWorldBeginPlay(*Other.World);
		TestTrue(TEXT("A test's world that draws loads nothing ahead on its own"), OtherLoads->AreLoadsDone()
			&& !OtherLoads->IsHeld(FSoftObjectPath(KellanPartsClass)));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCServerJoinLoads_ClientLoadsAfterDressing, "VoxelCharacter.ServerJoinLoads.ClientLoadsAfterDressing", VC_SERVERJOIN_FLAGS)
bool FVCServerJoinLoads_ClientLoadsAfterDressing::RunTest(const FString& Parameters)
{
	using namespace VCServerJoinLoadsTest;
	VCServerJoinLoadsTest::FTestWorld Play(TEXT("VCSpawnLoadsClient"));
	UVCServerJoinLoads* Loads = Play.World ? Play.World->GetSubsystem<UVCServerJoinLoads>() : nullptr;
	if (!TestNotNull(TEXT("The loads"), Loads))
	{
		return false;
	}
	// A client's world: nothing starts at its begin play (its own pawn, a few frames later, loads the same synchronously)
	SetSpawnLoadAhead(1);
	Loads->SetClientForTesting(true);
	Loads->SetDrawnLoadsInTestsForTesting(true);
	Loads->OnWorldBeginPlay(*Play.World);
	TestFalse(TEXT("A client starts nothing at its begin play"), Loads->HasStarted());
	TestTrue(TEXT("It waits for its first dressing"), Loads->IsWaitingForDressing());

	// The first dressing schedules the start for the next tick, not inside the dressing's frame
	Loads->NotifyDressed();
	TestFalse(TEXT("Nothing starts inside the dressing's frame"), Loads->HasStarted());
	TestFalse(TEXT("It waits no longer"), Loads->IsWaitingForDressing());
	Play.World->GetTimerManager().Tick(0.016f);
	TestTrue(TEXT("The loads ahead start on the next tick"), Loads->HasStarted());
	Loads->NotifyDressed();
	TestFalse(TEXT("A later dressing starts nothing again"), Loads->StartLoadsAhead());

	// A standalone game's world (its pawn dressed inside the map's load) does not wait; with vc.Spawn.LoadAhead 0 a client
	// does not wait either (the old path: nothing ahead)
	VCServerJoinLoadsTest::FTestWorld Off(TEXT("VCSpawnLoadsClientOff"));
	UVCServerJoinLoads* OffLoads = Off.World ? Off.World->GetSubsystem<UVCServerJoinLoads>() : nullptr;
	if (TestNotNull(TEXT("The second world's loads"), OffLoads))
	{
		SetSpawnLoadAhead(0);
		OffLoads->SetClientForTesting(true);
		OffLoads->SetDrawnLoadsInTestsForTesting(true);
		OffLoads->OnWorldBeginPlay(*Off.World);
		SetSpawnLoadAhead(1);
		TestFalse(TEXT("vc.Spawn.LoadAhead 0: a client does not wait"), OffLoads->IsWaitingForDressing());
		TestTrue(TEXT("vc.Spawn.LoadAhead 0: nothing loading"), OffLoads->AreLoadsDone());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
