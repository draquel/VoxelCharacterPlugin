// Copyright Daniel Raquel. All Rights Reserved.

#include "Animation/VCServerJoinLoads.h"

#include "Animation/VCActionAnimSet.h"
#include "Animation/VCCharacterAppearance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/VCGameModeBase.h"
#include "Core/VCSettings.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "VoxelChunkManager.h"
#include "VoxelCharacterPlugin.h"
#include "VoxelWorldConfiguration.h"

namespace
{
	TAutoConsoleVariable<int32> CVarServerLoadAhead(
		TEXT("vc.Server.LoadAhead"),
		1,
		TEXT("A/B (G321): 1 a dedicated server loads in the background, as its world begins play, what a player's join loads there: the player's action sets and the appearances a player is given there (the game mode's, the settings' for the world's meshing mode, their default), and for an appearance with no BodyMesh only its parts class's body mesh (the class, a MetaHuman's face, grooms and outfit, is let go); a join then loads nothing of them and dresses the pawn with the body read ahead. 0 the old path: the join loads them synchronously inside the frame that answers it (9.1 to 9.6 s on VoxelDemo's server process). Read when the world begins play and at each dressing. Listen servers, clients and standalone games are unchanged either way."),
		ECVF_Default);
}

bool UVCServerJoinLoads::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

bool UVCServerJoinLoads::IsDrawlessWorld(const UWorld* World)
{
	if (!World)
	{
		return false;
	}
	const UVCServerJoinLoads* Loads = World->GetSubsystem<UVCServerJoinLoads>();
	return World->GetNetMode() == NM_DedicatedServer || (Loads && Loads->bDrawlessForTesting);
}

void UVCServerJoinLoads::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (IsDrawlessWorld(&InWorld))
	{
		StartLoadsAhead();
	}
}

void UVCServerJoinLoads::Deinitialize()
{
	Release();
	Super::Deinitialize();
}

TArray<TSoftObjectPtr<UVCCharacterAppearance>> UVCServerJoinLoads::NamedAppearances(const AGameModeBase* GameMode, bool bHasWorld, EMeshingMode Meshing)
{
	const UVCSettings& Settings = UVCSettings::Get();
	TArray<TSoftObjectPtr<UVCCharacterAppearance>> Out;
	if (const AVCGameModeBase* VCGameMode = Cast<AVCGameModeBase>(GameMode))
	{
		Out.AddUnique(VCGameMode->PlayerAppearance);
	}
	for (const TPair<EMeshingMode, TSoftObjectPtr<UVCCharacterAppearance>>& Pair : Settings.PlayerAppearanceByMeshing)
	{
		if (!bHasWorld || Pair.Key == Meshing)
		{
			Out.AddUnique(Pair.Value);
		}
	}
	Out.AddUnique(Settings.DefaultPlayerAppearance);
	Out.RemoveAll([](const TSoftObjectPtr<UVCCharacterAppearance>& Each) { return Each.IsNull(); });
	return Out;
}

TArray<FSoftObjectPath> UVCServerJoinLoads::GatherJoinAssets(TConstArrayView<TSoftObjectPtr<UVCActionAnimSet>> ActionSets,
	TConstArrayView<TSoftObjectPtr<UVCCharacterAppearance>> Appearances)
{
	TArray<FSoftObjectPath> Paths;
	for (const TSoftObjectPtr<UVCActionAnimSet>& Set : ActionSets)
	{
		if (!Set.IsNull())
		{
			Paths.AddUnique(Set.ToSoftObjectPath());
		}
	}
	for (const TSoftObjectPtr<UVCCharacterAppearance>& Appearance : Appearances)
	{
		if (!Appearance.IsNull())
		{
			Paths.AddUnique(Appearance.ToSoftObjectPath());
		}
	}
	return Paths;
}

bool UVCServerJoinLoads::StartLoadsAhead()
{
	if (bStarted)
	{
		return false;
	}
	bStarted = true;
	if (CVarServerLoadAhead.GetValueOnGameThread() == 0)
	{
		UE_LOG(LogVoxelCharacter, Log, TEXT("Server join loads: not loaded ahead (vc.Server.LoadAhead 0): a join loads the action sets and the appearance's parts class itself."));
		return false;
	}
	if (!UAssetManager::IsInitialized())
	{
		UE_LOG(LogVoxelCharacter, Warning, TEXT("Server join loads: no asset manager: nothing is loaded ahead, a join loads it."));
		return false;
	}
	// The world's meshing mode, as the player state reads it to pick an appearance (a block world gives no MetaHuman)
	const UWorld* World = GetWorld();
	const UVoxelChunkManager* ChunkManager = World ? UVoxelChunkManager::Find(World, /*bRequireInitialized=*/ false) : nullptr;
	const UVoxelWorldConfiguration* Config = ChunkManager ? ChunkManager->GetConfiguration() : nullptr;
	const TArray<FSoftObjectPath> Paths = GatherJoinAssets(UVCSettings::Get().PlayerActionAnimSets,
		NamedAppearances(World ? World->GetAuthGameMode() : nullptr, Config != nullptr, Config ? Config->MeshingMode : EMeshingMode::Cubic));
	if (Paths.Num() == 0)
	{
		return false;
	}
	StartedSeconds = FPlatformTime::Seconds();
	// The engine gives a world's async loading 5 ms a frame; a world whose settings ask for high-priority loading gets
	// 15 ms more and the full time (UEngine::HandleUnifiedStreaming). The server's start, before anyone joins, can spare it
	// (its frames are paced at 30 Hz): held until the loads end, so the first join finds them done.
	if (AWorldSettings* Settings = World ? World->GetWorldSettings() : nullptr; Settings && !Settings->bHighPriorityLoadingLocal)
	{
		Settings->bHighPriorityLoadingLocal = true;
		bRaisedLoadingPriority = true;
	}
	FirstStage = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths,
		FStreamableDelegate::CreateUObject(this, &UVCServerJoinLoads::HandleFirstStage), FStreamableManager::DefaultAsyncLoadPriority,
		/*bManageActiveHandle=*/ false, /*bStartStalled=*/ false, TEXT("VCServerJoinLoads"));
	UE_LOG(LogVoxelCharacter, Log, TEXT("Server join loads: loading %d action sets and appearances ahead of the first join."), Paths.Num());
	// A request whose assets are all in memory may complete inside the call, before the handle is kept
	if (FirstStage.IsValid() && FirstStage->HasLoadCompleted() && !bFirstHandled)
	{
		HandleFirstStage();
	}
	return true;
}

void UVCServerJoinLoads::HandleFirstStage()
{
	if (!FirstStage.IsValid() || bFirstHandled)
	{
		return;
	}
	bFirstHandled = true;
	// The appearances' bodies: the named mesh, else the parts class to read the body from (the second stage)
	TArray<FSoftObjectPath> Next;
	TArray<UObject*> Loaded;
	FirstStage->GetLoadedAssets(Loaded);
	for (UObject* Object : Loaded)
	{
		if (!Object)
		{
			continue;
		}
		Held.AddUnique(Object);
		if (const UVCCharacterAppearance* Appearance = Cast<UVCCharacterAppearance>(Object))
		{
			if (!Appearance->BodyMesh.IsNull())
			{
				Next.AddUnique(Appearance->BodyMesh.ToSoftObjectPath());
			}
			else if (!Appearance->PartsActorClass.IsNull())
			{
				Next.AddUnique(Appearance->PartsActorClass.ToSoftObjectPath());
			}
		}
	}
	if (Next.Num() == 0)
	{
		HandleSecondStage();
		return;
	}
	SecondStage = UAssetManager::GetStreamableManager().RequestAsyncLoad(Next,
		FStreamableDelegate::CreateUObject(this, &UVCServerJoinLoads::HandleSecondStage), FStreamableManager::DefaultAsyncLoadPriority,
		/*bManageActiveHandle=*/ false, /*bStartStalled=*/ false, TEXT("VCServerJoinLoadsBodies"));
	if (SecondStage.IsValid() && SecondStage->HasLoadCompleted() && !bSecondHandled)
	{
		HandleSecondStage();
	}
}

void UVCServerJoinLoads::HandleSecondStage()
{
	// Called by the second request's completion, or at once when there was nothing to load for the bodies
	if (bSecondHandled || (!SecondStage.IsValid() && !bFirstHandled))
	{
		return;
	}
	bSecondHandled = true;
	int32 Named = 0;
	for (const TObjectPtr<UObject>& Object : Held)
	{
		const UVCCharacterAppearance* Appearance = Cast<UVCCharacterAppearance>(Object);
		if (!Appearance)
		{
			continue;
		}
		if (USkeletalMesh* Mesh = Appearance->BodyMesh.Get())
		{
			Held.AddUnique(Mesh); // the named body, as the join would load it
			++Named;
			continue;
		}
		UClass* PartsClass = Appearance->PartsActorClass.Get();
		const USkeletalMeshComponent* Template = PartsClass ? Cast<USkeletalMeshComponent>(AActor::GetActorClassDefaultComponentByName(
			PartsClass, USkeletalMeshComponent::StaticClass(), Appearance->PartsBodyComponent)) : nullptr;
		if (USkeletalMesh* Body = Template ? Template->GetSkeletalMeshAsset() : nullptr)
		{
			ServerBodies.Add(FSoftObjectPath(Appearance), Body);
		}
		else if (PartsClass)
		{
			UE_LOG(LogVoxelCharacter, Warning, TEXT("Server join loads: %s's parts class %s has no skeletal mesh component %s: its join loads the class."),
				*Appearance->GetName(), *PartsClass->GetName(), *Appearance->PartsBodyComponent.ToString());
		}
	}
	// The parts classes are let go: nothing on a dedicated server reads them but for the body, which is held above
	if (SecondStage.IsValid())
	{
		SecondStage->ReleaseHandle();
		SecondStage.Reset();
	}
	if (FirstStage.IsValid())
	{
		FirstStage->ReleaseHandle();
		FirstStage.Reset();
	}
	LowerLoadingPriority();
	UE_LOG(LogVoxelCharacter, Log, TEXT("Server join loads: %d assets loaded ahead in %.2f s; %d named bodies, %d bodies read from parts classes (the classes let go)."),
		Held.Num(), FPlatformTime::Seconds() - StartedSeconds, Named, ServerBodies.Num());
}

USkeletalMesh* UVCServerJoinLoads::FindServerBody(const UVCCharacterAppearance* Appearance) const
{
	if (!Appearance || CVarServerLoadAhead.GetValueOnGameThread() == 0)
	{
		return nullptr;
	}
	const TObjectPtr<USkeletalMesh>* Found = ServerBodies.Find(FSoftObjectPath(Appearance));
	return Found ? Found->Get() : nullptr;
}

bool UVCServerJoinLoads::AreLoadsDone() const
{
	return !bStarted || !FirstStage.IsValid() || bSecondHandled;
}

void UVCServerJoinLoads::LowerLoadingPriority()
{
	if (bRaisedLoadingPriority)
	{
		if (AWorldSettings* Settings = GetWorld() ? GetWorld()->GetWorldSettings() : nullptr)
		{
			Settings->bHighPriorityLoadingLocal = false;
		}
		bRaisedLoadingPriority = false;
	}
}

void UVCServerJoinLoads::Release()
{
	LowerLoadingPriority();
	for (TSharedPtr<FStreamableHandle>* Handle : { &FirstStage, &SecondStage })
	{
		if (Handle->IsValid())
		{
			if ((*Handle)->IsLoadingInProgress())
			{
				(*Handle)->CancelHandle();
			}
			else
			{
				(*Handle)->ReleaseHandle();
			}
			Handle->Reset();
		}
	}
	Held.Reset();
	ServerBodies.Reset();
}
