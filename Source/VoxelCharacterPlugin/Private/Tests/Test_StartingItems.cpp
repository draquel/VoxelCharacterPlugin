// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Core/VCGameModeBase.h"

#define VC_STARTING_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

// ---------------------------------------------------------------------------
// vc.StartingItems' text (G406): "Name:Count+Name:Count", a missing count 1; a bad entry is skipped with a Warning.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_Parse, "VoxelCharacter.StartingItems.ParseText", VC_STARTING_FLAGS)
bool FVCStartingItems_Parse::RunTest(const FString& Parameters)
{
	TArray<FVCStartingItem> Items = AVCGameModeBase::ParseStartingItems(TEXT("ID_Tool_Torch:3"));
	if (TestEqual(TEXT("One entry"), Items.Num(), 1))
	{
		TestEqual(TEXT("The torch"), Items[0].ItemName, FName(TEXT("ID_Tool_Torch")));
		TestEqual(TEXT("Three of it"), Items[0].Count, 3);
	}

	Items = AVCGameModeBase::ParseStartingItems(TEXT("A:2+B"));
	if (TestEqual(TEXT("Two entries"), Items.Num(), 2))
	{
		TestTrue(TEXT("A 2"), Items[0].ItemName == FName(TEXT("A")) && Items[0].Count == 2);
		TestTrue(TEXT("B 1 (no count)"), Items[1].ItemName == FName(TEXT("B")) && Items[1].Count == 1);
	}

	AddExpectedMessage(TEXT("vc.StartingItems"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 3);
	TestEqual(TEXT("A count of 0: none"), AVCGameModeBase::ParseStartingItems(TEXT("A:0")).Num(), 0);
	TestEqual(TEXT("No name: none"), AVCGameModeBase::ParseStartingItems(TEXT(":3")).Num(), 0);
	TestEqual(TEXT("A count that is not a number: none"), AVCGameModeBase::ParseStartingItems(TEXT("A:x")).Num(), 0);
	TestEqual(TEXT("Empty: none"), AVCGameModeBase::ParseStartingItems(TEXT("")).Num(), 0);
	return true;
}

#if WITH_INVENTORY_PLUGIN

#include "AIController.h"
#include "Components/InventoryComponent.h"
#include "Core/VCCharacterBase.h"
#include "Core/VCPlayerState.h"
#include "Data/ItemDefinition.h"
#include "Subsystems/ItemDatabaseSubsystem.h"
#include "Testing/CGFTestGameInstance.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#if WITH_EQUIPMENT_PLUGIN
#include "Components/EquipmentManagerComponent.h"
#endif

// ---------------------------------------------------------------------------
// The game mode's starting items (G406) on a player: a game instance's world that has begun play, standalone (the
// server), with an AVCGameModeBase as its game mode and the item database. A player is a player state and an AI controller
// holding it; the avatar is possessed through the controller, so PossessedBy runs as in a game (the AI controller stands in
// for a player controller: the starting items look at the player state only). The torch is the project's ID_Tool_Torch when
// the database loaded it, else a definition of that name registered here.
// ---------------------------------------------------------------------------
namespace VCStartingItemsTestHelpers
{
	const FPrimaryAssetId TorchId(FPrimaryAssetType(TEXT("ItemDefinition")), FName(TEXT("ID_Tool_Torch")));

	struct FStartWorld
	{
		CGFTesting::FTestGameInstance Game;
		UWorld* World = nullptr;
		UItemDatabaseSubsystem* Database = nullptr;
		AVCGameModeBase* GameMode = nullptr;
		TArray<UObject*> Rooted;
		bool bTorchFromAsset = false;
		/** vc.StartingItems empty for the test (a QA value left in the editor would replace the game mode's list). */
		FString SavedOverride;

		FStartWorld()
		{
			World = Game.World;
			if (AWorldSettings* Settings = World->GetWorldSettings())
			{
				Settings->DefaultGameMode = AVCGameModeBase::StaticClass();
			}
			World->SetGameMode(FURL());
			GameMode = World->GetAuthGameMode<AVCGameModeBase>();
			World->InitializeActorsForPlay(FURL());
			if (AWorldSettings* Settings = World->GetWorldSettings())
			{
				Settings->NotifyBeginPlay();
			}
			Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
			if (Database)
			{
				bTorchFromAsset = Database->HasDefinition(TorchId);
				if (!bTorchFromAsset)
				{
					Define(TEXT("ID_Tool_Torch"), 1);
				}
			}
			if (IConsoleVariable* Override = IConsoleManager::Get().FindConsoleVariable(TEXT("vc.StartingItems")))
			{
				SavedOverride = Override->GetString();
				Override->Set(TEXT(""), ECVF_SetByCode);
			}
		}

		~FStartWorld()
		{
			if (IConsoleVariable* Override = IConsoleManager::Get().FindConsoleVariable(TEXT("vc.StartingItems")))
			{
				Override->Set(*SavedOverride, ECVF_SetByCode);
			}
			TArray<AActor*> Actors;
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				Actors.Add(*It);
			}
			for (AActor* Actor : Actors)
			{
				World->DestroyActor(Actor);
			}
			for (UObject* Object : Rooted)
			{
				Object->RemoveFromRoot();
			}
		}

		UItemDefinition* Define(const TCHAR* Name, int32 Stack)
		{
			UItemDefinition* Definition = NewObject<UItemDefinition>(GetTransientPackage(), Name);
			Definition->AddToRoot();
			Rooted.Add(Definition);
			Definition->MaxStackSize = Stack;
			Database->RegisterDefinition(Definition->GetPrimaryAssetId(), Definition);
			return Definition;
		}

		/** A player: its player state, held by a controller (the same pair a respawn keeps). */
		AAIController* MakePlayer(AVCPlayerState*& OutPlayerState)
		{
			OutPlayerState = World->SpawnActor<AVCPlayerState>();
			AAIController* Controller = World->SpawnActor<AAIController>();
			if (Controller && OutPlayerState)
			{
				Controller->PlayerState = OutPlayerState;
				OutPlayerState->SetOwner(Controller);
			}
			return Controller;
		}

		/** A new avatar for the controller, possessed (PossessedBy: the item snapshot, then the starting items). */
		AVCCharacterBase* SpawnAvatar(AController* Controller)
		{
			const FTransform Stand(FVector(0, 0, 1000));
			AVCCharacterBase* Avatar = World->SpawnActorDeferred<AVCCharacterBase>(AVCCharacterBase::StaticClass(), Stand, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!Avatar)
			{
				return nullptr;
			}
			Avatar->bWaitForTerrain = false;
			Avatar->FinishSpawning(Stand);
			if (Controller)
			{
				Controller->Possess(Avatar);
			}
			return Avatar;
		}

		int32 CountOf(const AVCCharacterBase* Avatar, const FPrimaryAssetId& Id) const
		{
			const UInventoryComponent* Inventory = Avatar ? Avatar->FindComponentByClass<UInventoryComponent>() : nullptr;
			return Inventory ? Inventory->GetItemCount(Id) : -1;
		}

		int32 EquippedCount(const AVCCharacterBase* Avatar) const
		{
#if WITH_EQUIPMENT_PLUGIN
			const UEquipmentManagerComponent* Equipment = Avatar ? Avatar->FindComponentByClass<UEquipmentManagerComponent>() : nullptr;
			return Equipment ? Equipment->GetOccupiedSlotTags().Num() : 0;
#else
			return 0;
#endif
		}

		bool IsReady(FAutomationTestBase& Test) const
		{
			return Test.TestNotNull(TEXT("The game mode is the world's"), GameMode) && Test.TestNotNull(TEXT("The item database"), Database);
		}
	};
}

// ---------------------------------------------------------------------------
// The first avatar of a player gets the list in its bag, nothing equipped, and the player state records it.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_GivenOnce, "VoxelCharacter.StartingItems.GivenOnce", VC_STARTING_FLAGS)
bool FVCStartingItems_GivenOnce::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W;
	if (!W.IsReady(*this))
	{
		return false;
	}
	AddInfo(W.bTorchFromAsset ? TEXT("The torch is the project's ID_Tool_Torch.") : TEXT("The torch is a stand-in named ID_Tool_Torch."));
	W.GameMode->StartingItems = { FVCStartingItem{ FName(TEXT("ID_Tool_Torch")), 3 } };

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	AVCCharacterBase* Avatar = W.SpawnAvatar(Controller);
	if (!TestNotNull(TEXT("The avatar"), Avatar) || !TestNotNull(TEXT("The player state"), PS))
	{
		return false;
	}
	TestTrue(TEXT("The avatar holds the player state"), Avatar->GetPlayerState() == PS);
	TestEqual(TEXT("Three torches in the bag"), W.CountOf(Avatar, TorchId), 3);
	TestEqual(TEXT("Nothing equipped"), W.EquippedCount(Avatar), 0);
	TestTrue(TEXT("The player state records them given"), PS->bStartingItemsGiven);
	TestEqual(TEXT("A second call gives nothing"), W.GameMode->GiveStartingItems(Avatar), 0);
	TestEqual(TEXT("Still three"), W.CountOf(Avatar, TorchId), 3);
	return true;
}

// ---------------------------------------------------------------------------
// A death and respawn: the game mode's own respawn (RespawnPlayer: the old pawn goes, a new one is spawned and possessed
// for the same controller and player state) carries the items over and gives no more.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_NotAfterRespawn, "VoxelCharacter.StartingItems.NotAfterRespawn", VC_STARTING_FLAGS)
bool FVCStartingItems_NotAfterRespawn::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W;
	if (!W.IsReady(*this))
	{
		return false;
	}
	W.GameMode->StartingItems = { FVCStartingItem{ FName(TEXT("ID_Tool_Torch")), 3 } };
	W.GameMode->bKeepCorpse = false;
	W.GameMode->DefaultPawnClass = AVCCharacterBase::StaticClass();

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	AVCCharacterBase* First = W.SpawnAvatar(Controller);
	if (!TestNotNull(TEXT("The first avatar"), First))
	{
		return false;
	}
	TestEqual(TEXT("The first avatar: three torches"), W.CountOf(First, TorchId), 3);

	// The death's capture (HandleDied), then the game mode's respawn. The respawned pawn keeps its terrain wait, which finds no
	// voxel world here and places it at once (two Warnings of the wait's own).
	First->CaptureItemSnapshotToPlayerState();
	W.GameMode->RespawnPlayer(Controller);

	AVCCharacterBase* Second = Cast<AVCCharacterBase>(Controller->GetPawn());
	if (!TestNotNull(TEXT("The respawned avatar"), Second))
	{
		return false;
	}
	TestTrue(TEXT("A new avatar"), Second != First);
	TestTrue(TEXT("The same player state"), Second->GetPlayerState() == PS);
	TestEqual(TEXT("The respawned avatar: still three torches"), W.CountOf(Second, TorchId), 3);
	return true;
}

// ---------------------------------------------------------------------------
// A save of a player who was given them, loaded onto a fresh player state: the flag comes back, the avatar gets none.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_SaveRoundTrip, "VoxelCharacter.StartingItems.SaveRoundTrip", VC_STARTING_FLAGS)
bool FVCStartingItems_SaveRoundTrip::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W;
	if (!W.IsReady(*this))
	{
		return false;
	}
	W.GameMode->StartingItems = { FVCStartingItem{ FName(TEXT("ID_Tool_Torch")), 3 } };

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	AVCCharacterBase* Avatar = W.SpawnAvatar(Controller);
	if (!TestNotNull(TEXT("The avatar"), Avatar))
	{
		return false;
	}
	FVCPlayerSaveState Saved;
	PS->ExportSaveState(Saved);
	TestTrue(TEXT("The save records them given"), Saved.bStartingItemsGiven);
	// The loaded player carries nothing: what an avatar holds then is what the starting items gave.
	Saved.Inventory.Reset();
	Saved.Equipment.Reset();

	AVCPlayerState* Loaded = nullptr;
	AAIController* LoadedController = W.MakePlayer(Loaded);
	if (!TestNotNull(TEXT("The loaded player state"), Loaded))
	{
		return false;
	}
	Loaded->ImportSaveState(Saved);
	TestTrue(TEXT("The loaded player state records them given"), Loaded->bStartingItemsGiven);
	AVCCharacterBase* LoadedAvatar = W.SpawnAvatar(LoadedController);
	TestEqual(TEXT("The loaded player's avatar: no torches"), W.CountOf(LoadedAvatar, TorchId), 0);
	return true;
}

// ---------------------------------------------------------------------------
// A name the item database does not have: nothing for its line, a Warning, the other lines given.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_UnknownName, "VoxelCharacter.StartingItems.UnknownName", VC_STARTING_FLAGS)
bool FVCStartingItems_UnknownName::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W;
	if (!W.IsReady(*this))
	{
		return false;
	}
	W.GameMode->StartingItems = { FVCStartingItem{ FName(TEXT("ID_NoSuchItem")), 2 }, FVCStartingItem{ FName(TEXT("ID_Tool_Torch")), 3 } };

	// Twice: in PossessedBy, then by the call below with the record cleared.
	AddExpectedMessage(TEXT("Starting item 'ID_NoSuchItem'"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	AddExpectedMessage(TEXT("Definition not found for ItemDefinition:ID_NoSuchItem"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 2);

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	AVCCharacterBase* Avatar = W.SpawnAvatar(Controller);
	if (!TestNotNull(TEXT("The avatar"), Avatar))
	{
		return false;
	}
	TestEqual(TEXT("The torches are given"), W.CountOf(Avatar, TorchId), 3);
	TestTrue(TEXT("Recorded given"), PS->bStartingItemsGiven);

	PS->bStartingItemsGiven = false;
	TestEqual(TEXT("One line given of two"), W.GameMode->GiveStartingItems(Avatar), 1);
	TestEqual(TEXT("Three more torches"), W.CountOf(Avatar, TorchId), 6);
	return true;
}

// ---------------------------------------------------------------------------
// An empty list gives nothing and records it given (given once, of nothing: a list set later does not reach the player).
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_EmptyList, "VoxelCharacter.StartingItems.EmptyList", VC_STARTING_FLAGS)
bool FVCStartingItems_EmptyList::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W;
	if (!W.IsReady(*this))
	{
		return false;
	}
	W.GameMode->StartingItems.Reset();

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	AVCCharacterBase* Avatar = W.SpawnAvatar(Controller);
	if (!TestNotNull(TEXT("The avatar"), Avatar))
	{
		return false;
	}
	TestEqual(TEXT("No torches"), W.CountOf(Avatar, TorchId), 0);
	TestTrue(TEXT("Recorded given"), PS->bStartingItemsGiven);
	return true;
}

#endif // WITH_INVENTORY_PLUGIN

#endif // WITH_AUTOMATION_TESTS
