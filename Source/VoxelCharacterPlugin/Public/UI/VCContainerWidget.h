// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "VCContainerWidget.generated.h"

class UContainerComponent;
class UInventoryComponent;
class UInventoryPanelWidget;

/**
 * The container screen's left panel: the slots of the container the player has open (a trunk, a chest) under a title
 * with its name and how full it is ("Trunk  4 / 12"). The player controller shows it beside the player's own inventory
 * panel and takes the slots' clicks (AVCPlayerController::OpenContainerUI, VCItemClicks).
 */
UCLASS()
class VOXELCHARACTERPLUGIN_API UVCContainerWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/**
	 * Shows a container: its inventory's slots from the first, and a title that follows what is in them.
	 * @param Container the container to show (null: an empty panel)
	 */
	void InitContainer(UContainerComponent* Container);

	/**
	 * A container's title.
	 * @param Name the container's name ("Trunk")
	 * @param Filled how many of its slots hold an item
	 * @param Total how many slots it has
	 * @return "Trunk  4 / 12"
	 */
	static FText MakeTitle(const FText& Name, int32 Filled, int32 Total);

	/** @return The panel with the container's slots (null before the first InitContainer) */
	UInventoryPanelWidget* GetPanel() const;

	/** @return The title shown */
	FText GetTitle() const { return Title; }

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeDestruct() override;

private:
	/** Builds the panel once: a widget made without a player context builds on its first use. */
	void BuildWidgetTree();

	/** Lets go of the inventory whose changes the title follows. */
	void Unbind();

	void RefreshTitle();

	UFUNCTION()
	void HandleInventoryChanged();

	/** The slots (UInventoryPanelWidget). */
	UPROPERTY()
	TObjectPtr<UUserWidget> Panel;

	TWeakObjectPtr<UInventoryComponent> BoundInventory;
	FText ContainerName;
	FText Title;
};
