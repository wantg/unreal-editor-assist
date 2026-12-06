#if WITH_DEV_AUTOMATION_TESTS
#include "AssistDataAssetJson.h"
#include "ContentBrowserMenuContexts.h"
#include "Engine/DataTable.h"
#include "Engine/PrimaryAssetLabel.h"
#include "Materials/MaterialAggregate.h"
#include "Misc/AutomationTest.h"
#include "ToolMenus.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssistDataAssetJsonTest, "Assist.DataAssets.JsonRoundTrip",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssistDataAssetJsonTest::RunTest(const FString& Parameters) {
    const TStrongObjectPtr<UPrimaryAssetLabel> Source(NewObject<UPrimaryAssetLabel>(GetTransientPackage(), NAME_None, RF_Transient));
    const TStrongObjectPtr<UPrimaryAssetLabel> Target(NewObject<UPrimaryAssetLabel>(GetTransientPackage(), NAME_None, RF_Transient));
    const FSoftObjectPath Reference(TEXT("/Game/AssistTestReference.AssistTestReference"));
    Source->Rules.Priority = 17;
    Source->bIsRuntimeLabel = true;
    Source->ExplicitAssets.Emplace(Reference);
    Source->AssetCollection.CollectionName = FName(*FString::ChrN(128, TEXT('A')));

    FString Json;
    FText Error;
    if (!AssistDataAssetJson::Export(*Source.Get(), Json, Error)) {
        AddError(FString::Printf(TEXT("Could not export DataAsset JSON. %s"), *Error.ToString()));
        return false;
    }
    TestTrue(TEXT("An object with a string-valued enum uses multiline indentation"),
        Json.Contains(FString(TEXT("\"Rules\":")) + LINE_TERMINATOR));
    if (!AssistDataAssetJson::Import(*Target.Get(), Json, Error)) {
        AddError(FString::Printf(TEXT("Could not read exported DataAsset JSON. %s"), *Error.ToString()));
        return false;
    }
    TestEqual(TEXT("The nested asset rules round-trip"), Target->Rules.Priority, 17);
    TestTrue(TEXT("The runtime label flag round-trips"), Target->bIsRuntimeLabel);
    TestEqual(TEXT("The long collection name round-trips"), Target->AssetCollection.CollectionName, Source->AssetCollection.CollectionName);
    TestTrue(TEXT("The soft asset reference round-trips"),
        Target->ExplicitAssets.Num() == 1 && Target->ExplicitAssets[0].ToSoftObjectPath() == Reference);

    if (!TestTrue(TEXT("A JSON document can update a single property"),
            AssistDataAssetJson::Import(*Target.Get(), TEXT("{\"bIsRuntimeLabel\":false}"), Error))) {
        return false;
    }
    TestFalse(TEXT("The specified property is updated"), Target->bIsRuntimeLabel);
    TestEqual(TEXT("An omitted property retains its value"), Target->Rules.Priority, 17);

    Target->bLabelAssetsInMyDirectory = false;
    TestFalse(TEXT("An invalid property type rejects the document"),
        AssistDataAssetJson::Import(*Target.Get(), TEXT("{\"bLabelAssetsInMyDirectory\":true,\"bIsRuntimeLabel\":[]}"), Error));
    TestFalse(TEXT("The failed import leaves the earlier valid property intact"), Target->bLabelAssetsInMyDirectory);
    TestFalse(TEXT("The failed import leaves the invalid property intact"), Target->bIsRuntimeLabel);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssistDataAssetNumericStructFormatTest, "Assist.DataAssets.NumericStructFormat",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssistDataAssetNumericStructFormatTest::RunTest(const FString& Parameters) {
    const TStrongObjectPtr<UMaterialAggregate> Source(NewObject<UMaterialAggregate>(GetTransientPackage(), NAME_None, RF_Transient));
    const TStrongObjectPtr<UMaterialAggregate> Target(NewObject<UMaterialAggregate>(GetTransientPackage(), NAME_None, RF_Transient));
    const FVector4f ShortVector(1.0f, 2.0f, 3.0f, 4.0f);
    const FVector4f LongVector(-123.456f, -123.456f, -123.456f, -123.456f);
    Source->Attributes.AddDefaulted_GetRef().DefaultValue = ShortVector;
    Source->Attributes.AddDefaulted_GetRef().DefaultValue = LongVector;

    FString Json;
    FText Error;
    if (!AssistDataAssetJson::Export(*Source, Json, Error)) {
        AddError(Error.ToString());
        return false;
    }
    TArray<FString> JsonLines;
    Json.ParseIntoArrayLines(JsonLines);
    TestTrue(TEXT("A short numeric struct stays on one line"), JsonLines.ContainsByPredicate([](const FString& Line) {
        return Line.Contains(TEXT("\"DefaultValue\": { "))
            && Line.Contains(TEXT("\"X\": 1")) && Line.Contains(TEXT("\"Y\": 2"))
            && Line.Contains(TEXT("\"Z\": 3")) && Line.Contains(TEXT("\"W\": 4")) && Line.Contains(TEXT(" }"));
    }));
    TestTrue(TEXT("A numeric struct above 96 characters uses multiline indentation"),
        Json.Contains(FString(TEXT("\"DefaultValue\":")) + LINE_TERMINATOR));
    if (!AssistDataAssetJson::Import(*Target, Json, Error)) {
        AddError(Error.ToString());
        return false;
    }
    TestTrue(TEXT("Both vector layouts round-trip exactly"), Target->Attributes.Num() == 2
        && Target->Attributes[0].DefaultValue == ShortVector && Target->Attributes[1].DefaultValue == LongVector);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssistDataAssetMenuTest, "Assist.DataAssets.ContentBrowserMenu",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssistDataAssetMenuTest::RunTest(const FString& Parameters) {
    UToolMenus* Menus = UToolMenus::Get();
    const FName MenuName(TEXT("ContentBrowser.AssetContextMenu.DataAsset"));
    const FName SectionName(TEXT("AssistDataAssetActions"));
    if (!TestNotNull(TEXT("DataAsset actions are registered on startup"), Menus->FindMenu(MenuName))) {
        return false;
    }

    const TStrongObjectPtr<UContentBrowserAssetContextMenuContext> Selection(NewObject<UContentBrowserAssetContextMenuContext>());
    const TStrongObjectPtr<UPrimaryAssetLabel> Label(NewObject<UPrimaryAssetLabel>(GetTransientPackage(), NAME_None, RF_Transient));
    const TStrongObjectPtr<UDataTable> Table(NewObject<UDataTable>(GetTransientPackage(), NAME_None, RF_Transient));
    Selection->CommonClass = Label->GetClass();
    Selection->SelectedAssets.Emplace(Label.Get(), FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering);
    Selection->bCanBeModified = true;
    FToolMenuContext Context;
    Context.AddObject(Selection.Get());

    const FToolMenuSection* Actions = Menus->GenerateMenu(MenuName, Context)->FindSection(SectionName);
    if (!TestNotNull(TEXT("A DataAsset subclass supplies the actions section"), Actions)) {
        return false;
    }
    TestEqual(TEXT("The DataAsset section contains five actions"), Actions->Blocks.Num(), 5);
    for (const FName Action : {FName(TEXT("AssistDataAssetExportJson")), FName(TEXT("AssistDataAssetReimport")),
            FName(TEXT("AssistDataAssetReimportWithNewFile")), FName(TEXT("AssistDataAssetOpenSourceLocation")),
            FName(TEXT("AssistDataAssetOpenSourceData"))}) {
        TestNotNull(Action.ToString(), Actions->FindEntry(Action));
    }

    Selection->CommonClass = Table->GetClass();
    Selection->SelectedAssets.Reset();
    Selection->SelectedAssets.Emplace(Table.Get(), FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering);
    const FToolMenuSection* OtherActions = Menus->GenerateMenu(MenuName, Context)->FindSection(SectionName);
    TestTrue(TEXT("A DataTable selection receives no DataAsset actions"), !OtherActions || OtherActions->Blocks.IsEmpty());
    return true;
}
#endif
