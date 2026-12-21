// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "UI/ItemTooltipWidget.h"
#include "Data/ItemDefinition.h"
#include "Data/Fragments/ItemFragment_Durability.h"
#include "Data/Fragments/ItemFragment_LightSource.h"
#include "Data/Fragments/ItemFragment_Weapon.h"
#include "Testing/ItemTestFragments.h"
#include "Types/ItemInstanceFragments.h"
#include "Types/CGFItemTypes.h"

#if WITH_AUTOMATION_TESTS

// QA refinement R8: tooltips show an item's stats and wear (weapon durability was invisible; QA F5-07 was blocked).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FItemTooltip_AttributeNames, "ItemInventory.Tooltip.AttributeNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FItemTooltip_AttributeNames::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("MaxHealth"), UItemTooltipWidget::PrettyAttributeName(TEXT("MaxHealth")), FString(TEXT("Max Health")));
	TestEqual(TEXT("AttackPower"), UItemTooltipWidget::PrettyAttributeName(TEXT("AttackPower")), FString(TEXT("Attack Power")));
	TestEqual(TEXT("Defense"), UItemTooltipWidget::PrettyAttributeName(TEXT("Defense")), FString(TEXT("Defense")));
	TestEqual(TEXT("an acronym stays together"), UItemTooltipWidget::PrettyAttributeName(TEXT("MaxHPBonus")), FString(TEXT("Max HP Bonus")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FItemTooltip_FormatsStats, "ItemInventory.Tooltip.FormatsStats",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FItemTooltip_FormatsStats::RunTest(const FString& Parameters)
{
	// A worn iron sword: damage, speed, crit and current durability from the instance.
	UItemDefinition* Sword = NewObject<UItemDefinition>();
	UItemFragment_Weapon* Weapon = NewObject<UItemFragment_Weapon>(Sword);
	Weapon->BaseDamage = 18.f;
	Weapon->AttackSpeed = 1.f;
	Weapon->CritChance = 0.05f;
	Weapon->CritMultiplier = 2.f;
	UItemFragment_Durability* Durability = NewObject<UItemFragment_Durability>(Sword);
	Durability->MaxDurability = 50.f;
	Sword->Fragments.Add(Weapon);
	Sword->Fragments.Add(Durability);

	FItemInstance Worn;
	UInstanceFragment_DurabilityState* State = NewObject<UInstanceFragment_DurabilityState>();
	State->CurrentDurability = 37.f;
	Worn.InstanceFragments.Add(State);

	const FString SwordText = UItemTooltipWidget::FormatItemStats(Sword, Worn).ToString();
	TestTrue(TEXT("shows damage"), SwordText.Contains(TEXT("Damage 18")));
	TestTrue(TEXT("shows attack speed"), SwordText.Contains(TEXT("Attack speed 1.0")));
	TestTrue(TEXT("shows crit"), SwordText.Contains(TEXT("Critical 5% (x2)")));
	TestTrue(TEXT("shows the instance's durability"), SwordText.Contains(TEXT("Durability 37 / 50")));

	// A torch: durability is fuel seconds.
	UItemDefinition* Torch = NewObject<UItemDefinition>();
	UItemFragment_Durability* Fuel = NewObject<UItemFragment_Durability>(Torch);
	Fuel->MaxDurability = 600.f;
	Torch->Fragments.Add(Fuel);
	Torch->Fragments.Add(NewObject<UItemFragment_LightSource>(Torch));
	FItemInstance Burning;
	UInstanceFragment_DurabilityState* FuelState = NewObject<UInstanceFragment_DurabilityState>();
	FuelState->CurrentDurability = 570.f;
	Burning.InstanceFragments.Add(FuelState);
	TestTrue(TEXT("a light shows fuel time"), UItemTooltipWidget::FormatItemStats(Torch, Burning).ToString().Contains(TEXT("Fuel 9:30 / 10:00")));

	TestTrue(TEXT("no definition, no stats"), UItemTooltipWidget::FormatItemStats(nullptr, Worn).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FItemTooltip_UnknownFragment, "ItemInventory.Tooltip.UnknownFragment",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FItemTooltip_UnknownFragment::RunTest(const FString& Parameters)
{
	// An instance fragment the tooltip has no case of its own for (another plugin's, say a can's fuel) shows the line
	// the fragment gives for itself.
	UItemDefinition* Plain = NewObject<UItemDefinition>();
	FItemInstance Noted;
	UInstanceFragment_CustomDataMap* Data = NewObject<UInstanceFragment_CustomDataMap>();
	Data->SetValue(TEXT("Crafter"), TEXT("Ada"));
	Data->SetValue(TEXT("Kills"), TEXT("3"));
	Noted.InstanceFragments.Add(Data);
	TestEqual(TEXT("the fragment's own text is the item's one line"),
		UItemTooltipWidget::FormatItemStats(Plain, Noted).ToString(), Data->GetFragmentDisplayText().ToString());

	// A fragment with nothing to show adds no line, and neither does an empty place in the list.
	FItemInstance Silent;
	Silent.InstanceFragments.Add(NewObject<UInstanceFragment_TestSilent>());
	Silent.InstanceFragments.Add(nullptr);
	TestTrue(TEXT("an empty text adds no line"), UItemTooltipWidget::FormatItemStats(Plain, Silent).IsEmpty());

	// Durability keeps its one line ("Durability 37 / 50"), and the unknown fragment's line comes after it.
	UItemDefinition* Sword = NewObject<UItemDefinition>();
	UItemFragment_Durability* Durability = NewObject<UItemFragment_Durability>(Sword);
	Durability->MaxDurability = 50.f;
	Sword->Fragments.Add(Durability);
	FItemInstance Worn;
	UInstanceFragment_DurabilityState* State = NewObject<UInstanceFragment_DurabilityState>();
	State->CurrentDurability = 37.f;
	Worn.InstanceFragments.Add(State);
	Worn.InstanceFragments.Add(Data);
	const FString WornText = UItemTooltipWidget::FormatItemStats(Sword, Worn).ToString();
	TArray<FString> Lines;
	WornText.ParseIntoArrayLines(Lines);
	TestEqual(TEXT("two lines: the durability and the unknown fragment's"), Lines.Num(), 2);
	TestTrue(TEXT("the durability line is the tooltip's own"), Lines.Num() > 0 && Lines[0] == TEXT("Durability 37 / 50"));
	TestTrue(TEXT("the unknown fragment's line follows"), Lines.Num() > 1 && Lines[1] == Data->GetFragmentDisplayText().ToString());

	// A durability state on an item whose definition has no durability shows what it says for itself.
	FItemInstance Stray;
	Stray.InstanceFragments.Add(State);
	TestEqual(TEXT("a state with no definition fragment shows its own text"),
		UItemTooltipWidget::FormatItemStats(Plain, Stray).ToString(), State->GetFragmentDisplayText().ToString());
	return true;
}

#endif // WITH_AUTOMATION_TESTS
