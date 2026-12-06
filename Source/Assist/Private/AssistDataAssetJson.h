#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

class UDataAsset;

namespace AssistDataAssetJson {
bool Export(const UDataAsset& Asset, FString& OutJson, FText& OutError);
bool Import(UDataAsset& Asset, const FString& Json, FText& OutError);
}
