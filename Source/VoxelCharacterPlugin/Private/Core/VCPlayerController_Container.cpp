// Copyright Daniel Raquel. All Rights Reserved.

// AVCPlayerController's container screen (a file of the class): the screen a trunk or a chest opens. The server opens
// a container to the player's pawn and tells the pawn's own inventory; this controller follows that inventory's
// events on the player's machine and shows the container's slots beside the player's own.

#include "Core/VCPlayerController.h"
#include "Core/VCCharacterBase.h"
#include "Core/VCSeatRules.h"
#include "Blueprint/UserWidget.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "UI/VCContainerWidget.h"
#include "UI/VCItemClicks.h"
#include "VoxelCharacterPlugin.h"

#if WITH_INVENTORY_PLUGIN
#include "Components/ContainerComponent.h"
#include "Components/InventoryComponent.h"
#include "UI/InventoryPanelWidget.h"
#endif

namespace
{
	/** A refusal that arrives this long after the container screen closed is still about the container. */
	constexpr double ContainerRefusalWindowSeconds = 2.0;
}

void AVCPlayerController::SetPawn(APawn* InPawn)
{
	Super::SetPawn(InPawn);
	FollowPawnInventory(InPawn);
}

void AVCPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	if (InputComponent)
	{
		// Esc closes the container screen, as the inventory key does. The key is passed on, so nothing else loses it.
		FInputKeyBinding& Binding = InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &AVCPlayerController::HandleEscapePressed);
		Binding.bConsumeInput = false;
	}
}

void AVCPlayerController::HandleEscapePressed()
{
	CloseContainerUI(true);
}

void AVCPlayerController::FollowPawnInventory(APawn* InPawn)
{
#if WITH_INVENTORY_PLUGIN
	UInventoryComponent* Next = InPawn ? UContainerComponent::FindOwnInventory(InPawn) : nullptr;
	UInventoryComponent* Was = FollowedInventory.Get();
	if (Next == Was)
	{
		return;
	}

	// The pawn changed under an open container: the screen showed the old pawn's reach.
	CloseContainerUI(false);
	if (Was)
	{
		Was->OnContainerOpened.RemoveDynamic(this, &AVCPlayerController::HandleContainerOpened);
		Was->OnContainerClosed.RemoveDynamic(this, &AVCPlayerController::HandleContainerClosed);
		Was->OnOperationFailed.RemoveDynamic(this, &AVCPlayerController::HandleItemOperationFailed);
		// On the server the old pawn's container closes now, not at the container's next check.
		const AActor* WasOwner = Was->GetOwner();
		if (WasOwner && WasOwner->HasAuthority())
		{
			Was->RequestCloseContainer();
		}
	}
	FollowedInventory = Next;
	if (Next)
	{
		Next->OnContainerOpened.AddUniqueDynamic(this, &AVCPlayerController::HandleContainerOpened);
		Next->OnContainerClosed.AddUniqueDynamic(this, &AVCPlayerController::HandleContainerClosed);
		Next->OnOperationFailed.AddUniqueDynamic(this, &AVCPlayerController::HandleItemOperationFailed);
	}
#endif
}

UInventoryComponent* AVCPlayerController::GetShownContainerInventory() const
{
#if WITH_INVENTORY_PLUGIN
	if (bContainerOpen)
	{
		if (const UContainerComponent* Container = ShownContainer.Get())
		{
			return Container->GetInventory();
		}
	}
#endif
	return nullptr;
}

void AVCPlayerController::OpenContainerUI(UContainerComponent* Container)
{
#if WITH_INVENTORY_PLUGIN
	if (!Container || !Container->GetInventory())
	{
		return;
	}
	// A driver's hands are on the wheel (D295): no item screen, so the server must not keep the container open.
	if (!PawnMayDoSeated(EVCSeatAction::InventoryPanel))
	{
		if (UInventoryComponent* Own = FollowedInventory.Get())
		{
			Own->RequestCloseContainer();
		}
		return;
	}

	// The other screens give way.
	if (bCraftingOpen)
	{
		ToggleCraftingUI();
	}
	if (bCampsiteOpen)
	{
		CloseCampsiteUI();
	}
	// What is on the cursor goes back: the panels are about to change.
	CancelHeldState();
	bInventoryOpen = false;
	bContainerOpen = true;
	ShownContainer = Container;

	// The player's own panel and the hotbar's clicks, without the equipment panel.
	ShowInventoryPanels();

	if (!ContainerWidget)
	{
		const TSubclassOf<UUserWidget> ClassToUse = ContainerWidgetClass ? ContainerWidgetClass : TSubclassOf<UUserWidget>(UVCContainerWidget::StaticClass());
		ContainerWidget = CreateWidget<UUserWidget>(this, ClassToUse);
	}
	if (ContainerWidget)
	{
		if (!ContainerWidget->IsInViewport())
		{
			ContainerWidget->AddToViewport(1);
			ContainerWidget->SetAnchorsInViewport(FAnchors(0.35f, 0.3f, 0.35f, 0.3f));
			ContainerWidget->SetAlignmentInViewport(FVector2D(0.5f, 0.f));
		}
		if (UVCContainerWidget* Widget = Cast<UVCContainerWidget>(ContainerWidget))
		{
			Widget->InitContainer(Container);
			if (UInventoryPanelWidget* Panel = Widget->GetPanel())
			{
				Panel->OnSlotClicked.AddUniqueDynamic(this, &AVCPlayerController::OnSlotClickedFromUI);
				Panel->OnSlotRightClicked.AddUniqueDynamic(this, &AVCPlayerController::OnSlotRightClickedFromUI);
				Panel->OnSlotDoubleClicked.AddUniqueDynamic(this, &AVCPlayerController::OnSlotDoubleClickedFromUI);
			}
		}
		ContainerWidget->SetVisibility(ESlateVisibility::Visible);
	}
	SetUIInputMode();
	UE_LOG(LogVoxelCharacter, Verbose, TEXT("Container screen opened: %s"), *GetNameSafe(Container));
#endif
}

void AVCPlayerController::CloseContainerUI(bool bTellServer)
{
#if WITH_INVENTORY_PLUGIN
	if (!bContainerOpen)
	{
		return;
	}
	bContainerOpen = false;
	ShownContainer.Reset();
	if (const UWorld* World = GetWorld())
	{
		ContainerClosedAtSeconds = World->GetTimeSeconds();
	}

	// Clears the cursor (a held item is a mark on the screen) and takes the player's panel down.
	HideInventoryPanels();
	if (ContainerWidget && ContainerWidget->IsInViewport())
	{
		ContainerWidget->RemoveFromParent();
	}
	if (!bCraftingOpen && !bCampsiteOpen && !bWorldMapOpen)
	{
		SetGameInputMode();
	}

	// The screen goes at once; the server closes the container when the request arrives.
	if (bTellServer)
	{
		if (UInventoryComponent* Own = FollowedInventory.Get())
		{
			Own->RequestCloseContainer();
		}
	}
	UE_LOG(LogVoxelCharacter, Verbose, TEXT("Container screen closed (%s)."), bTellServer ? TEXT("by the player") : TEXT("by the server"));
#endif
}

void AVCPlayerController::HandleContainerOpened(UContainerComponent* Container)
{
	OpenContainerUI(Container);
}

void AVCPlayerController::HandleContainerClosed(UContainerComponent* Container)
{
	CloseContainerUI(false);
}

void AVCPlayerController::ShowItemRefusal(EInventoryOperationResult Result)
{
	const FText Text = VCItemClicks::RefusalText(Result, bContainerOpen);
	if (!Text.IsEmpty())
	{
		ShowToast(Text, 2.0f);
	}
}

void AVCPlayerController::HandleItemOperationFailed(EInventoryOperationResult Result)
{
	// Only what a container's screen led to: the inventory's other refusals have their own messages or none.
	const UWorld* World = GetWorld();
	const bool bJustClosed = World && World->GetTimeSeconds() - ContainerClosedAtSeconds <= ContainerRefusalWindowSeconds;
	if (bContainerOpen || bJustClosed)
	{
		ShowItemRefusal(Result);
	}
}
