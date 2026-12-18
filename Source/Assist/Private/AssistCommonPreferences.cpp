#include "AssistCommonPreferences.h"

#include "AssistCommonPreferencesDetails.h"
#include "Framework/Docking/TabManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Styling/AppStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STreeView.h"

#define LOCTEXT_NAMESPACE "AssistCommonPreferences"

namespace {
    const FName CommonPreferencesTabId("Assist.CommonPreferences");
    constexpr TCHAR CommonPreferencesConfigSection[] = TEXT("Assist.CommonPreferences");
    constexpr TCHAR CategoryWidthFractionKey[] = TEXT("CategoryWidthFraction");
    constexpr float DefaultCategoryWidthFraction = 0.20f;
    TWeakPtr<SDockTab> CommonPreferencesTab;

    enum class EPreferencesDomain {
        Project,
        Editor
    };

    struct FPreferencesItem;
    using FPreferencesItemPtr = TSharedPtr<FPreferencesItem>;

    struct FPreferencesItem {
        FText Label;
        TArray<FPreferencesItemPtr> Children;
        TSharedRef<SWidget> (*MakePage)() = nullptr;
        TSharedPtr<SWidget> Page = nullptr;
    };

    struct FPreferencesDomain {
        TArray<FPreferencesItemPtr> Categories;
        FPreferencesItemPtr SelectedPage;
    };

    class SCommonPreferences : public SCompoundWidget {
    public:
        SLATE_BEGIN_ARGS(SCommonPreferences) {}
        SLATE_END_ARGS()

        void Construct(const FArguments&) {
            Editor.SelectedPage = MakeShared<FPreferencesItem>(FPreferencesItem{
                LOCTEXT("Play", "Play"), {}, &AssistCommonPreferences::MakePlayDetails
            });
            Editor.Categories.Add(MakeShared<FPreferencesItem>(FPreferencesItem{
                LOCTEXT("LevelEditor", "Level Editor"), {Editor.SelectedPage}
            }));

            float CategoryWidthFraction = DefaultCategoryWidthFraction;
            if (GConfig) {
                GConfig->GetFloat(CommonPreferencesConfigSection, CategoryWidthFractionKey, CategoryWidthFraction, GEditorPerProjectIni);
            }
            if (!(CategoryWidthFraction > 0.0f && CategoryWidthFraction < 1.0f)) {
                CategoryWidthFraction = DefaultCategoryWidthFraction;
            }

            ChildSlot
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 4.0f, 0.0f, 4.0f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
                    [
                        MakeDomainButton(EPreferencesDomain::Editor, "EditorPreferences.TabIcon",
                            LOCTEXT("EditorPreferences", "Editor Preferences"))
                    ]
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        MakeDomainButton(EPreferencesDomain::Project, "ProjectSettings.TabIcon",
                            LOCTEXT("ProjectSettings", "Project Settings"))
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(1.0f).Padding(4.0f)
                [
                    SAssignNew(CategorySplitter, SSplitter)
                    .OnSplitterFinishedResizing(this, &SCommonPreferences::SaveCategoryWidth)
                    + SSplitter::Slot().Value(CategoryWidthFraction).MinSize(120.0f)
                    [
                        SNew(SBorder)
                        .BorderImage(FAppStyle::GetBrush("SettingsEditor.ListBorder"))
                        .Padding(8.0f)
                        [
                            SAssignNew(CategoryTree, STreeView<FPreferencesItemPtr>)
                            .TreeItemsSource(&Editor.Categories)
                            .TreeViewStyle(&FAppStyle::Get().GetWidgetStyle<FTableViewStyle>("SimpleListView"))
                            .SelectionMode(ESelectionMode::Single)
                            .ClearSelectionOnClick(false)
                            .OnIsSelectableOrNavigable_Static(&CanSelectPage)
                            .OnGenerateRow_Static(&MakeCategoryRow)
                            .OnGetChildren_Static(&GetCategoryChildren)
                            .OnSelectionChanged(this, &SCommonPreferences::OnPageSelected)
                        ]
                    ]
                    + SSplitter::Slot().Value(1.0f - CategoryWidthFraction)
                    [
                        SAssignNew(PageHost, SBox)
                    ]
                ]
            ];

            ShowDomain(EPreferencesDomain::Editor);
        }

    private:
        void SaveCategoryWidth() const {
            if (GConfig) {
                GConfig->SetFloat(CommonPreferencesConfigSection, CategoryWidthFractionKey,
                    CategorySplitter->SlotAt(0).GetSizeValue(), GEditorPerProjectIni);
                GConfig->Flush(false, GEditorPerProjectIni);
            }
        }

        TSharedRef<SWidget> MakeDomainButton(EPreferencesDomain Domain, FName IconName, const FText& Label) {
            return SNew(SCheckBox)
                .Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
                .Padding(FMargin(8.0f))
                .ToolTipText(Label)
                .AccessibleText(Label)
                .IsChecked_Lambda([this, Domain] {
                    return ActiveDomain == Domain ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                })
                .OnCheckStateChanged(this, &SCommonPreferences::OnDomainSelected, Domain)
                [
                    SNew(SImage).Image(FAppStyle::GetBrush(IconName))
                ];
        }

        static bool CanSelectPage(FPreferencesItemPtr Item) {
            return Item && Item->MakePage;
        }

        static TSharedRef<ITableRow> MakeCategoryRow(FPreferencesItemPtr Item, const TSharedRef<STableViewBase>& Owner) {
            const bool bIsCategory = !CanSelectPage(Item);
            const ISlateStyle& Style = FAppStyle::Get();

            return SNew(STableRow<FPreferencesItemPtr>, Owner)
                .Style(&Style, "SimpleTableView.Row")
                .ExpanderStyleSet(&Style)
                .ShowSelection(!bIsCategory)
                .Padding(Style.GetMargin(bIsCategory ? "CategoryTreeItem.Root.BackgroundPadding" : "CategoryTreeItem.BackgroundPadding"))
                [
                    SNew(STextBlock)
                    .Text(Item->Label)
                    .TextStyle(&Style, bIsCategory ? "CategoryTreeItem.Root.Text" : "CategoryTreeItem.Text")
                ];
        }

        static void GetCategoryChildren(FPreferencesItemPtr Item, TArray<FPreferencesItemPtr>& OutChildren) {
            OutChildren = Item->Children;
        }

        FPreferencesDomain& GetActiveDomain() {
            return ActiveDomain == EPreferencesDomain::Editor ? Editor : Project;
        }

        void OnDomainSelected(ECheckBoxState CheckState, EPreferencesDomain Domain) {
            if (CheckState == ECheckBoxState::Checked && Domain != ActiveDomain) {
                ShowDomain(Domain);
            }
        }

        void ShowDomain(EPreferencesDomain Domain) {
            CategoryTree->ClearSelection();
            ActiveDomain = Domain;
            FPreferencesDomain& Model = GetActiveDomain();
            CategoryTree->SetTreeItemsSource(&Model.Categories);
            for (const FPreferencesItemPtr& Category : Model.Categories) {
                CategoryTree->SetItemExpansion(Category, true);
            }

            if (Model.SelectedPage) {
                CategoryTree->SetSelection(Model.SelectedPage, ESelectInfo::Direct);
            } else {
                PageHost->SetContent(SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
                    [
                        SNew(STextBlock)
                        .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                        .Text(LOCTEXT("NoSettings", "No common settings in this section."))
                    ]);
            }
        }

        void OnPageSelected(FPreferencesItemPtr Item, ESelectInfo::Type) {
            if (CanSelectPage(Item)) {
                GetActiveDomain().SelectedPage = Item;
                if (!Item->Page) {
                    Item->Page = Item->MakePage();
                }
                PageHost->SetContent(Item->Page.ToSharedRef());
            }
        }

        EPreferencesDomain ActiveDomain = EPreferencesDomain::Editor;
        FPreferencesDomain Project;
        FPreferencesDomain Editor;
        TSharedPtr<SSplitter> CategorySplitter;
        TSharedPtr<STreeView<FPreferencesItemPtr>> CategoryTree;
        TSharedPtr<SBox> PageHost;
    };

    TSharedRef<SDockTab> SpawnCommonPreferences(const FSpawnTabArgs&) {
        const TSharedRef<SDockTab> Tab = SNew(SDockTab)
            .TabRole(ETabRole::NomadTab)
            [
                SNew(SCommonPreferences)
            ];
        CommonPreferencesTab = Tab;
        return Tab;
    }
}

void AssistCommonPreferences::Register() {
    FGlobalTabmanager::Get()->RegisterNomadTabSpawner(CommonPreferencesTabId, FOnSpawnTab::CreateStatic(&SpawnCommonPreferences))
        .SetDisplayName(LOCTEXT("CommonPreferences", "Common Preferences"))
        .SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "EditorPreferences.TabIcon"))
        .SetMenuType(ETabSpawnerMenuType::Hidden);
}

void AssistCommonPreferences::Shutdown() {
    if (const TSharedPtr<SDockTab> Tab = CommonPreferencesTab.Pin()) {
        Tab->SetContent(SNullWidget::NullWidget);
        Tab->RequestCloseTab();
    }
    CommonPreferencesTab.Reset();
    FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(CommonPreferencesTabId);
}

void AssistCommonPreferences::Invoke() {
    FGlobalTabmanager::Get()->TryInvokeTab(CommonPreferencesTabId);
}

#undef LOCTEXT_NAMESPACE
