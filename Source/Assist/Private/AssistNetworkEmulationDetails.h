#pragma once

#include "Templates/SharedPointer.h"

class IPropertyTypeCustomization;

namespace AssistNetworkEmulationDetails {
    TSharedRef<IPropertyTypeCustomization> MakeInstance();
}
