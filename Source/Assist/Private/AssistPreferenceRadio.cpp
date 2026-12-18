#include "AssistPreferenceRadio.h"

#include "PropertyHandle.h"
#include "UObject/Class.h"
#include "Widgets/Input/SSegmentedControl.h"

TSharedRef<SWidget> AssistPreferenceRadio::Make(const TArray<FOption>& Options, const TAttribute<int32>& Value,
    TDelegate<void(int32)> OnValueChanged, int32 MaxSegmentsPerLine) {
    const TSharedRef<SSegmentedControl<int32>> Control = SNew(SSegmentedControl<int32>)
        .UniformPadding(FMargin(6.0f, 3.0f))
        .MaxSegmentsPerLine(MaxSegmentsPerLine)
        .Value(Value)
        .OnValueChanged(MoveTemp(OnValueChanged));

    for (const FOption& Option : Options) {
        Control->AddSlot(Option.Value, false)
            .Text(Option.Label)
            .ToolTip(Option.ToolTip.IsEmpty() ? Option.Label : Option.ToolTip);
    }
    Control->RebuildChildren();
    return Control;
}

TSharedRef<SWidget> AssistPreferenceRadio::MakeEnum(const UEnum& Enum, const TSharedRef<IPropertyHandle>& Property) {
    TArray<FOption> Options;
    for (int32 Index = 0; Index < Enum.NumEnums() - 1; ++Index) {
        if (!Enum.HasMetaData(TEXT("Hidden"), Index) && !Enum.HasMetaData(TEXT("Spacer"), Index)) {
            Options.Add({
                static_cast<int32>(Enum.GetValueByIndex(Index)),
                Enum.GetDisplayNameTextByIndex(Index),
                Enum.GetToolTipTextByIndex(Index)
            });
        }
    }

    return Make(Options, TAttribute<int32>::CreateLambda([Property]() {
        uint8 Value = 0;
        return Property->GetValue(Value) == FPropertyAccess::Success ? static_cast<int32>(Value) : INDEX_NONE;
    }), TDelegate<void(int32)>::CreateLambda([Property](int32 Value) {
        Property->SetValue(static_cast<uint8>(Value));
    }));
}
