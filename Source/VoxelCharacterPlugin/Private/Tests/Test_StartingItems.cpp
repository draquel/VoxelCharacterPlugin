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
#include "Storage/ItemSerializationUtils.h"
#include "Testing/CGFTestGameInstance.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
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

		/**
		 * @param bBeginPlay Begin play at once (the world a later spawn finds). False: the world as PIE has it when the
		 *                   first player's pawn is spawned and possessed (actors initialized, play not begun); BeginPlay()
		 *                   then begins it.
		 */
		explicit FStartWorld(bool bBeginPlay = true)
		{
			World = Game.World;
			if (AWorldSettings* Settings = World->GetWorldSettings())
			{
				Settings->DefaultGameMode = AVCGameModeBase::StaticClass();
			}
			World->SetGameMode(FURL());
			GameMode = World->GetAuthGameMode<AVCGameModeBase>();
			World->InitializeActorsForPlay(FURL());
			if (bBeginPlay)
			{
				if (AWorldSettings* Settings = World->GetWorldSettings())
				{
					Settings->NotifyBeginPlay();
				}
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

		/**
		 * Begin play as PIE does after its first player is in (UGameInstance::StartPlayInEditorGameInstance:
		 * PlayWorld->BeginPlay(), the game mode's StartPlay, the actors' BeginPlay).
		 */
		void BeginPlay()
		{
			World->BeginPlay();
		}

		/** The avatar's bag, or null. */
		UInventoryComponent* InventoryOf(const AVCCharacterBase* Avatar) const
		{
			return Avatar ? Avatar->FindComponentByClass<UInventoryComponent>() : nullptr;
		}

		/**
		 * Fill a bag's free slots with one-stack items of a definition, leaving some free.
		 * @return The number of slots filled.
		 */
		int32 Fill(UInventoryComponent* Inventory, const TCHAR* Name, int32 LeaveFree)
		{
			int32 Filled = 0;
			const int32 ToFill = Inventory ? Inventory->MaxSlots - Inventory->GetFilledSlotCount() - LeaveFree : 0;
			for (int32 I = 0; I < ToFill; ++I)
			{
				FPrimaryAssetId Id;
				if (Database->GiveItemByName(Inventory, Name, 1, /*bMatchSubstring=*/false, Id) == EInventoryOperationResult::Success)
				{
					++Filled;
				}
			}
			return Filled;
		}

		/** A save's bag entry: Count of a definition in a slot, as an item snapshot writes it. */
		FVCSnapshotInventoryEntry EntryFor(const FPrimaryAssetId& Id, int32 Count, int32 SlotIndex) const
		{
			FVCSnapshotInventoryEntry Entry;
			Entry.SlotIndex = SlotIndex;
			if (const TSharedPtr<FJsonObject> Json = FItemSerializationUtils::SerializeItemInstance(Database->CreateItemInstance(Id, Count)))
			{
				const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Entry.ItemJson);
				FJsonSerializer::Serialize(Json.ToSharedRef(), Writer);
			}
			return Entry;
		}

		/** Take every item of a definition out of a bag. */
		void RemoveAll(UInventoryComponent* Inventory, const FPrimaryAssetId& Id)
		{
			for (int32 SlotIndex = 0; Inventory && SlotIndex < Inventory->MaxSlots; ++SlotIndex)
			{
				const FItemInstance Item = Inventory->GetItemInSlot(SlotIndex);
				if (Item.IsValid() && Item.ItemDefinitionId == Id)
				{
					Inventory->TryRemoveItem(Item.InstanceId);
				}
			}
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
	// No voxel world here: the respawned pawn's terrain wait places it at once (one line) and its placement trace finds no
	// ground (one line), both Warnings; declared as VoxelCharacter.Terrain.PlaceAfterPossession declares them.
	AddExpectedMessage(TEXT("No VoxelChunkManager found"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Trace MISSED"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);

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

// ---------------------------------------------------------------------------
// The first spawn of a PIE session (a listen host, a standalone game): the pawn is spawned and possessed before the world
// begins play, so its bag has no slots yet (UInventoryComponent makes them in BeginPlay). The items are given once play
// has begun: all of them, nothing equipped, and the player state records them given.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_PossessedBeforeBeginPlay, "VoxelCharacter.StartingItems.PossessedBeforeBeginPlay", VC_STARTING_FLAGS)
bool FVCStartingItems_PossessedBeforeBeginPlay::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W(/*bBeginPlay=*/false);
	if (!W.IsReady(*this))
	{
		return false;
	}
	W.GameMode->StartingItems = { FVCStartingItem{ FName(TEXT("ID_Tool_Torch")), 3 } };

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	AVCCharacterBase* Avatar = W.SpawnAvatar(Controller);
	if (!TestNotNull(TEXT("The avatar"), Avatar) || !TestNotNull(TEXT("The player state"), PS))
	{
		return false;
	}
	TestFalse(TEXT("Possessed before play began"), Avatar->HasActorBegunPlay());
	TestTrue(TEXT("The avatar holds the player state"), Avatar->GetPlayerState() == PS);
	AddInfo(FString::Printf(TEXT("Before play began: %d torch(es) in the bag, recorded given %d."), W.CountOf(Avatar, TorchId),
		PS->bStartingItemsGiven ? 1 : 0));

	W.BeginPlay();
	TestTrue(TEXT("Play has begun"), Avatar->HasActorBegunPlay());
	TestEqual(TEXT("Three torches in the bag"), W.CountOf(Avatar, TorchId), 3);
	TestEqual(TEXT("Nothing equipped"), W.EquippedCount(Avatar), 0);
	TestTrue(TEXT("The player state records them given"), PS->bStartingItemsGiven);
	TestEqual(TEXT("A second call gives nothing"), W.GameMode->GiveStartingItems(Avatar), 0);
	TestEqual(TEXT("Still three"), W.CountOf(Avatar, TorchId), 3);
	return true;
}

// ---------------------------------------------------------------------------
// A bag with no room for a line: that line is not given and the gift is not recorded done; the next possession with room
// gives the missing line only, never again the lines already given.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_NoRoomGivenLater, "VoxelCharacter.StartingItems.NoRoomGivenLater", VC_STARTING_FLAGS)
bool FVCStartingItems_NoRoomGivenLater::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W;
	if (!W.IsReady(*this))
	{
		return false;
	}
	// A: one stack of 10 (one slot holds the line). B: one to a slot (the line needs two). The filler takes the rest.
	const FPrimaryAssetId IdA = W.Define(TEXT("ID_TestStartA"), 10)->GetPrimaryAssetId();
	const FPrimaryAssetId IdB = W.Define(TEXT("ID_TestStartB"), 1)->GetPrimaryAssetId();
	const FPrimaryAssetId IdFiller = W.Define(TEXT("ID_TestStartFiller"), 1)->GetPrimaryAssetId();
	W.GameMode->StartingItems = { FVCStartingItem{ FName(TEXT("ID_TestStartA")), 2 }, FVCStartingItem{ FName(TEXT("ID_TestStartB")), 2 } };
	AddExpectedMessage(TEXT("Starting item 'ID_TestStartB' x2 not given"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	AVCCharacterBase* Avatar = W.SpawnAvatar(nullptr);
	UInventoryComponent* Inventory = W.InventoryOf(Avatar);
	if (!TestNotNull(TEXT("The avatar"), Avatar) || !TestNotNull(TEXT("Its bag"), Inventory) || !TestNotNull(TEXT("The controller"), Controller))
	{
		return false;
	}
	// One slot free: room for A, not for B.
	TestTrue(TEXT("The bag filled but one slot"), W.Fill(Inventory, TEXT("ID_TestStartFiller"), 1) > 0);
	Controller->Possess(Avatar);
	TestEqual(TEXT("A given"), W.CountOf(Avatar, IdA), 2);
	TestEqual(TEXT("B not given: no room"), W.CountOf(Avatar, IdB), 0);
	TestFalse(TEXT("Not recorded given: a line is missing"), PS->bStartingItemsGiven);

	// The lines given so far go with the save: a player loaded from it is owed B only.
	FVCPlayerSaveState Saved;
	PS->ExportSaveState(Saved);
	TestFalse(TEXT("The save: not given"), Saved.bStartingItemsGiven);
	if (TestEqual(TEXT("The save: one line given"), Saved.StartingItemsGivenLines.Num(), 1))
	{
		TestEqual(TEXT("The save: the line given is A"), Saved.StartingItemsGivenLines[0].ItemName, FName(TEXT("ID_TestStartA")));
	}
	// The loaded player (the filler left out of its bag, so B has room): its avatar keeps A and is given B only.
	Saved.Inventory.RemoveAll([](const FVCSnapshotInventoryEntry& Entry) { return Entry.ItemJson.Contains(TEXT("ID_TestStartFiller")); });
	AVCPlayerState* Loaded = nullptr;
	AAIController* LoadedController = W.MakePlayer(Loaded);
	if (TestNotNull(TEXT("The loaded player state"), Loaded))
	{
		Loaded->ImportSaveState(Saved);
		TestEqual(TEXT("The loaded player state: one line given"), Loaded->StartingItemsGivenLines.Num(), 1);
		AVCCharacterBase* LoadedAvatar = W.SpawnAvatar(LoadedController);
		TestEqual(TEXT("The loaded avatar: A from the save, once"), W.CountOf(LoadedAvatar, IdA), 2);
		TestEqual(TEXT("The loaded avatar: B given"), W.CountOf(LoadedAvatar, IdB), 2);
		TestTrue(TEXT("The loaded player: recorded given"), Loaded->bStartingItemsGiven);
	}

	// Room made, possessed again: B comes, A is not given twice.
	Controller->UnPossess();
	W.RemoveAll(Inventory, IdFiller);
	Controller->Possess(Avatar);
	TestEqual(TEXT("A still two (not given again)"), W.CountOf(Avatar, IdA), 2);
	TestEqual(TEXT("B given now"), W.CountOf(Avatar, IdB), 2);
	TestTrue(TEXT("Recorded given"), PS->bStartingItemsGiven);
	TestEqual(TEXT("Done: no lines kept"), PS->StartingItemsGivenLines.Num(), 0);
	return true;
}

// ---------------------------------------------------------------------------
// An item snapshot on the player state when the avatar is possessed before play begins: restored once the bag has slots,
// not cleared into a bag that cannot hold it.
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_SnapshotBeforeBeginPlay, "VoxelCharacter.StartingItems.SnapshotBeforeBeginPlay", VC_STARTING_FLAGS)
bool FVCStartingItems_SnapshotBeforeBeginPlay::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W(/*bBeginPlay=*/false);
	if (!W.IsReady(*this))
	{
		return false;
	}
	W.GameMode->StartingItems.Reset();
	const FPrimaryAssetId Id = W.Define(TEXT("ID_TestSnapshotItem"), 10)->GetPrimaryAssetId();

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	if (!TestNotNull(TEXT("The player state"), PS))
	{
		return false;
	}
	// What a save gives the player state: one slot of two items.
	const FItemInstance Item = W.Database->CreateItemInstance(Id, 2);
	FVCSnapshotInventoryEntry Entry;
	Entry.SlotIndex = 0;
	if (const TSharedPtr<FJsonObject> Json = FItemSerializationUtils::SerializeItemInstance(Item))
	{
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Entry.ItemJson);
		FJsonSerializer::Serialize(Json.ToSharedRef(), Writer);
	}
	TestFalse(TEXT("The snapshot entry has its item"), Entry.ItemJson.IsEmpty());
	PS->PendingItemSnapshot.Inventory.Add(Entry);
	PS->bHasPendingItemSnapshot = true;

	AVCCharacterBase* Avatar = W.SpawnAvatar(Controller);
	if (!TestNotNull(TEXT("The avatar"), Avatar))
	{
		return false;
	}
	TestFalse(TEXT("Possessed before play began"), Avatar->HasActorBegunPlay());
	W.BeginPlay();
	TestEqual(TEXT("The snapshot's two items in the bag"), W.CountOf(Avatar, Id), 2);
	TestFalse(TEXT("The snapshot consumed"), PS->bHasPendingItemSnapshot);
	return true;
}

// ---------------------------------------------------------------------------
// The world save loads after the first spawn (on its tick, once the voxel world is up), so a player's first avatar has
// had its gift when the save's entry for the player is imported. The save wins: its record of the gift and its bag
// replace what the gift did, and the avatar is given what the save still owes. Three saved states follow.
// ---------------------------------------------------------------------------

// A save that gave them and whose bag is empty (the torches used up): the bag ends empty, and a later session gives none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_LoadAfterGiftGivenEmpty, "VoxelCharacter.StartingItems.LoadAfterGiftGivenEmpty", VC_STARTING_FLAGS)
bool FVCStartingItems_LoadAfterGiftGivenEmpty::RunTest(const FString& Parameters)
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
	TestEqual(TEXT("The gift at possession: three torches"), W.CountOf(Avatar, TorchId), 3);

	FVCPlayerSaveState Saved;
	Saved.bStartingItemsGiven = true;
	PS->ImportSaveState(Saved);
	TestEqual(TEXT("After the load: no torches"), W.CountOf(Avatar, TorchId), 0);
	TestEqual(TEXT("After the load: the bag is the save's (empty)"), W.InventoryOf(Avatar)->GetFilledSlotCount(), 0);
	TestTrue(TEXT("After the load: recorded given"), PS->bStartingItemsGiven);

	// The next session: the same save imported at login, before the avatar.
	AVCPlayerState* Next = nullptr;
	AAIController* NextController = W.MakePlayer(Next);
	if (!TestNotNull(TEXT("The next session's player state"), Next))
	{
		return false;
	}
	Next->ImportSaveState(Saved);
	AVCCharacterBase* NextAvatar = W.SpawnAvatar(NextController);
	TestEqual(TEXT("The next session: no torches"), W.CountOf(NextAvatar, TorchId), 0);
	TestTrue(TEXT("The next session: recorded given"), Next->bStartingItemsGiven);
	return true;
}

// A save from before the record (flag false) with other items: the save's items, and the list once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_LoadAfterGiftOldSave, "VoxelCharacter.StartingItems.LoadAfterGiftOldSave", VC_STARTING_FLAGS)
bool FVCStartingItems_LoadAfterGiftOldSave::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W;
	if (!W.IsReady(*this))
	{
		return false;
	}
	W.GameMode->StartingItems = { FVCStartingItem{ FName(TEXT("ID_Tool_Torch")), 3 } };
	const FPrimaryAssetId Other = W.Define(TEXT("ID_TestSaveOther"), 10)->GetPrimaryAssetId();

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	AVCCharacterBase* Avatar = W.SpawnAvatar(Controller);
	if (!TestNotNull(TEXT("The avatar"), Avatar))
	{
		return false;
	}
	TestEqual(TEXT("The gift at possession: three torches"), W.CountOf(Avatar, TorchId), 3);

	FVCPlayerSaveState Saved;
	Saved.bStartingItemsGiven = false;
	Saved.Inventory.Add(W.EntryFor(Other, 2, 0));
	PS->ImportSaveState(Saved);
	TestEqual(TEXT("After the load: the save's items"), W.CountOf(Avatar, Other), 2);
	TestEqual(TEXT("After the load: the list once"), W.CountOf(Avatar, TorchId), 3);
	TestTrue(TEXT("After the load: recorded given"), PS->bStartingItemsGiven);
	return true;
}

// A save of a partial gift (A given, B owed) whose bag holds A: A once, B once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVCStartingItems_LoadAfterGiftPartial, "VoxelCharacter.StartingItems.LoadAfterGiftPartial", VC_STARTING_FLAGS)
bool FVCStartingItems_LoadAfterGiftPartial::RunTest(const FString& Parameters)
{
	using namespace VCStartingItemsTestHelpers;
	FStartWorld W;
	if (!W.IsReady(*this))
	{
		return false;
	}
	const FPrimaryAssetId IdA = W.Define(TEXT("ID_TestPartialA"), 10)->GetPrimaryAssetId();
	const FPrimaryAssetId IdB = W.Define(TEXT("ID_TestPartialB"), 1)->GetPrimaryAssetId();
	W.GameMode->StartingItems = { FVCStartingItem{ FName(TEXT("ID_TestPartialA")), 2 }, FVCStartingItem{ FName(TEXT("ID_TestPartialB")), 2 } };

	AVCPlayerState* PS = nullptr;
	AAIController* Controller = W.MakePlayer(PS);
	AVCCharacterBase* Avatar = W.SpawnAvatar(Controller);
	if (!TestNotNull(TEXT("The avatar"), Avatar))
	{
		return false;
	}
	TestEqual(TEXT("The gift at possession: A"), W.CountOf(Avatar, IdA), 2);
	TestEqual(TEXT("The gift at possession: B"), W.CountOf(Avatar, IdB), 2);

	FVCPlayerSaveState Saved;
	Saved.bStartingItemsGiven = false;
	Saved.StartingItemsGivenLines = { FVCStartingItem{ FName(TEXT("ID_TestPartialA")), 2 } };
	Saved.Inventory.Add(W.EntryFor(IdA, 2, 0));
	PS->ImportSaveState(Saved);
	TestEqual(TEXT("After the load: A once"), W.CountOf(Avatar, IdA), 2);
	TestEqual(TEXT("After the load: B once"), W.CountOf(Avatar, IdB), 2);
	TestTrue(TEXT("After the load: recorded given"), PS->bStartingItemsGiven);
	TestEqual(TEXT("After the load: no lines kept"), PS->StartingItemsGivenLines.Num(), 0);
	return true;
}

#endif // WITH_INVENTORY_PLUGIN

#endif // WITH_AUTOMATION_TESTS
