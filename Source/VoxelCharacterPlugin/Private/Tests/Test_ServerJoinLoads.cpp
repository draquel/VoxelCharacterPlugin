// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/VCActionAnimSet.h"
#include "Animation/VCAppearanceComponent.h"
#include "Animation/VCCharacterAppearance.h"
#include "Animation/VCServerJoinLoads.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/VCSettings.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Character.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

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
	// asset, nothing the project changes); the old path loads it on purpose. Any count: none when it is in memory already.
	AddExpectedError(TEXT("AnimBlueprintExtension_SequencerMixerTarget"), EAutomationExpectedErrorFlags::Contains, 0);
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

#endif // WITH_DEV_AUTOMATION_TESTS
