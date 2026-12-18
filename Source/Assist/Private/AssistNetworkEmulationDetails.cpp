#include "AssistNetworkEmulationDetails.h"

#include "AssistPreferenceRadio.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Engine/NetDriver.h"
#include "Engine/NetworkSettings.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyTypeCustomization.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "AssistNetworkEmulationDetails"

namespace {
    const FString CustomProfileName(TEXT("Custom"));

    bool IsNetworkEmulationAvailable() {
        const ULevelEditorPlaySettings* Settings = GetDefault<ULevelEditorPlaySettings>();
        int32 ClientCount = 1;
        EPlayNetMode NetMode = PIE_Standalone;
        Settings->GetPlayNumberOfClients(ClientCount);
        Settings->GetPlayNetMode(NetMode);
        return ClientCount > 1 || NetMode != PIE_Standalone || Settings->bLaunchSeparateServer;
    }

    void LoadPreset(const FString& ProfileName, FLevelEditorPlayNetworkEmulationSettings& Settings) {
        FPacketSimulationSettings Preset;
        Preset.LoadEmulationProfile(*ProfileName);

        FNetworkEmulationPacketSettings Outgoing;
        if (Preset.PktLag > 0) {
            Outgoing.MinLatency = FMath::Max(Preset.PktLag - Preset.PktLagVariance, 0);
            Outgoing.MaxLatency = FMath::Max(Outgoing.MinLatency, Preset.PktLag + Preset.PktLagVariance);
        } else if (Preset.PktLagMin > 0 || Preset.PktLagMax > 0) {
            Outgoing.MinLatency = Preset.PktLagMin;
            Outgoing.MaxLatency = Preset.PktLagMax;
        }
        Outgoing.PacketLossPercentage = Preset.PktLoss;

        FNetworkEmulationPacketSettings Incoming;
        Incoming.MinLatency = Preset.PktIncomingLagMin;
        Incoming.MaxLatency = Preset.PktIncomingLagMax;
        Incoming.PacketLossPercentage = Preset.PktIncomingLoss;

        Settings.OutPackets = Outgoing;
        Settings.InPackets = Incoming;
    }

    class FNetworkEmulationDetails : public IPropertyTypeCustomization {
    public:
        void CustomizeHeader(TSharedRef<IPropertyHandle> Property, FDetailWidgetRow& Row, IPropertyTypeCustomizationUtils&) override {
            EnabledHandle = Property->GetChildHandle(GET_MEMBER_NAME_CHECKED(FLevelEditorPlayNetworkEmulationSettings, bIsNetworkEmulationEnabled));
            Row
                .NameContent()[EnabledHandle->CreatePropertyNameWidget()]
                .ValueContent()[EnabledHandle->CreatePropertyValueWidget()]
                .IsEnabled(TAttribute<bool>::CreateStatic(&IsNetworkEmulationAvailable));
        }

        void CustomizeChildren(TSharedRef<IPropertyHandle> Property, IDetailChildrenBuilder& Children, IPropertyTypeCustomizationUtils&) override {
            const TSharedRef<IPropertyHandle> Target =
                Property->GetChildHandle(GET_MEMBER_NAME_CHECKED(FLevelEditorPlayNetworkEmulationSettings, EmulationTarget)).ToSharedRef();
            ProfileHandle = Property->GetChildHandle(GET_MEMBER_NAME_CHECKED(FLevelEditorPlayNetworkEmulationSettings, CurrentProfile));
            const TAttribute<bool> Editable = TAttribute<bool>::CreateSP(this, &FNetworkEmulationDetails::IsEnabled);

            Children.AddProperty(Target)
                .IsEnabled(Editable)
                .CustomWidget()
                .NameContent()[Target->CreatePropertyNameWidget()]
                .ValueContent().MaxDesiredWidth(TOptional<float>())
                [
                    AssistPreferenceRadio::MakeEnum(*StaticEnum<NetworkEmulationTarget>(), Target)
                ];

            const FText ProfileLabel = NSLOCTEXT("FLevelEditorPlayNetworkEmulationSettings", "NetworkEmulationProfileName", "Network Emulation Profile");
            Children.AddCustomRow(ProfileLabel)
                .IsEnabled(Editable)
                .NameContent()
                [
                    SNew(STextBlock)
                    .Text(ProfileLabel)
                    .Font(IDetailLayoutBuilder::GetDetailFont())
                ]
                .ValueContent().MaxDesiredWidth(TOptional<float>())
                [
                    MakeProfileOptions()
                ];

            Children.AddProperty(Property->GetChildHandle(GET_MEMBER_NAME_CHECKED(FLevelEditorPlayNetworkEmulationSettings, InPackets)).ToSharedRef())
                .IsEnabled(Editable);
            Children.AddProperty(Property->GetChildHandle(GET_MEMBER_NAME_CHECKED(FLevelEditorPlayNetworkEmulationSettings, OutPackets)).ToSharedRef())
                .IsEnabled(Editable);
        }

    private:
        bool IsEnabled() const {
            bool bEnabled = false;
            return EnabledHandle->GetValue(bEnabled) == FPropertyAccess::Success && bEnabled;
        }

        TSharedRef<SWidget> MakeProfileOptions() {
            TArray<AssistPreferenceRadio::FOption> Options;
            Profiles.Reset();
            for (const FNetworkEmulationProfileDescription& Profile : GetDefault<UNetworkSettings>()->NetworkEmulationProfiles) {
                Options.Add({Profiles.Add(Profile.ProfileName), FText::FromString(Profile.ProfileName), FText::FromString(Profile.ToolTip)});
            }
            Options.Add({Profiles.Add(CustomProfileName),
                NSLOCTEXT("FLevelEditorPlayNetworkEmulationSettings", "NetworkEmulationCustomProfile", "Custom"),
                NSLOCTEXT("FLevelEditorPlayNetworkEmulationSettings", "NetworkEmulationCustomProfileToolTip", "Customizable profile")});

            return AssistPreferenceRadio::Make(Options,
                TAttribute<int32>::CreateSP(this, &FNetworkEmulationDetails::GetSelectedProfile),
                TDelegate<void(int32)>::CreateSP(this, &FNetworkEmulationDetails::SelectProfile), 4);
        }

        int32 GetSelectedProfile() const {
            FString Profile;
            ProfileHandle->GetValue(Profile);
            return Profiles.IndexOfByKey(Profile);
        }

        void SelectProfile(int32 Index) {
            if (!Profiles.IsValidIndex(Index) || !ProfileHandle->IsEditable() || !IsEnabled()) {
                return;
            }

            ULevelEditorPlaySettings* Settings = GetMutableDefault<ULevelEditorPlaySettings>();
            FLevelEditorPlayNetworkEmulationSettings Emulation = Settings->NetworkEmulationSettings;
            const FString& ProfileName = Profiles[Index];
            if (Emulation.CurrentProfile == ProfileName) {
                return;
            }
            Emulation.CurrentProfile = ProfileName;
            if (ProfileName != CustomProfileName) {
                LoadPreset(ProfileName, Emulation);
            }

            // Apply the profile and its packet settings in one transaction. A
            // packet-field notification would switch the profile back to Custom.
            const FScopedTransaction Transaction(LOCTEXT("SelectProfile", "Change Network Emulation Profile"));
            ProfileHandle->NotifyPreChange();
            Settings->NetworkEmulationSettings = MoveTemp(Emulation);
            ProfileHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
            ProfileHandle->NotifyFinishedChangingProperties();
        }

        TSharedPtr<IPropertyHandle> EnabledHandle;
        TSharedPtr<IPropertyHandle> ProfileHandle;
        TArray<FString> Profiles;
    };
}

TSharedRef<IPropertyTypeCustomization> AssistNetworkEmulationDetails::MakeInstance() {
    return MakeShared<FNetworkEmulationDetails>();
}

#undef LOCTEXT_NAMESPACE
