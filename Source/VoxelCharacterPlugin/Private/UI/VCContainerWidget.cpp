// Copyright Daniel Raquel. All Rights Reserved.

#include "UI/VCContainerWidget.h"
#include "Blueprint/WidgetTree.h"

#if WITH_INVENTORY_PLUGIN
#include "Components/ContainerComponent.h"
#include "Components/InventoryComponent.h"
#include "UI/InventoryPanelWidget.h"
#endif

void UVCContainerWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	BuildWidgetTree();
}

void UVCContainerWidget::NativeDestruct()
{
	Unbind();
	Super::NativeDestruct();
}

void UVCContainerWidget::BuildWidgetTree()
{
#if WITH_INVENTORY_PLUGIN
	// Idempotent, as the vitals widget: a widget made without a player context builds on its first use.
	if (!WidgetTree || Panel)
	{
		return;
	}
	Panel = CreateWidget<UInventoryPanelWidget>(this, UInventoryPanelWidget::StaticClass());
	WidgetTree->RootWidget = Panel;
#endif
}

void UVCContainerWidget::InitContainer(UContainerComponent* Container)
{
#if WITH_INVENTORY_PLUGIN
	BuildWidgetTree();
	Unbind();
	UInventoryComponent* Inventory = Container ? Container->GetInventory() : nullptr;
	ContainerName = Container ? Container->DisplayName : FText::GetEmpty();
	BoundInventory = Inventory;
	if (Inventory)
	{
		Inventory->OnInventoryChanged.AddUniqueDynamic(this, &UVCContainerWidget::HandleInventoryChanged);
	}
	if (UInventoryPanelWidget* Slots = GetPanel())
	{
		// Every slot from the first: a container has no hotbar.
		Slots->InitPanel(Inventory, 0);
	}
	RefreshTitle();
#endif
}

FText UVCContainerWidget::MakeTitle(const FText& Name, int32 Filled, int32 Total)
{
	return FText::Format(NSLOCTEXT("VoxelCharacter", "ContainerTitle", "{0}  {1} / {2}"), Name, FText::AsNumber(Filled), FText::AsNumber(Total));
}

UInventoryPanelWidget* UVCContainerWidget::GetPanel() const
{
#if WITH_INVENTORY_PLUGIN
	return Cast<UInventoryPanelWidget>(Panel);
#else
	return nullptr;
#endif
}

void UVCContainerWidget::Unbind()
{
#if WITH_INVENTORY_PLUGIN
	if (UInventoryComponent* Inventory = BoundInventory.Get())
	{
		Inventory->OnInventoryChanged.RemoveDynamic(this, &UVCContainerWidget::HandleInventoryChanged);
	}
#endif
	BoundInventory.Reset();
}

void UVCContainerWidget::RefreshTitle()
{
#if WITH_INVENTORY_PLUGIN
	const UInventoryComponent* Inventory = BoundInventory.Get();
	// The slots this machine has: a client is sent them, and the title fills in when they arrive.
	Title = MakeTitle(ContainerName, Inventory ? Inventory->GetFilledSlotCount() : 0, Inventory ? Inventory->GetSlotCount() : 0);
	if (UInventoryPanelWidget* Slots = GetPanel())
	{
		Slots->SetPanelTitle(Title);
	}
#endif
}

void UVCContainerWidget::HandleInventoryChanged()
{
	RefreshTitle();
}
