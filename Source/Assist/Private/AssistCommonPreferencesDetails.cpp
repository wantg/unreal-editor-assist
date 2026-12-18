#include "AssistCommonPreferencesDetails.h"

#include "AssistNetworkEmulationDetails.h"
#include "AssistPreferenceRadio.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "DetailsViewArgs.h"
#include "IDetailCustomization.h"
#include "IDetailsView.h"
#include "Misc/TransactionObjectEvent.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Widgets/SCompoundWidget.h"

namespace {
    const FName PlayNetModeProperty("PlayNetMode");
    const FName OneProcessProperty("RunUnderOneProcess");
    const FName NumClientsProperty("PlayNumberOfClients");
    const FName NetworkEmulationProperty = GET_MEMBER_NAME_CHECKED(ULevelEditorPlaySettings, NetworkEmulationSettings);

    bool IsCommonPlayProperty(FName Name) {
        return Name == PlayNetModeProperty || Name == OneProcessProperty || Name == NumClientsProperty
            || Name == NetworkEmulationProperty;
    }

    bool IsVisiblePlayProperty(const FPropertyAndParent& Entry) {
        return IsCommonPlayProperty(Entry.Property.GetFName())
            || Entry.ParentProperties.ContainsByPredicate([](const FProperty* Parent) {
                return Parent->GetFName() == NetworkEmulationProperty;
            });
    }

    TSharedRef<SWidget> MakePlayerCountButtons(const TSharedRef<IPropertyHandle>& Property) {
        TArray<AssistPreferenceRadio::FOption> Options;
        for (int32 Count = 1; Count <= 10; ++Count) {
            Options.Add({Count, FText::AsNumber(Count), FText::GetEmpty()});
        }

        return AssistPreferenceRadio::Make(Options,
            TAttribute<int32>::CreateLambda([Property] {
                int32 Count = INDEX_NONE;
                Property->GetValue(Count);
                return Count;
            }),
            TDelegate<void(int32)>::CreateLambda([Property](int32 Count) {
                Property->SetValue(Count);
            }));
    }

    void SetCompactPropertyWidget(IDetailLayoutBuilder& Layout, const TSharedRef<IPropertyHandle>& Property,
        const TSharedRef<SWidget>& ValueWidget) {
        if (IDetailPropertyRow* Row = Layout.EditDefaultProperty(Property)) {
            Row->CustomWidget()
                .NameContent()
                [
                    Property->CreatePropertyNameWidget()
                ]
                .ValueContent()
                .HAlign(HAlign_Left)
                .MinDesiredWidth(0.0f)
                .MaxDesiredWidth(TOptional<float>())
                [
                    ValueWidget
                ];
        }
    }

    class FCommonPlayCustomization : public IDetailCustomization {
    public:
        static TSharedRef<IDetailCustomization> MakeInstance() {
            return MakeShared<FCommonPlayCustomization>();
        }

        void CustomizeDetails(IDetailLayoutBuilder& Layout) override {
            const TSharedRef<IPropertyHandle> NetMode = Layout.GetProperty(PlayNetModeProperty);
            const TSharedRef<IPropertyHandle> OneProcess = Layout.GetProperty(OneProcessProperty);
            const TSharedRef<IPropertyHandle> PlayerCount = Layout.GetProperty(NumClientsProperty);
            SetCompactPropertyWidget(Layout, NetMode, AssistPreferenceRadio::MakeEnum(*StaticEnum<EPlayNetMode>(), NetMode));
            SetCompactPropertyWidget(Layout, OneProcess, OneProcess->CreatePropertyValueWidget(false));
            SetCompactPropertyWidget(Layout, PlayerCount, MakePlayerCountButtons(PlayerCount));
        }
    };

    class SCommonPlayDetails : public SCompoundWidget {
    public:
        SLATE_BEGIN_ARGS(SCommonPlayDetails) {}
        SLATE_END_ARGS()

        void Construct(const FArguments&) {
            FDetailsViewArgs Args;
            Args.ViewIdentifier = TEXT("AssistCommonPreferencesPlay");
            Args.ExpansionPersistenceMethod = FDetailsViewArgs::EExpansionPersistenceMethod::PersistentPerViewIdentifier;
            Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
            Args.RightColumnMinWidth = 50.0f;
            Args.bHideSelectionTip = true;
            Args.bShowOptions = false;
            Args.bShowPropertyMatrixButton = false;

            auto& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
            const TSharedRef<IDetailsView> Details = PropertyEditor.CreateDetailView(Args);

            Details->RegisterInstancedCustomPropertyLayout(ULevelEditorPlaySettings::StaticClass(),
                FOnGetDetailCustomizationInstance::CreateStatic(&FCommonPlayCustomization::MakeInstance));
            Details->RegisterInstancedCustomPropertyTypeLayout("LevelEditorPlayNetworkEmulationSettings",
                FOnGetPropertyTypeCustomizationInstance::CreateStatic(&AssistNetworkEmulationDetails::MakeInstance));
            Details->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateStatic(&IsVisiblePlayProperty));
            Details->OnFinishedChangingProperties().AddSP(this, &SCommonPlayDetails::HandlePropertyChanged);
            Details->SetObject(GetMutableDefault<ULevelEditorPlaySettings>());

            FCoreUObjectDelegates::OnObjectTransacted.AddSP(this, &SCommonPlayDetails::HandleObjectTransacted);
            ChildSlot
            [
                Details
            ];
        }

        ~SCommonPlayDetails() override {
            FCoreUObjectDelegates::OnObjectTransacted.RemoveAll(this);
        }

    private:
        void HandlePropertyChanged(const FPropertyChangedEvent& Event) {
            if (IsCommonPlayProperty(Event.GetPropertyName()) || IsCommonPlayProperty(Event.GetMemberPropertyName())) {
                bEditedPlaySettings = true;
                GetMutableDefault<ULevelEditorPlaySettings>()->SaveConfig();
            }
        }

        void HandleObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event) const {
            if (bEditedPlaySettings && Object == GetDefault<ULevelEditorPlaySettings>()
                && Event.GetEventType() == ETransactionObjectEventType::UndoRedo
                && Event.GetChangedProperties().ContainsByPredicate(&IsCommonPlayProperty)) {
                Object->SaveConfig();
            }
        }

        bool bEditedPlaySettings = false;
    };
}

TSharedRef<SWidget> AssistCommonPreferences::MakePlayDetails() {
    return SNew(SCommonPlayDetails);
}
