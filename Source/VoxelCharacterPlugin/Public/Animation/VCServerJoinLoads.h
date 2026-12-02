// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/SoftObjectPath.h"
#include "VoxelCoreTypes.h"
#include "VCServerJoinLoads.generated.h"

class AGameModeBase;
class UVCActionAnimSet;
class UVCCharacterAppearance;
class USkeletalMesh;
struct FStreamableHandle;

/**
 * What a player's join loads on a dedicated server, loaded ahead while the server starts (G321). A join spawns the
 * player's pawn, whose BeginPlay loads the player's action sets (the montages the server times and plays for root
 * motion), and dresses it: on a dedicated server only the body mesh changes, and when the appearance names no BodyMesh
 * that mesh is the parts actor's body component's, which the server read by loading the parts class (a MetaHuman's
 * Blueprint, with its face, grooms and outfit, none of which a server draws or reads). Every load was synchronous, inside
 * the frame that answered the join: 9.1 to 9.6 s on VoxelDemo's server process, every player on the server frozen.
 *
 * On a dedicated server's game world, at its BeginPlay, this loads in the background the action sets the settings name
 * and the appearances a player is given there without a choice of their own (NamedAppearances); for an appearance with no BodyMesh it loads the parts class,
 * reads its body component's mesh and keeps the mesh alone (the class is let go: the collector frees the parts).
 * UVCAppearanceComponent asks it for the body (FindServerBody) and loads no parts class when it has one. A listen server,
 * a client, a standalone game and PIE's clients draw the body and load as before. `vc.Server.LoadAhead 0` gives the old
 * path (nothing loaded ahead, the join loads it all).
 */
UCLASS()
class VOXELCHARACTERPLUGIN_API UVCServerJoinLoads : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	/**
	 * Whether a world draws nothing, so a character in it needs only what the server computes from: a dedicated server's.
	 * @param World The world (null: false)
	 * @return True for a dedicated server's world
	 */
	static bool IsDrawlessWorld(const UWorld* World);

	/**
	 * The body mesh a dedicated server animates for an appearance that names no BodyMesh, read ahead from its parts class.
	 * @param Appearance The appearance
	 * @return The mesh, loaded; null when it was not read ahead (the old path, an appearance no one named, or still loading)
	 */
	USkeletalMesh* FindServerBody(const UVCCharacterAppearance* Appearance) const;

	/**
	 * Starts the loads ahead (OnWorldBeginPlay does it on a dedicated server; a test calls it on any world).
	 * @return True when a load was requested (false: the switch is off, nothing to load, or it already ran)
	 */
	bool StartLoadsAhead();

	/** @return True once every load ahead has finished (or none was requested) */
	bool AreLoadsDone() const;

	/**
	 * Pure: the assets a player's join loads on a dedicated server, from the project's settings and the game mode.
	 * @param ActionSets   The settings' player action sets
	 * @param Appearances  The appearances a player is given there (NamedAppearances; nulls are skipped)
	 * @return Their paths, each once
	 */
	static TArray<FSoftObjectPath> GatherJoinAssets(TConstArrayView<TSoftObjectPtr<UVCActionAnimSet>> ActionSets,
		TConstArrayView<TSoftObjectPtr<UVCCharacterAppearance>> Appearances);

	/**
	 * The appearances a player can be given on a world without a choice of their own, as AVCPlayerState::ResolveAppearance
	 * picks them: the game mode's, the settings' for the world's meshing mode (every mode's when the world's is not known),
	 * and the settings' default.
	 * @param GameMode  The world's game mode (null: the settings' alone)
	 * @param bHasWorld Whether the voxel world's meshing mode is known
	 * @param Meshing   The voxel world's meshing mode
	 * @return The appearances, each once, no null
	 */
	static TArray<TSoftObjectPtr<UVCCharacterAppearance>> NamedAppearances(const AGameModeBase* GameMode, bool bHasWorld, EMeshingMode Meshing);

	/**
	 * Marks this subsystem's world as one that draws nothing, for a test in a standalone world (a dedicated server's world
	 * is one by its net mode).
	 * @param bDrawless True to treat the world as a dedicated server's
	 */
	void SetDrawlessForTesting(bool bDrawless) { bDrawlessForTesting = bDrawless; }

	/** @return How many bodies were read ahead from parts classes */
	int32 GetServerBodyCount() const { return ServerBodies.Num(); }

private:
	void HandleFirstStage();
	void HandleSecondStage();
	void Release();
	/** Gives the world's settings back the loading priority StartLoadsAhead raised. */
	void LowerLoadingPriority();

	TSharedPtr<FStreamableHandle> FirstStage;
	TSharedPtr<FStreamableHandle> SecondStage;
	bool bStarted = false;
	bool bFirstHandled = false;
	bool bSecondHandled = false;
	bool bRaisedLoadingPriority = false;
	bool bDrawlessForTesting = false;
	double StartedSeconds = 0.0;

	/** The appearances loaded ahead and the action sets (held for the world's life). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> Held;

	/** Per appearance path, the body read from its parts class (held: the parts class is let go). */
	UPROPERTY(Transient)
	TMap<FSoftObjectPath, TObjectPtr<USkeletalMesh>> ServerBodies;
};
