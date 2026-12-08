// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Components/LODSyncComponent.h"
#include "VoxelCoreTypes.h"
#include "VCAppearanceComponent.generated.h"

class AActor;
class UAnimInstance;
class UMaterialInterface;
class USkeletalMesh;
class USkeletalMeshComponent;
class UVCCharacterAppearance;

/**
 * Dresses a character in a UVCCharacterAppearance (character animation P6), on both character classes. The character's
 * Mesh stays the animated mesh: it takes the appearance's body mesh and materials, and the parts actor's other skeletal
 * meshes attach to it and follow it by leader pose (a MetaHuman's face, and an outfit part that simulates, run their own
 * AnimBP, which copies the pose from the animated mesh; the grooms ride on the face). On a dedicated server only the
 * body mesh changes. A null appearance gives the character its class's own body back.
 *
 * The outfit's simulated parts (the rigid-body nodes in the worn meshes' AnimBPs, a MetaHuman hoodie's strings, and their
 * cloth) fall along the movement's gravity, refreshed each tick while there are any: the engine's node and cloth take
 * world Z, a planet's gravity points to its centre.
 */
UCLASS(ClassGroup = (VoxelCharacter), meta = (BlueprintSpawnableComponent))
class VOXELCHARACTERPLUGIN_API UVCAppearanceComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UVCAppearanceComponent();

	/**
	 * Dresses the owning character's mesh, loading the appearance's assets synchronously.
	 * @param Appearance The appearance; null for the character class's own body
	 * @return True when the character wears it afterwards (false: no character mesh, or the parts actor did not spawn)
	 */
	UFUNCTION(BlueprintCallable, Category = "VoxelCharacter|Appearance")
	bool ApplyAppearance(const UVCCharacterAppearance* Appearance);

	/** @return The appearance worn; null for the class's own body */
	UFUNCTION(BlueprintPure, Category = "VoxelCharacter|Appearance")
	const UVCCharacterAppearance* GetAppearance() const { return Current; }

	/** @return The spawned parts actor (a MetaHuman's Blueprint) whose meshes dress the body; null when none */
	const AActor* GetPartsActor() const { return PartsActor; }

	/**
	 * How many times a dressing has asked for an appearance's parts class (loading it when it is not in memory), over the
	 * process: a test reads it around a dressing (G321: a dedicated server that read the body ahead asks for none).
	 * @return The count
	 */
	static int32 GetPartsClassRequests() { return PartsClassRequests; }

	/** @return The anim class the worn appearance names; null when it names none */
	UClass* GetAppearanceAnimClass() const;

	/** @return Whether the worn body has the UE5 Mannequin's ik_foot bones (the class's own body counts as having them) */
	bool HasIKFootBones() const;

	/**
	 * Hides the parts from the owning player as the mesh is hidden in first person.
	 * @param bOwnerNoSee       Hidden from the owner
	 * @param bCastHiddenShadow Their shadows still cast while hidden
	 */
	void SetPartsOwnerNoSee(bool bOwnerNoSee, bool bCastHiddenShadow);

	/**
	 * Whether the local player's view sees the body (false in first person): a hidden body skips its post-process AnimBP
	 * (a MetaHuman's correctives, G148).
	 * @param bHidden True while the body is hidden from its own player's view
	 */
	void SetBodyHiddenFromView(bool bHidden);

	/**
	 * Pure: which appearance a player wears, the first of: the player's own choice, the game mode's for its map, the
	 * project settings' for the world's meshing mode, the settings' default.
	 * @param Chosen      The player's own choice (saved), or null
	 * @param ForGameMode The game mode's appearance, or null
	 * @param ByMeshing   The settings' appearance per meshing mode
	 * @param Default     The settings' default appearance
	 * @param bHasWorld   Whether there is a voxel world (false: no meshing mode to look up)
	 * @param Meshing     The world's meshing mode
	 * @return The first that names an appearance; null when none does (the character class's own body)
	 */
	static TSoftObjectPtr<UVCCharacterAppearance> PickAppearance(const TSoftObjectPtr<UVCCharacterAppearance>& Chosen,
		const TSoftObjectPtr<UVCCharacterAppearance>& ForGameMode, const TMap<EMeshingMode, TSoftObjectPtr<UVCCharacterAppearance>>& ByMeshing,
		const TSoftObjectPtr<UVCCharacterAppearance>& Default, bool bHasWorld, EMeshingMode Meshing);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** @return How many rigid-body nodes and cloth meshes the worn meshes run (their gravity follows the movement's) */
	int32 GetSimulatedPartCount() const { return Simulations.Num() + ClothMeshes.Num(); }

	/**
	 * Finds the rigid-body nodes in the worn meshes' anim and post-process instances, and the meshes with cloth, again
	 * after something replaced an instance (the character's anim class); the component ticks while there are any.
	 */
	void RefreshSimulations();

	/**
	 * Takes the named parts out of the parts actor's LOD sync and clears the LOD it forced on them, or gives the sync its
	 * own list back (G278). A MetaHuman's sync forces every part to the LOD its face wants, and the face's first step
	 * lies between the aim camera and the third-person camera: each draw of the bow flips it. A part that changes LOD
	 * rebuilds its required bones, and the engine counts a leader-pose follower's change as its leader's (the body's pose
	 * drivers and control rig, 12 ms). Out of the sync a follower takes its leader's LOD and changes only when it does.
	 * @param Sync     The parts actor's LOD sync
	 * @param Original The sync's own list of components
	 * @param OnBody   The names of the parts to take out (none: the sync's own list)
	 * @return How many components the sync lists afterwards
	 */
	static int32 SetPartsOnBodyLOD(ULODSyncComponent& Sync, const TArray<FComponentSync>& Original, const TArray<FName>& OnBody);

	/**
	 * Pure: the LOD to force on the parts actor's sync so that the parts left in it (a MetaHuman's face, hoodie and
	 * grooms) step with the body (D195): the body's LOD, within the sync's count.
	 * @param BodyLOD The character mesh's predicted LOD (-1: none yet)
	 * @param NumLODs The sync's LOD count (0 or less: no limit)
	 * @return The LOD to force; -1 when the body has none yet
	 */
	static int32 PickBodySyncLOD(int32 BodyLOD, int32 NumLODs);

	/** Applies `vc.Appearance.PartsOnBodyLOD` to the worn parts actor's LOD sync (G278, D195); none: nothing to do. */
	void ApplyPartsLOD();

private:
	/** Points each rigid-body node's gravity along the owner's movement's gravity. */
	void UpdateSimulationGravity();

	/** A rigid-body node in a worn mesh's anim instance. */
	struct FSimulation
	{
		TWeakObjectPtr<UAnimInstance> Instance;
		void* Node = nullptr;
	};
	TArray<FSimulation> Simulations;

	/** The worn meshes with cloth. */
	TArray<TWeakObjectPtr<USkeletalMeshComponent>> ClothMeshes;

	/** Destroys the parts actor (its components go with it, wherever they are attached). */
	void RemoveParts();

	/** Keeps the class's own body (its mesh, materials and post-process settings) on the first change. */
	void CaptureOriginal(const USkeletalMeshComponent& Mesh);

	/**
	 * The body's post-process AnimBP as the worn appearance allows it (G148): its LOD threshold, and off where the
	 * appearance turns it off or the body is hidden from its own player's view.
	 */
	void ApplyBodyPostProcess();

	/** The body is hidden from its own player's view (first person). */
	bool bBodyHiddenFromView = false;

	/** The class's own body's post-process settings, kept on the first change. */
	int32 OriginalPostProcessLOD = INDEX_NONE;
	bool bOriginalPostProcessDisabled = false;

	UPROPERTY(Transient)
	TObjectPtr<const UVCCharacterAppearance> Current;

	/** The spawned parts actor (the appearance's PartsActorClass), owned by the character. */
	UPROPERTY(Transient)
	TObjectPtr<AActor> PartsActor;

	/**
	 * The parts actor's LOD sync (a MetaHuman's), its own list of components and forced LOD, and the parts that follow
	 * the body by leader pose (G278); whether the sync is forced to the body's LOD each tick (D195).
	 */
	TWeakObjectPtr<ULODSyncComponent> PartsLODSync;
	TArray<FComponentSync> OriginalPartsSync;
	int32 OriginalPartsSyncForcedLOD = INDEX_NONE;
	TArray<FName> LeaderPoseParts;
	bool bPartsSyncOnBody = false;

	/** Forces the parts actor's sync to the body's LOD (each tick while bPartsSyncOnBody). */
	void UpdatePartsSyncOnBody();

	/** The class's own body and its material overrides, kept on the first change. */
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> OriginalMesh;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> OriginalMaterials;

	bool bCapturedOriginal = false;

	/** GetPartsClassRequests' count. */
	static int32 PartsClassRequests;
};
