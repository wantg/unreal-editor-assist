#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"

class IPropertyHandle;
class SWidget;
class UEnum;

namespace AssistPreferenceRadio {
    struct FOption {
        int32 Value;
        FText Label;
        FText ToolTip;
    };

    TSharedRef<SWidget> Make(const TArray<FOption>& Options, const TAttribute<int32>& Value,
        TDelegate<void(int32)> OnValueChanged, int32 MaxSegmentsPerLine = 0);

    TSharedRef<SWidget> MakeEnum(const UEnum& Enum, const TSharedRef<IPropertyHandle>& Property);
}
