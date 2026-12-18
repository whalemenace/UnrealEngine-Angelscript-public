
#include "AngelscriptType.h"

#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "ClassGenerator/ASClass.h"
#include "ClassGenerator/ASStruct.h"
#include "Binds/Helper_AngelscriptArguments.h"

#include "UObject/UnrealType.h"

#include "AngelscriptInclude.h"
#include "AngelscriptSettings.h"

#include "StartAngelscriptHeaders.h"
#include "as_context.h"
#include "as_datatype.h"
#include "as_objecttype.h"
#include "as_scriptengine.h"
#include "EndAngelscriptHeaders.h"

void* FAngelscriptType::TAG_UserData_Delegate = (void*)(SIZE_T*)0x1;
void* FAngelscriptType::TAG_UserData_Multicast_Delegate = (void*)(SIZE_T*)0x2;

FAngelscriptType* FAngelscriptType::TYPE_UObject = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_UStruct = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_UEnum = nullptr;

FAngelscriptType* FAngelscriptType::TYPE_WeakObjectPtr = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_TObjectPtr = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_TSubclassOf = nullptr;

FAngelscriptType* FAngelscriptType::TYPE_bool = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_int8 = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_int16 = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_int32 = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_int64 = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_uint8 = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_uint16 = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_uint32 = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_uint64 = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_float32 = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_float64 = nullptr;

FAngelscriptType* FAngelscriptType::TYPE_Delegate = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_MulticastDelegate = nullptr;
FAngelscriptType* FAngelscriptType::TYPE_SparseDelegate = nullptr;

FAngelscriptType* FAngelscriptType::TYPE_FloatParamExtendedToDouble = nullptr;

class asITypeInfo* FAngelscriptType::ArrayTemplateTypeInfo = nullptr;
class asITypeInfo* FAngelscriptType::DelegateTypeInfo = nullptr;
class asITypeInfo* FAngelscriptType::MulticastTypeInfo = nullptr;

FString FAngelscriptType::GetBoundClassName(UClass* Class)
{
	FString Name = Class->GetPrefixCPP();
	Name += Class->GetName();
	return Name;
}

struct FAngelscriptTypeDatabase
{
	TCompactMap<asCTypeInfo*, FAngelscriptType*> RegisteredTypesByTypeInfo;
	TArray<FAngelscriptType::FTypeFinder> TypeFinders;
	TArray<FAngelscriptType*> TypesImplementingProperties;
	TArray<FAngelscriptType*> TypesImplementingUStructs;

	static FAngelscriptTypeDatabase& Get()
	{
		static FAngelscriptTypeDatabase Database;
		return Database;
	}
};

void FAngelscriptType::RegisterTypeFinder(FTypeFinder Finder)
{
	auto& Database = FAngelscriptTypeDatabase::Get();
	Database.TypeFinders.Add(Finder);
}

const TArray<FAngelscriptType*>& FAngelscriptType::GetCustomTypesImplementingUStructs()
{
	return FAngelscriptTypeDatabase::Get().TypesImplementingUStructs;
}

void FAngelscriptType::Register(FAngelscriptBinds& Binds, FAngelscriptType* Type)
{
	auto& Database = FAngelscriptTypeDatabase::Get();

	asCTypeInfo* TypeInfo = (asCTypeInfo*)Binds.GetTypeInfo();
	if (TypeInfo != nullptr)
		Database.RegisteredTypesByTypeInfo.Add(TypeInfo, Type);

	if (Type->CanQueryPropertyType())
	{
		Database.TypesImplementingProperties.Add(Type);
	}

	if (Type->GetUnrealStruct(FAngelscriptTypeUsage()) != nullptr)
	{
		Database.TypesImplementingUStructs.Add(Type);
	}
}

void FAngelscriptType::RegisterWithoutTypeInfo(FAngelscriptType* Type)
{
	auto& Database = FAngelscriptTypeDatabase::Get();

	if (Type->CanQueryPropertyType())
	{
		Database.TypesImplementingProperties.Add(Type);
	}

	if (Type->GetUnrealStruct(FAngelscriptTypeUsage()) != nullptr)
	{
		Database.TypesImplementingUStructs.Add(Type);
	}
}

FString FAngelscriptType::GetAngelscriptDeclaration(const FAngelscriptTypeUsage& Usage, EAngelscriptDeclarationMode Mode) const
{
	FString Decl = GetAngelscriptTypeName(Usage);
	if (Usage.SubTypes.Num() != 0)
	{
		Decl += TEXT("<");
		for(int32 i = 0, Num = Usage.SubTypes.Num(); i < Num; ++i)
		{
			if (i != 0)
				Decl += TEXT(", ");

			EAngelscriptDeclarationMode InnerMode = Mode;
			if (Mode == EAngelscriptDeclarationMode::MemberVariable)
				InnerMode = EAngelscriptDeclarationMode::MemberVariable_InContainer;

			Decl += Usage.SubTypes[i].GetAngelscriptDeclaration(InnerMode);
		}
		Decl += TEXT(">");
	}
	return Decl;
}

FString FAngelscriptTypeUsage::GetAngelscriptDeclaration(FAngelscriptType::EAngelscriptDeclarationMode Mode) const
{
	if (Type == nullptr)
		return TEXT("void");

	FString Decl;
	if (bIsConst)
		Decl += TEXT("const ");
	Decl += Type->GetAngelscriptDeclaration(*this, Mode);
	if (bIsReference)
		Decl += TEXT("&");
	return Decl;
}

UClass* FAngelscriptTypeUsage::GetClass() const
{
	if (Type == nullptr)
		return nullptr;

	UClass* Class = Type->GetClass(*this);
	if (Class != nullptr)
		return Class;

	return nullptr;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromProperty(FProperty* Property)
{
	FAngelscriptTypeUsage Usage;

	// Query any Type Finders that were registered for a type
	auto& Database = FAngelscriptTypeDatabase::Get();
	for (auto TypeFinder : Database.TypeFinders)
	{
		if (TypeFinder(Property, Usage))
			break;
	}

	if (!Usage.IsValid())
	{
		for (auto Type : Database.TypesImplementingProperties)
		{
			if (Type->MatchesProperty(Usage, Property, FAngelscriptType::EPropertyMatchType::TypeFinder))
			{
				Usage.Type = Type;
				break;
			}
		}
	}

	if (Property->HasAnyPropertyFlags(CPF_ConstParm) || (Property->AngelscriptPropertyFlags & APF_CppConst) != 0)
		Usage.bIsConst = true;

	if ((Property->AngelscriptPropertyFlags & APF_RuntimeGenerated) != 0)
	{
		if (Property->HasAnyPropertyFlags(CPF_ReferenceParm))
			Usage.bIsReference = true;
	}
	else
	{
		// C++ Properties ignore CPF_ReferenceParm and use the C++ declaration instead, because some functions have it set incorrectly
		if ((Property->AngelscriptPropertyFlags & APF_CppRef) != 0)
			Usage.bIsReference = true;
	}

	return Usage;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromProperty(class asITypeInfo* ScriptType, int32 PropertyIndex)
{
	int TypeId;
	ScriptType->GetProperty(PropertyIndex, nullptr, &TypeId);

	return FAngelscriptTypeUsage::FromTypeId(TypeId);
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromReturn(asIScriptFunction* Function)
{
	asDWORD ReturnFlags;
	int TypeId = Function->GetReturnTypeId(&ReturnFlags);

	auto Type = FAngelscriptTypeUsage::FromTypeId(TypeId);
	Type.bIsReference = (ReturnFlags & asTM_INOUTREF) != 0;
	Type.bIsConst = (ReturnFlags & asTM_CONST) != 0;
	return Type;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromDataType(const asCDataType& DataType)
{
	int32 TypeId = ((asCScriptEngine*)FAngelscriptManager::Get().Engine)->GetTypeIdFromDataType(DataType);

	auto Type = FAngelscriptTypeUsage::FromTypeId(TypeId);
	Type.bIsReference = DataType.IsReference();
	Type.bIsConst = DataType.IsObjectConst();
	return Type;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromClass(UClass* Class)
{
	FAngelscriptTypeUsage Usage;
	Usage.Type = FAngelscriptType::TYPE_UObject;

	UClass* CheckClass = Class->GetMostUpToDateClass();
	if (CheckClass->ScriptTypePtr == nullptr)
		return FAngelscriptTypeUsage();

	Usage.ScriptType = (asCTypeInfo*)CheckClass->ScriptTypePtr;
	return Usage;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromEnum(UEnum* Enum)
{
	FAngelscriptTypeUsage Usage;
	Usage.Type = FAngelscriptType::TYPE_UEnum;

	asCTypeInfo* BoundScriptType = FAngelscriptManager::Get().BoundTypesForUnrealReflection.FindRef(Enum);
	if (BoundScriptType == nullptr)
		return FAngelscriptTypeUsage();

	Usage.ScriptType = BoundScriptType;
	return Usage;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromStruct(UScriptStruct* Struct)
{
	FAngelscriptTypeUsage Usage;
	Usage.Type = FAngelscriptType::TYPE_UStruct;

	UASStruct* ASStruct = Cast<UASStruct>(Struct->GetNewestVersion());
	if (ASStruct != nullptr)
	{
		if (!ensure(ASStruct->ScriptType != nullptr))
			return FAngelscriptTypeUsage();
		Usage.ScriptType = (asCTypeInfo*)ASStruct->ScriptType;
		return Usage;
	}
	else
	{
		asCTypeInfo* BoundScriptType = FAngelscriptManager::Get().BoundTypesForUnrealReflection.FindRef(Struct);
		if (BoundScriptType == nullptr)
			return FAngelscriptTypeUsage();

		Usage.ScriptType = BoundScriptType;
		return Usage;
	}
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromDelegate(UDelegateFunction* Delegate)
{
	FAngelscriptTypeUsage Usage;
	if (Delegate->IsA<USparseDelegateFunction>())
		Usage.Type = FAngelscriptType::TYPE_SparseDelegate;
	else if (Delegate->HasAnyFunctionFlags(FUNC_MulticastDelegate))
		Usage.Type = FAngelscriptType::TYPE_MulticastDelegate;
	else
		Usage.Type = FAngelscriptType::TYPE_Delegate;

	asCTypeInfo* BoundScriptType = FAngelscriptManager::Get().BoundTypesForUnrealReflection.FindRef(Delegate);
	if (BoundScriptType == nullptr)
		return FAngelscriptTypeUsage();

	Usage.ScriptType = BoundScriptType;
	return Usage;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromParam(asIScriptFunction* Function, int32 ParamIndex)
{
	int TypeId;
	asDWORD Flags;

	Function->GetParam(ParamIndex, &TypeId, &Flags);

	auto Type = FAngelscriptTypeUsage::FromTypeId(TypeId);
	Type.bIsReference = (Flags & asTM_INOUTREF) != 0;
	Type.bIsConst = (Flags & asTM_CONST) != 0;
	return Type;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromTypeId(int32 TypeId)
{
	FAngelscriptTypeUsage Usage;

	// Look up numerical types
	switch (TypeId & asTYPEID_MASK_SEQNBR)
	{
	case asTYPEID_BOOL: Usage.Type = FAngelscriptType::TYPE_bool; break;
	case asTYPEID_INT8: Usage.Type = FAngelscriptType::TYPE_int8; break;
	case asTYPEID_INT16: Usage.Type = FAngelscriptType::TYPE_int16; break;
	case asTYPEID_INT32: Usage.Type = FAngelscriptType::TYPE_int32; break;
	case asTYPEID_INT64: Usage.Type = FAngelscriptType::TYPE_int64; break;
	case asTYPEID_UINT8: Usage.Type = FAngelscriptType::TYPE_uint8; break;
	case asTYPEID_UINT16: Usage.Type = FAngelscriptType::TYPE_uint16; break;
	case asTYPEID_UINT32: Usage.Type = FAngelscriptType::TYPE_uint32; break;
	case asTYPEID_UINT64: Usage.Type = FAngelscriptType::TYPE_uint64; break;
	case asTYPEID_FLOAT32: Usage.Type = FAngelscriptType::TYPE_float32; break;
	case asTYPEID_FLOAT64: Usage.Type = FAngelscriptType::TYPE_float64; break;
	}

	// Look up other script types
	if(Usage.Type != nullptr)
		return Usage;

	auto& Manager = FAngelscriptManager::Get();
	asCTypeInfo* ScriptType = (asCTypeInfo*)Manager.Engine->GetTypeInfoById(TypeId);
	if (ScriptType != nullptr)
	{
		void* UserData = (void*)ScriptType->plainUserData;
		if (ScriptType->flags & asOBJ_VALUE)
		{
			FAngelscriptType* CustomType = nullptr;
			if (!(ScriptType->flags & asOBJ_SCRIPT_OBJECT))
			{
				// This is a value type bound from C++. We may have a custom specified FAngelscriptType for it
				asCObjectType* TemplateBaseType = ((asCObjectType*)ScriptType)->templateBaseType;
				if (TemplateBaseType != nullptr)
					CustomType = FAngelscriptTypeDatabase::Get().RegisteredTypesByTypeInfo.FindRef(TemplateBaseType);
				else
					CustomType = FAngelscriptTypeDatabase::Get().RegisteredTypesByTypeInfo.FindRef(ScriptType);
			}

			if (CustomType != nullptr)
			{
				Usage.Type = CustomType;
				Usage.ScriptType = ScriptType;
			}
			else if (UserData == FAngelscriptType::TAG_UserData_Delegate)
			{
				Usage.Type = FAngelscriptType::TYPE_Delegate;
				Usage.ScriptType = ScriptType;
			}
			else if (UserData == FAngelscriptType::TAG_UserData_Multicast_Delegate)
			{
				Usage.Type = FAngelscriptType::TYPE_MulticastDelegate;
				Usage.ScriptType = ScriptType;
			}
			else if (UserData == nullptr)
			{
				if (ScriptType->flags & asOBJ_SCRIPT_OBJECT)
				{
					// This is a script struct that has not generated an unreal type yet
					Usage.Type = FAngelscriptType::TYPE_UStruct;
					Usage.ScriptType = ScriptType;
				}
				else
				{
					// Unknown type
					return FAngelscriptTypeUsage();
				}
			}
			else
			{
				UObject* UserObj = (UObject*)UserData;
				UDelegateFunction* DelegateSignature = Cast<UDelegateFunction>(UserObj);
				if (DelegateSignature != nullptr)
				{
					if (DelegateSignature->IsA<USparseDelegateFunction>())
					{
						Usage.Type = FAngelscriptType::TYPE_SparseDelegate;
						Usage.ScriptType = ScriptType;
					}
					else if (DelegateSignature->HasAnyFunctionFlags(FUNC_MulticastDelegate))
					{
						Usage.Type = FAngelscriptType::TYPE_MulticastDelegate;
						Usage.ScriptType = ScriptType;
					}
					else
					{
						Usage.Type = FAngelscriptType::TYPE_Delegate;
						Usage.ScriptType = ScriptType;
					}
				}
				else
				{
					Usage.Type = FAngelscriptType::TYPE_UStruct;
					Usage.ScriptType = ScriptType;
				}
			}

			// Add type usage for template subtypes
			asCObjectType* ObjectType = (asCObjectType*)ScriptType;
			for (int32 i = 0, SubTypeCount = ObjectType->templateSubTypes.GetLength(); i < SubTypeCount; ++i)
			{
				FAngelscriptTypeUsage SubTypeUsage = FAngelscriptTypeUsage::FromDataType(ObjectType->templateSubTypes[i]);
				if (!SubTypeUsage.IsValid())
				{
					Usage.Type = nullptr;
					Usage.SubTypes.Empty();
					break;
				}

				Usage.SubTypes.Add(MoveTemp(SubTypeUsage));
			}
		}
		else if (ScriptType->flags & asOBJ_ENUM)
		{
			if (ScriptType->module != nullptr || ScriptType->GetUserData() != nullptr)
			{
				Usage.Type = FAngelscriptType::TYPE_UEnum;
				Usage.ScriptType = ScriptType;
			}
		}
		else
		{
			Usage.Type = FAngelscriptType::TYPE_UObject;
			Usage.ScriptType = ScriptType;
		}
	}

	return Usage;
}

bool FAngelscriptTypeUsage::operator==(const FAngelscriptTypeUsage& Other) const
{
	return bIsReference == Other.bIsReference
		&& Type == Other.Type
		&& SubTypes == Other.SubTypes
		&& bIsConst == Other.bIsConst
		&& TypeIndex == Other.TypeIndex
		&& (Type == nullptr || Type->IsTypeEquivalent(*this, Other));
}

bool FAngelscriptTypeUsage::EqualsUnqualified(const FAngelscriptTypeUsage& Other) const
{
	if (SubTypes.Num() != Other.SubTypes.Num())
	{
		return false;
	}

	for (int i = 0; i < SubTypes.Num(); i++)
	{
		if (!SubTypes[i].EqualsUnqualified(Other.SubTypes[i]))
		{
			return false;
		}
	}

	return Type == Other.Type
		&& (Type == nullptr || Type->IsTypeEquivalent(*this, Other));
}

FString FAngelscriptTypeUsage::GetFriendlyTypeName() const
{
	if (Type == nullptr)
		return TEXT("UNKNOWN");

	if (SubTypes.Num() == 0)
	{
		return Type->GetAngelscriptTypeName(*this);
	}

	FString TypeName = Type->GetAngelscriptTypeName(*this) + "<";
	for (int i = 0; i < SubTypes.Num(); i++)
	{
		TypeName += SubTypes[i].GetFriendlyTypeName();

		if (i != SubTypes.Num() - 1)
		{
			TypeName += ", ";
		}
	}
	TypeName += ">";

	return TypeName;
}

FString FAngelscriptType::BuildFunctionDeclaration(const FAngelscriptTypeUsage& ReturnType, const FString& FunctionName, const TArray<FAngelscriptTypeUsage>& ArgumentTypes, const TArray<FString>& ArgumentNames, const TArray<FString>& ArgumentDefaults, bool bConstMethod)
{
	// Create the angelscript function declaration
	FString Declaration;
	if (ReturnType.IsValid())
		Declaration = ReturnType.GetAngelscriptDeclaration(FAngelscriptType::EAngelscriptDeclarationMode::FunctionReturnValue);
	else
		Declaration = TEXT("void");
	Declaration += TEXT(" ");
	Declaration += FunctionName;
	Declaration += TEXT("(");

	bool bAreDefaultsValid = true;
	int32 LastArgumentWithoutDefault = -1;
	TArray<FString, TInlineAllocator<5>> AngelscriptDefaultValues;
	for (int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
	{
		bool bValidDefault = false;

		FString& AngelscriptDefaultValue = AngelscriptDefaultValues.Emplace_GetRef();

		// Convert unreal default value to angelscript
		if (ArgumentDefaults.IsValidIndex(i)
			&& ArgumentDefaults[i] != TEXT("-"))
		{
			if (ArgumentTypes[i].DefaultValue_UnrealToAngelscript(ArgumentDefaults[i], AngelscriptDefaultValue))
				bValidDefault = true;
		}
		else
		{
			// Fallback defaults on a per-type basis
			if (ArgumentTypes[i].DefaultValue_AngelscriptFallback(AngelscriptDefaultValue))
				bValidDefault = true;
		}

		// Remember if no default value was available
		if (!bValidDefault)
		{
			LastArgumentWithoutDefault = i;
		}
	}

	bool bFirstArgument = true;
	for(int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
	{
		if (i != 0)
			Declaration += TEXT(",");

		Declaration += ArgumentTypes[i].GetAngelscriptDeclaration(FAngelscriptType::EAngelscriptDeclarationMode::FunctionArgument);
		Declaration += TEXT(" ");

		// Argument names come from FName property names. A cooked game keeps one spelling per FName (the first one
		// registered; WITH_CASE_PRESERVING_NAME is editor-only), so an argument named e.g. Float or Int64 can arrive here as
		// 'float' / 'int64', which are script keywords, and the whole declaration then fails to register. Suffix any name
		// that the script engine's tokenizer does not read as exactly one identifier. Valid names are emitted unchanged.
		{
			FString ArgumentName = ArgumentNames[i];
			asCScriptEngine* ScriptEngine = (asCScriptEngine*)FAngelscriptManager::Get().Engine;
			FTCHARToUTF8 NameUtf8(*ArgumentName);
			size_t TokenLength = 0;
			if (ScriptEngine != nullptr && NameUtf8.Length() > 0
				&& (ScriptEngine->tok.GetToken(NameUtf8.Get(), NameUtf8.Length(), &TokenLength) != ttIdentifier
					|| TokenLength != (size_t)NameUtf8.Length()))
			{
				ArgumentName += TEXT("_");
			}
			Declaration += ArgumentName;
		}

		if (i > LastArgumentWithoutDefault)
		{
			if (AngelscriptDefaultValues.IsValidIndex(i)
				&& AngelscriptDefaultValues[i].Len() > 0)
			{
				Declaration += TEXT(" = ");
				Declaration += AngelscriptDefaultValues[i];
			}
		}
	}

	Declaration += TEXT(")");
	if (bConstMethod)
		Declaration += TEXT(" const");
	return Declaration;
}

bool FAngelscriptType::GetDebuggerValueFromFunction(asIScriptFunction* InScriptFunction, void* Object, FDebuggerValue& OutValue, class asITypeInfo* ContainerScriptType, UStruct* ContainerClass, const FString& PropertyAddrToSearchFor)
{
	asCScriptFunction* ScriptFunction = (asCScriptFunction*)InScriptFunction;

	bool bHasWorldContext = false;
	if (Object == nullptr)
	{
		if (ScriptFunction->GetObjectType() != nullptr)
			return false;
		if (ScriptFunction->GetParamCount() == 1)
		{
			if (ScriptFunction->CompileData->hiddenArgumentIndex != 0 || ScriptFunction->CompileData->hiddenArgumentDefault != "__WorldContext")
				return false;
			else
				bHasWorldContext = true;
		}
		else if (ScriptFunction->GetParamCount() != 0)
		{
			return false;
		}
	}
	else
	{
		if (ScriptFunction->GetObjectType() == nullptr)
			return false;
		if (ScriptFunction->GetParamCount() != 0)
			return false;
	}

	// Check if the function is blacklisted for debugger evaluation
	UAngelscriptSettings* Config = FAngelscriptManager::Get().ConfigSettings;

	FString FunctionPath;
	if (ScriptFunction->GetObjectType() != nullptr)
	{
		FunctionPath = ANSI_TO_TCHAR(ScriptFunction->GetObjectType()->GetName());
		FunctionPath += TEXT(".");
	}

	FunctionPath += ANSI_TO_TCHAR(ScriptFunction->GetName());

	// Unconditional blacklist
	if (Config->DebuggerBlacklistAutomaticFunctionEvaluation.Contains(FunctionPath))
		return false;

	if (Object == nullptr || ((ScriptFunction->GetObjectType()->GetFlags() & asOBJ_REF) == 0) || ((UObject*)Object)->GetWorld() == nullptr)
	{
		// Blacklist only for objects that aren't in a valid world
		if (Config->DebuggerBlacklistAutomaticFunctionEvaluationWithoutWorldContext.Contains(FunctionPath))
			return false;
	}

	FAngelscriptTypeUsage ReturnValue = FAngelscriptTypeUsage::FromReturn(ScriptFunction);
	if (ReturnValue.IsValid() && ReturnValue.CanCopy() && ReturnValue.CanBeReturned())
	{
		FDebuggerValue TempValue;
		void* ValueAddress = TempValue.AllocateLiteral(ReturnValue);
		void* ValueRef = nullptr;

		if (ReturnValue.NeedConstruct())
			ReturnValue.ConstructValue(ValueAddress);
		else
			FMemory::Memzero(ValueAddress, ReturnValue.GetValueSize());

		{
			FAngelscriptContext Context;
			Context->Prepare(ScriptFunction);
			if (Object != nullptr)
				Context->SetObject(Object);
			if (bHasWorldContext)
				Context->SetArgObject(0, FAngelscriptManager::CurrentWorldContext);
			Context->Execute();

			if (ReturnValue.bIsReference)
			{
				ReturnValue.GetReturnValue(Context, &ValueRef);
				if (ValueRef != nullptr)
					ReturnValue.CopyValue(ValueRef, ValueAddress);
				else
					ReturnValue.ConstructValue(ValueAddress);

				// Because we copied the value into temporary memory now, the value is no longer a reference (pointer)
				// but the struct itself, so we clear the reference flag
				ReturnValue.bIsReference = false;
			}
			else
			{
				ReturnValue.GetReturnValue(Context, ValueAddress);
			}
		}

		bool bHadValue = false;
		if (ReturnValue.GetDebuggerValue(ValueAddress, TempValue))
		{
			bHadValue = true;
		}

		if (bHadValue)
		{
			auto FetchAddressForMonitoring = [&]() -> void {

				if (ValueRef != nullptr)
				{
					OutValue.NonTemporaryAddress = ValueRef;
					return;
				}

				if (PropertyAddrToSearchFor.IsEmpty())
				{
					return;
				}

				auto* ScriptType = ContainerScriptType;
				FDebuggerValue Value;
				while (ScriptType != nullptr)
				{
					int32 PropCount = ScriptType->GetPropertyCount();
					for (int32 i = 0; i < PropCount; ++i)
					{
						const char* PropName;
						int32 Offset;
						ScriptType->GetProperty(i, &PropName, nullptr, nullptr, nullptr, &Offset);

						FString Name = ANSI_TO_TCHAR(PropName);
						if (Name != PropertyAddrToSearchFor)
							continue;

						FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(ScriptType, i);
						if (PropUsage.GetDebuggerValue((void*)((SIZE_T)Object + (SIZE_T)Offset), Value))
						{
							if (PropUsage.EqualsUnqualified(ReturnValue) && PropUsage.bIsReference == ReturnValue.bIsReference)
							{
								OutValue.NonTemporaryAddress = Value.Address;
							}

							if (Value.AddressToMonitor != nullptr)
							{
								OutValue.SetAddressToMonitor(Value.AddressToMonitor, Value.AddressToMonitorValueSize);
							}
							return;
						}
					}

					if (((asCObjectType*)ScriptType)->derivedFrom != nullptr)
						ScriptType = ((asCObjectType*)ScriptType)->derivedFrom;
					else if (((asCObjectType*)ScriptType)->shadowType != nullptr)
						ScriptType = ((asCObjectType*)ScriptType)->shadowType;
					else
						break;
				}

				if (ContainerClass == nullptr)
				{
					return;
				}

				for (TFieldIterator<FProperty> It(ContainerClass); It; ++It)
				{
					FProperty* Property = *It;
					if (Property->GetName() != PropertyAddrToSearchFor)
						continue;

					// Can't bind static arrays. SAD!
					if (Property->ArrayDim != 1)
						continue;

					FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(Property);
					if (!PropUsage.IsValid())
						continue;

					if (PropUsage.GetDebuggerValue(Property->ContainerPtrToValuePtr<void>(Object), Value, Property))
					{
						if (PropUsage.EqualsUnqualified(ReturnValue) && PropUsage.bIsReference == ReturnValue.bIsReference)
						{
							OutValue.NonTemporaryAddress = Value.Address;
						}

						if (Value.AddressToMonitor != nullptr)
						{
							OutValue.SetAddressToMonitor(Value.AddressToMonitor, Value.AddressToMonitorValueSize);
						}
						return;
					}
				}
			};

			OutValue = MoveTemp(TempValue);
			OutValue.bTemporaryValue = true;
			FetchAddressForMonitoring();
		}
		return bHadValue;
	}

	return false;
}

