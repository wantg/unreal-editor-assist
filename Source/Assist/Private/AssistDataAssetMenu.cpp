#include "AssistDataAssetMenu.h"

#include "AssistDataAssetJson.h"
#include "AssistDataAssetSource.h"
#include "ContentBrowserMenuContexts.h"
#include "DesktopPlatformModule.h"
#include "Editor.h"
#include "EditorReimportHandler.h"
#include "Engine/DataAsset.h"
#include "FindSourceFileInExplorer.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformProcess.h"
#include "IDesktopPlatform.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "ToolMenu.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "AssistDataAssetMenu"

namespace {
    constexpr TCHAR JsonFileFilter[] = TEXT("JSON files (*.json)|*.json");
    const TArray<FString> SourceDataExtensions{TEXT(".xls"), TEXT(".xlsm"), TEXT(".csv"), TEXT(".json")};

    void ShowFileError(const FString& Filename, const FText& Error) {
        FMessageDialog::Open(EAppMsgType::Ok, FText::Format(
            LOCTEXT("FileError", "{0}\n\n{1}"), Error, FText::FromString(Filename)));
    }

    void ExportAsJson(const FToolMenuContext& MenuContext) {
        const UContentBrowserAssetContextMenuContext* Context =
            UContentBrowserAssetContextMenuContext::FindContextWithAssets(MenuContext);
        IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
        if (!Context || !Desktop) {
            return;
        }

        const void* ParentWindow = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
        for (const FAssetData& AssetData : Context->SelectedAssets) {
            const TStrongObjectPtr<UDataAsset> Asset(Cast<UDataAsset>(AssetData.GetAsset()));
            if (!Asset.IsValid()) {
                continue;
            }

            const FString Source = AssistDataAssetSource::GetFilename(*Asset);
            const FString DefaultName = (Source.IsEmpty() ? Asset->GetName() : FPaths::GetBaseFilename(Source)) + TEXT(".json");
            const FText Title = FText::Format(LOCTEXT("ExportTitle", "Export '{0}' as JSON..."), FText::FromString(Asset->GetName()));
            TArray<FString> Filenames;
            if (!Desktop->SaveFileDialog(ParentWindow, Title.ToString(), FPaths::GetPath(Source), DefaultName,
                    JsonFileFilter, EFileDialogFlags::None, Filenames) || Filenames.IsEmpty()) {
                continue;
            }

            const FString Filename = Filenames[0];
            FString Json;
            FText Error;
            if (!AssistDataAssetJson::Export(*Asset, Json, Error)) {
                ShowFileError(Filename, Error);
            } else if (!FFileHelper::SaveStringToFile(Json, *Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) {
                ShowFileError(Filename, LOCTEXT("WriteError", "Could not write the Data Asset JSON file."));
            }
        }
    }

    FString ChooseSourceFile(const UDataAsset& Asset, const FString& PreviousSource) {
        IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
        if (!Desktop) {
            return {};
        }

        const void* ParentWindow = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
        const FText Title = FText::Format(LOCTEXT("ChooseSource", "Choose a JSON source file for '{0}'"), FText::FromString(Asset.GetName()));
        TArray<FString> Filenames;
        if (Desktop->OpenFileDialog(ParentWindow, Title.ToString(), FPaths::GetPath(PreviousSource),
                FPaths::GetCleanFilename(PreviousSource), JsonFileFilter, EFileDialogFlags::None, Filenames) && !Filenames.IsEmpty()) {
            return Filenames[0];
        }
        return {};
    }

    void ReimportFromFile(UDataAsset& Asset, const FString& Filename) {
        FString Json;
        if (!FFileHelper::LoadFileToString(Json, *Filename)) {
            ShowFileError(Filename, LOCTEXT("ReadError", "Could not read the Data Asset JSON file."));
            return;
        }

        FReimportManager* ReimportManager = FReimportManager::Instance();
        ReimportManager->OnPreReimport().Broadcast(&Asset);
        FText Error;
        bool bImported;
        {
            FScopedTransaction Transaction(LOCTEXT("ReimportTransaction", "Reimport Data Asset"));
            bImported = AssistDataAssetJson::Import(Asset, Json, Error);
            if (bImported) {
                AssistDataAssetSource::SetFilename(Asset, Filename);
            } else {
                Transaction.Cancel();
            }
        }
        if (bImported && GEditor) {
            GEditor->BroadcastObjectReimported(&Asset);
        }
        ReimportManager->OnPostReimport().Broadcast(&Asset, bImported);

        if (!bImported) {
            ShowFileError(Filename, Error);
            return;
        }
        FNotificationInfo Info(FText::Format(LOCTEXT("ReimportSuccess", "Reimported '{0}' from '{1}'"),
            FText::FromString(Asset.GetName()), FText::FromString(FPaths::GetCleanFilename(Filename))));
        Info.ExpireDuration = 3.0f;
        Info.bUseLargeFont = false;
        if (const TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info)) {
            Notification->SetCompletionState(SNotificationItem::CS_Success);
        }
    }

    void Reimport(const FToolMenuContext& MenuContext, bool bChooseNewFile) {
        const UContentBrowserAssetContextMenuContext* Context =
            UContentBrowserAssetContextMenuContext::FindContextWithAssets(MenuContext);
        if (!Context || !Context->bCanBeModified || (bChooseNewFile && Context->SelectedAssets.Num() != 1)) {
            return;
        }

        for (const FAssetData& AssetData : Context->SelectedAssets) {
            const TStrongObjectPtr<UDataAsset> Asset(Cast<UDataAsset>(AssetData.GetAsset()));
            if (!Asset.IsValid()) {
                continue;
            }
            FString Filename = AssistDataAssetSource::GetFilename(*Asset);
            if (bChooseNewFile || (!Filename.IsEmpty() && !FPaths::FileExists(Filename))) {
                Filename = ChooseSourceFile(*Asset, Filename);
            }
            if (!Filename.IsEmpty()) {
                ReimportFromFile(*Asset, Filename);
            }
        }
    }

    TArray<FString> GetLinkedSources(const UContentBrowserAssetContextMenuContext& Context) {
        TArray<FString> Sources;
        for (const FAssetData& Asset : Context.SelectedAssets) {
            FString Filename = AssistDataAssetSource::GetFilename(Asset);
            if (!Filename.IsEmpty()) {
                Sources.AddUnique(MoveTemp(Filename));
            }
        }
        return Sources;
    }

    void OpenSourceLocation(const FToolMenuContext& MenuContext) {
        const UContentBrowserAssetContextMenuContext* Context =
            UContentBrowserAssetContextMenuContext::FindContextWithAssets(MenuContext);
        if (!Context) {
            return;
        }

        TSet<FString> Folders;
        for (const FString& Filename : GetLinkedSources(*Context)) {
            if (FPaths::FileExists(Filename)) {
                Folders.Add(FPaths::GetPath(Filename));
            }
        }
        for (const FString& Folder : Folders) {
            FPlatformProcess::ExploreFolder(*Folder);
        }
    }

    void OpenSourceData(const FToolMenuContext& MenuContext) {
        if (const UContentBrowserAssetContextMenuContext* Context =
                UContentBrowserAssetContextMenuContext::FindContextWithAssets(MenuContext)) {
            UE::AssetTools::ExecuteFindSourceFileInExplorer(GetLinkedSources(*Context), SourceDataExtensions);
        }
    }

    FToolUIAction MakeAction(const FToolMenuExecuteAction& Execute, bool bEnabled = true) {
        FToolUIAction Action(Execute);
        Action.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([bEnabled](const FToolMenuContext&) { return bEnabled; });
        return Action;
    }

    void AddDataActions(FToolMenuSection& Section) {
        const UContentBrowserAssetContextMenuContext* Context =
            UContentBrowserAssetContextMenuContext::FindContextWithAssets(Section.Context);
        if (!Context || !Context->CommonClass || !Context->CommonClass->IsChildOf<UDataAsset>()) {
            return;
        }

        TArray<FString> LinkedSources;
        bool bAllSourcesLinked = true;
        bool bAllSourcesExist = true;
        for (const FAssetData& Asset : Context->SelectedAssets) {
            FString Filename = AssistDataAssetSource::GetFilename(Asset);
            if (Filename.IsEmpty()) {
                bAllSourcesLinked = false;
                bAllSourcesExist = false;
            } else {
                bAllSourcesExist &= FPaths::FileExists(Filename);
                LinkedSources.AddUnique(MoveTemp(Filename));
            }
        }
        const bool bCanOpenSourceData = UE::AssetTools::CanExecuteFindSourceFileInExplorer(MoveTemp(LinkedSources), SourceDataExtensions);

        const int32 SelectedCount = Context->SelectedAssets.Num();
        const FName Style = FAppStyle::GetAppStyleSetName();
        const FSlateIcon ReimportIcon(Style, "Icons.Reimport");
        Section.AddMenuEntry("AssistDataAssetExportJson", LOCTEXT("ExportJson", "Export as JSON"),
            LOCTEXT("ExportJsonTip", "Export the selected data assets to JSON files."),
            FSlateIcon(), MakeAction(FToolMenuExecuteAction::CreateStatic(&ExportAsJson)));
        Section.AddMenuEntry("AssistDataAssetReimport", LOCTEXT("Reimport", "Reimport"),
            bAllSourcesLinked
                ? LOCTEXT("ReimportTip", "Reimport the selected data assets from their JSON source files.")
                : LOCTEXT("ReimportUnlinkedTip", "Use Reimport With New File to assign a JSON source file first."),
            ReimportIcon, MakeAction(FToolMenuExecuteAction::CreateStatic(&Reimport, false),
                Context->bCanBeModified && bAllSourcesLinked));
        Section.AddMenuEntry("AssistDataAssetReimportWithNewFile", LOCTEXT("ReimportWithNewFile", "Reimport With New File"),
            LOCTEXT("ReimportWithNewFileTip", "Choose a JSON file to import into the selected data asset and use as its source."),
            ReimportIcon, MakeAction(FToolMenuExecuteAction::CreateStatic(&Reimport, true), Context->bCanBeModified && SelectedCount == 1));
        Section.AddMenuEntry("AssistDataAssetOpenSourceLocation", LOCTEXT("OpenSourceLocation", "Open Source Location"),
            LOCTEXT("OpenSourceLocationTip", "Open the folders containing the selected data assets' JSON source files."),
            FSlateIcon(Style, "Icons.OpenSourceLocation"),
            MakeAction(FToolMenuExecuteAction::CreateStatic(&OpenSourceLocation), bAllSourcesExist));
        Section.AddMenuEntry("AssistDataAssetOpenSourceData", LOCTEXT("OpenSourceData", "Open Source Data"),
            LOCTEXT("OpenSourceDataTip", "Open the first matching source data file in an external editor (.xls, .xlsm, .csv, then .json)."),
            FSlateIcon(Style, "Icons.OpenInExternalEditor"),
            MakeAction(FToolMenuExecuteAction::CreateStatic(&OpenSourceData), bCanOpenSourceData));
    }
}

void AssistDataAssetMenu::Register() {
    UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UDataAsset::StaticClass());
    FToolMenuSection& Section = Menu->AddSection("AssistDataAssetActions", LOCTEXT("DataActions", "Data Actions"),
        FToolMenuInsert("GetAssetActions", EToolMenuInsertType::After));
    Section.AddDynamicEntry("AssistDataAssetActionsEntries", FNewToolMenuSectionDelegate::CreateStatic(&AddDataActions));
}

#undef LOCTEXT_NAMESPACE
