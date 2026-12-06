#include "AssistDataAssetJson.h"

#include "Algo/AllOf.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/DataAsset.h"
#include "JsonObjectConverter.h"
#include "Serialization/JsonSerializer.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Package.h"
#include "UObject/PropertyOptional.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/TextProperty.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

#include <charconv>

#define LOCTEXT_NAMESPACE "AssistDataAssetJson"

namespace {
constexpr uint64 SkippedFlags = CPF_Deprecated | CPF_Transient | CPF_SkipSerialization;
constexpr int32 MaxInlineObjectLength = 96;

struct FInlineJsonPrintPolicy : TPrettyJsonPrintPolicy<TCHAR> {
    static void WriteLineTerminator(FArchive* Stream) {
        WriteSpace(Stream);
    }

    static void WriteTabs(FArchive*, int32) {}
};

struct FDataAssetJsonSerializerPolicy : FJsonSerializerPolicy_JsonObject {
    template <class CharType, class PrintPolicy>
    static bool SerializeIfObject(TArray<TSharedRef<FElement>>& ElementStack, TSharedRef<FElement>& Element,
        TJsonWriter<CharType, PrintPolicy>& Writer, bool bWriteValueOnly) {
        if (Element->Value->Type == EJson::Object && !Element->bHasBeenProcessed && Writer.GetCurrentElementType() != EJson::None) {
            const TSharedPtr<FJsonObject>& Object = Element->Value->AsObject();
            const bool bHasOnlyNumbersAndBooleans = Algo::AllOf(Object->Values, [](const auto& Field) {
                return Field.Value->Type == EJson::Number || Field.Value->Type == EJson::Boolean;
            });
            if (!Object->Values.IsEmpty() && bHasOnlyNumbersAndBooleans) {
                FString InlineJson;
                const auto InlineWriter = TJsonWriterFactory<TCHAR, FInlineJsonPrintPolicy>::Create(&InlineJson);
                if (FJsonSerializer::Serialize(Object, InlineWriter) && InlineJson.Len() <= MaxInlineObjectLength) {
                    if (bWriteValueOnly) {
                        Writer.WriteRawJSONValue(InlineJson);
                    } else {
                        Writer.WriteRawJSONValue(Element->Identifier, InlineJson);
                    }
                    return true;
                }
            }
        }
        return FJsonSerializerPolicy_JsonObject::SerializeIfObject(ElementStack, Element, Writer, bWriteValueOnly);
    }
};

bool IsDataProperty(const FProperty& Property) {
    const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(&Property);
    return !Property.HasAnyPropertyFlags(SkippedFlags)
        && !(Object && Object->PropertyClass->IsChildOf(UAssetImportData::StaticClass()))
        && !(Property.GetOwnerClass() == UPrimaryDataAsset::StaticClass() && Property.GetFName() == TEXT("AssetBundleData"));
}

FText InvalidValue(const FProperty& Property) {
    return FText::Format(LOCTEXT("InvalidValue", "Invalid JSON value for property '{0}'."), FText::FromString(Property.GetAuthoredName()));
}

bool CanClearWithNull(const FProperty& Property) {
    return Property.IsA<FObjectPropertyBase>() || Property.IsA<FInterfaceProperty>() || Property.IsA<FOptionalProperty>();
}

bool IsMapKey(const FProperty& Property) {
    const FMapProperty* Map = Property.GetOwner<FMapProperty>();
    return Map && Map->KeyProp == &Property;
}

template <typename Integer>
bool ImportInteger(const FJsonValue& Json, const FNumericProperty& Property, void* Value) {
    if (Json.Type != EJson::Number && !(Json.Type == EJson::String && IsMapKey(Property))) {
        return false;
    }
    const FString Number = Json.AsString();
    const FTCHARToUTF8 Utf8(*Number);
    const char* End = Utf8.Get() + Utf8.Length();
    Integer Parsed = 0;
    const std::from_chars_result Result = std::from_chars(Utf8.Get(), End, Parsed);
    if (Result.ec != std::errc() || Result.ptr != End || !Property.CanHoldValue(Parsed)) {
        return false;
    }
    Property.SetIntPropertyValue(Value, Parsed);
    return true;
}

bool ImportNumericValue(const FJsonValue& Json, const FNumericProperty& Property, void* Value) {
    if (Property.IsFloatingPoint()) {
        double Number = 0.0;
        if ((Json.Type != EJson::Number && !(Json.Type == EJson::String && IsMapKey(Property)))
            || !Json.TryGetNumber(Number) || !FMath::IsFinite(Number)
            || (Property.IsA<FFloatProperty>() && FMath::Abs(Number) > TNumericLimits<float>::Max())) {
            return false;
        }
        Property.SetFloatingPointPropertyValue(Value, Number);
        return true;
    }

    if (Property.IsA<FByteProperty>() || Property.IsA<FUInt16Property>() || Property.IsA<FUInt32Property>() || Property.IsA<FUInt64Property>()) {
        return ImportInteger<uint64>(Json, Property, Value);
    }
    return ImportInteger<int64>(Json, Property, Value);
}

bool HasExpectedType(const FJsonValue& Json, const FProperty& Property) {
    if (Property.IsA<FBoolProperty>()) {
        return Json.Type == EJson::Boolean
            || (IsMapKey(Property) && Json.Type == EJson::String && (Json.AsString() == TEXT("true") || Json.AsString() == TEXT("false")));
    }
    if (Property.IsA<FObjectProperty>()) {
        if (Json.Type == EJson::String) {
            return true;
        }
        if (Json.Type == EJson::Object) {
            const FObjectProperty& ObjectProperty = static_cast<const FObjectProperty&>(Property);
            FString ClassPath;
            if (!Json.AsObject()->HasField(TEXT("_ClassName"))) {
                return !ObjectProperty.PropertyClass->HasAnyClassFlags(CLASS_Abstract);
            }
            if (Json.AsObject()->TryGetStringField(TEXT("_ClassName"), ClassPath)) {
                const UClass* Class = FSoftClassPath(ClassPath).TryLoadClass<UObject>();
                return Class && Class->IsChildOf(ObjectProperty.PropertyClass) && !Class->HasAnyClassFlags(CLASS_Abstract);
            }
        }
        return false;
    }
    if (Property.IsA<FStrProperty>() || Property.IsA<FNameProperty>() || Property.IsA<FObjectPropertyBase>() || Property.IsA<FInterfaceProperty>()) {
        return Json.Type == EJson::String;
    }
    return true;
}

bool PrepareInstancedStruct(const FJsonObject& Json, const FProperty& Property, FInstancedStruct& Instance) {
    if (Json.Values.IsEmpty()) {
        Instance.Reset();
        return true;
    }

    FString StructPath;
    if (!Json.TryGetStringField(TEXT("_structType"), StructPath)) {
        return !Json.HasField(TEXT("_structType")) && Instance.IsValid();
    }
    const UScriptStruct* Struct = FindObject<UScriptStruct>(nullptr, *StructPath);
    if (!Struct && StructPath.StartsWith(TEXT("/"))) {
        Struct = LoadObject<UScriptStruct>(nullptr, *StructPath);
    }
    if (!Struct) {
        return false;
    }

    const FString& BasePath = Property.GetOwnerProperty()->GetMetaData(TEXT("BaseStruct"));
    if (!BasePath.IsEmpty()) {
        const UScriptStruct* Base = UClass::TryFindTypeSlow<UScriptStruct>(BasePath);
        if (!Base || !Struct->IsChildOf(Base)) {
            return false;
        }
    }

    if (Instance.GetScriptStruct() != Struct) {
        Instance.InitializeAs(Struct);
    }
    return true;
}

bool MoveImportedSubobjects(UDataAsset& Staging, UDataAsset& Asset, const TArray<UObject*>& DefaultSubobjects, FText& OutError) {
    constexpr ERenameFlags RenameFlags = REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty;
    TArray<UObject*> Subobjects;
    GetObjectsWithOuter(&Staging, Subobjects, EGetObjectsFlags::None);
    TArray<TPair<UObject*, FName>> MovedObjects;
    for (UObject* Subobject : Subobjects) {
        if (DefaultSubobjects.Contains(Subobject)) {
            continue;
        }
        const FName OldName = Subobject->GetFName();
        const FName Name = MakeUniqueObjectName(&Asset, Subobject->GetClass());
        if (!Subobject->Rename(*Name.ToString(), &Asset, RenameFlags)) {
            for (const auto& Moved : MovedObjects) {
                Moved.Key->Rename(*Moved.Value.ToString(), &Staging, RenameFlags);
            }
            OutError = FText::Format(LOCTEXT("MoveSubobjectFailed", "Could not attach imported object '{0}' to the Data Asset."), FText::FromName(OldName));
            return false;
        }
        MovedObjects.Emplace(Subobject, OldName);
    }
    return true;
}
}

bool AssistDataAssetJson::Export(const UDataAsset& Asset, FString& OutJson, FText& OutError) {
    OutJson.Reset();
    OutError = FText::GetEmpty();
    const FJsonObjectConverter::CustomExportCallback ExportValue = FJsonObjectConverter::CustomExportCallback::CreateLambda(
        [&OutError](FProperty* Property, const void* Value) -> TSharedPtr<FJsonValue> {
            if (!IsDataProperty(*Property)) {
                return MakeShared<FJsonValueNull>();
            }
            const FNumericProperty* Numeric = CastField<FNumericProperty>(Property);
            if (Numeric && Numeric->IsInteger() && !Numeric->IsEnum()) {
                FString Number;
                Property->ExportTextItem_Direct(Number, Value, nullptr, nullptr, PPF_None);
                return MakeShared<FJsonValueNumberString>(MoveTemp(Number));
            }
            if (Numeric && Numeric->IsFloatingPoint() && !FMath::IsFinite(Numeric->GetFloatingPointPropertyValue(Value))) {
                OutError = InvalidValue(*Property);
                return MakeShared<FJsonValueNull>();
            }
            return nullptr;
        });

    const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
    const EJsonObjectConversionFlags Flags = EJsonObjectConversionFlags::SkipStandardizeCase;
    if (!FJsonObjectConverter::UStructToJsonObject(Asset.GetClass(), &Asset, Object, 0, SkippedFlags, &ExportValue, Flags)) {
        OutError = LOCTEXT("ExportFailed", "Could not export the Data Asset properties.");
        return false;
    }
    if (!OutError.IsEmpty()) {
        return false;
    }

    for (TFieldIterator<FProperty> It(Asset.GetClass()); It; ++It) {
        const FProperty& Property = **It;
        const FString Name = Property.GetAuthoredName();
        if (!IsDataProperty(Property)) {
            Object->RemoveField(Name);
        } else if (Property.IsA<FOptionalProperty>() && !Object->HasField(Name)) {
            Object->SetField(Name, MakeShared<FJsonValueNull>());
        }
    }

    if (!TJsonSerializer<FDataAssetJsonSerializerPolicy>::Serialize(Object, TJsonWriterFactory<>::Create(&OutJson))) {
        OutError = LOCTEXT("WriteJsonFailed", "Could not write the Data Asset as JSON.");
        return false;
    }
    return true;
}

bool AssistDataAssetJson::Import(UDataAsset& Asset, const FString& Json, FText& OutError) {
    OutError = FText::GetEmpty();
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
    TSharedPtr<FJsonObject> Object;
    if (!FJsonSerializer::Deserialize(Reader, Object, FJsonSerializer::EFlags::StoreNumbersAsStrings) || !Object.IsValid()) {
        OutError = FText::Format(LOCTEXT("ReadJsonFailed", "Expected a JSON object. {0}"), FText::FromString(Reader->GetErrorMessage()));
        return false;
    }

    TMap<FString, FProperty*> Properties;
    for (TFieldIterator<FProperty> It(Asset.GetClass()); It; ++It) {
        if (IsDataProperty(**It)) {
            Properties.Add(It->GetAuthoredName(), *It);
        }
    }

    // Deserialize into an object with the same layout and leave the asset intact if any property fails.
    const TStrongObjectPtr<UDataAsset> Staging(NewObject<UDataAsset>(GetTransientPackage(), Asset.GetClass(), NAME_None, RF_Transient));
    TArray<UObject*> DefaultSubobjects;
    GetObjectsWithOuter(Staging.Get(), DefaultSubobjects, EGetObjectsFlags::None);
    TArray<FProperty*> ImportedProperties;
    for (const auto& Field : Object->Values) {
        const FString FieldName(*Field.Key);
        FProperty* const* FoundProperty = Properties.Find(FieldName);
        if (!FoundProperty) {
            OutError = FText::Format(LOCTEXT("UnknownProperty", "The Data Asset has no importable property named '{0}'."), FText::FromString(FieldName));
            return false;
        }

        FProperty* Property = *FoundProperty;
        ImportedProperties.Add(Property);
        if (Field.Value->IsNull()) {
            if (!CanClearWithNull(*Property) || Property->ArrayDim != 1 || Property->HasAnyPropertyFlags(CPF_NonNullable)) {
                OutError = InvalidValue(*Property);
                return false;
            }
            Property->ClearValue_InContainer(Staging.Get());
            continue;
        }
        if (Property->ArrayDim > 1 && (Field.Value->Type != EJson::Array || Field.Value->AsArray().Num() != Property->ArrayDim)) {
            OutError = InvalidValue(*Property);
            return false;
        }
        if (Field.Value->Type == EJson::Array && Property->ArrayDim == 1 && !Property->IsA<FArrayProperty>() && !Property->IsA<FSetProperty>()) {
            OutError = InvalidValue(*Property);
            return false;
        }
        Property->CopyCompleteValue_InContainer(Staging.Get(), &Asset);
    }

    FText ConversionError;
    const FJsonObjectConverter::CustomImportCallback ImportValue = FJsonObjectConverter::CustomImportCallback::CreateLambda(
        [&ConversionError](const TSharedPtr<FJsonValue>& JsonValue, FProperty* Property, void* Value) {
            if (!IsDataProperty(*Property) || !ConversionError.IsEmpty()) {
                return true;
            }
            if (const FTextProperty* TextProperty = CastField<FTextProperty>(Property); TextProperty && JsonValue->Type == EJson::String) {
                TextProperty->SetPropertyValue(Value, FText::FromString(JsonValue->AsString()));
                return true;
            }
            if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property); Numeric && (!Numeric->IsEnum() || JsonValue->Type != EJson::String)) {
                if (!ImportNumericValue(*JsonValue, *Numeric, Value)) {
                    ConversionError = InvalidValue(*Property);
                }
                return true;
            }
            if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property); Enum && JsonValue->Type != EJson::String) {
                if (!ImportNumericValue(*JsonValue, *Enum->GetUnderlyingProperty(), Value)) {
                    ConversionError = InvalidValue(*Property);
                }
                return true;
            }
            if (const FStructProperty* Struct = CastField<FStructProperty>(Property); Struct && Struct->Struct == FInstancedStruct::StaticStruct() && JsonValue->Type == EJson::Object) {
                if (!PrepareInstancedStruct(*JsonValue->AsObject(), *Property, *static_cast<FInstancedStruct*>(Value))) {
                    ConversionError = InvalidValue(*Property);
                    return true;
                }
            }
            if (!HasExpectedType(*JsonValue, *Property)) {
                ConversionError = InvalidValue(*Property);
                return true;
            }
            return false;
        });

    if (!FJsonObjectConverter::JsonObjectToUStruct(Object.ToSharedRef(), Asset.GetClass(), Staging.Get(), 0, SkippedFlags, false, &OutError, &ImportValue)) {
        return false;
    }
    if (!ConversionError.IsEmpty()) {
        OutError = MoveTemp(ConversionError);
        return false;
    }

    if (!ImportedProperties.IsEmpty()) {
        // Move the JSON converter's new instanced objects before publishing references to them.
        if (!MoveImportedSubobjects(*Staging.Get(), Asset, DefaultSubobjects, OutError)) {
            return false;
        }
        Asset.SetFlags(RF_Transactional);
        Asset.Modify();
        Asset.PreEditChange(nullptr);
        for (FProperty* Property : ImportedProperties) {
            Property->CopyCompleteValue_InContainer(&Asset, Staging.Get());
        }
        Asset.PostEditChange();
        Asset.MarkPackageDirty();
    }
    return true;
}

#undef LOCTEXT_NAMESPACE
