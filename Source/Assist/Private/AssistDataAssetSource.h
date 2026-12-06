#pragma once

#include "Containers/UnrealString.h"

class UDataAsset;
struct FAssetData;

namespace AssistDataAssetSource {
    void Startup();
    void Shutdown();

    FString GetFilename(const UDataAsset& Asset);
    FString GetFilename(const FAssetData& Asset);
    void SetFilename(UDataAsset& Asset, const FString& Filename);
}
