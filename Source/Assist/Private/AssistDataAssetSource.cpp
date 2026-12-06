#include "AssistDataAssetSource.h"

#include "AssetRegistry/AssetData.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/DataAsset.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

namespace {
    const FName SourceFilenameKey(TEXT("AssistDataAssetSourceFilename"));
    FDelegateHandle ExtraTagsHandle;

    const FString& GetStoredFilename(const UDataAsset& Asset) {
        return Asset.GetPackage()->GetMetaData().GetValue(&Asset, SourceFilenameKey);
    }

    void AddSourceFilenameTag(FAssetRegistryTagsContext Context) {
        const UDataAsset* Asset = Cast<UDataAsset>(Context.GetObject());
        if (!Asset || Context.IsCooking()) {
            return;
        }

        const FString& Filename = GetStoredFilename(*Asset);
        if (!Filename.IsEmpty()) {
            Context.AddTag({SourceFilenameKey, Filename, UObject::FAssetRegistryTag::TT_Hidden});
        }
    }
}

void AssistDataAssetSource::Startup() {
    ExtraTagsHandle = UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.AddStatic(&AddSourceFilenameTag);
}

void AssistDataAssetSource::Shutdown() {
    UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.Remove(ExtraTagsHandle);
    ExtraTagsHandle.Reset();
}

FString AssistDataAssetSource::GetFilename(const UDataAsset& Asset) {
    const FString& Filename = GetStoredFilename(Asset);
    return Filename.IsEmpty() ? FString() : UAssetImportData::ResolveImportFilename(Filename, Asset.GetPackage());
}

FString AssistDataAssetSource::GetFilename(const FAssetData& Asset) {
    if (const UDataAsset* LoadedAsset = Cast<UDataAsset>(Asset.FastGetAsset(/*bLoad=*/false))) {
        return GetFilename(*LoadedAsset);
    }

    FString Filename;
    if (Asset.GetTagValue(SourceFilenameKey, Filename) && !Filename.IsEmpty()) {
        return UAssetImportData::ResolveImportFilename(FStringView(Filename), Asset.PackageName.ToString());
    }
    return FString();
}

void AssistDataAssetSource::SetFilename(UDataAsset& Asset, const FString& Filename) {
    UPackage* Package = Asset.GetPackage();
    const FString StoredFilename = UAssetImportData::SanitizeImportFilename(Filename, Package);
    FMetaData& Metadata = Package->GetMetaData();
    if (Metadata.GetValue(&Asset, SourceFilenameKey) != StoredFilename) {
        Metadata.SetValue(&Asset, SourceFilenameKey, *StoredFilename);
        Asset.MarkPackageDirty();
    }
}
