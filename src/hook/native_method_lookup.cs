#if BEPINEX
extern alias GameDataInterop;
#endif
using System;
using System.Reflection;
using System.Runtime.InteropServices;
using Il2CppInterop.Runtime;
using Il2CppInterop.Runtime.Runtime;
using Il2CppInterop.Runtime.InteropTypes.Arrays;
#if BEPINEX
using _b;
#else
using Il2Cpp_b;
#endif
#if BEPINEX
using ifapp.Game.Data;
using Selection = GameDataInterop::_l;
#else
using Il2Cppifapp.Game.Data;
using Selection = Il2Cpp_l;
#endif
#if BEPINEX
using Str;
#else
using Il2CppStr;
#endif
using UnityEngine;
using UnityEngine.ResourceManagement.AsyncOperations;

namespace InFalsusCustomSongHook;

internal static class NativeMethodLookup {
    internal static IntPtr ResolveChartEligibility(out int songIdOffset) {
        IntPtr owner = Il2CppClassPointerStore<Selection._qI>.NativeClassPtr;
        IntPtr songClass = Il2CppClassPointerStore<SongInfo>.NativeClassPtr;
        IntPtr idClass = Il2CppClassPointerStore<SongId>.NativeClassPtr;
        IntPtr method = IL2CPP.il2cpp_class_get_method_from_name(owner, nameof(Selection._qI._Wbb), 4);
        if (method == IntPtr.Zero || IL2CPP.il2cpp_method_get_class(method) != owner)
            throw new MissingMethodException("The native chart eligibility method is unavailable.");

        IntPtr[] parameterClasses = {
            Il2CppClassPointerStore<DataAccess>.NativeClassPtr, songClass,
            Il2CppClassPointerStore<ChartDifficultyFlag>.NativeClassPtr,
            Il2CppClassPointerStore<Selection._PI>.NativeClassPtr,
        };
        for (int index = 0; index < parameterClasses.Length; index++) {
            IntPtr type = IL2CPP.il2cpp_method_get_param(method, (uint)index);
            if (type == IntPtr.Zero || IL2CPP.il2cpp_type_is_byref(type) != (index == 1) ||
                IL2CPP.il2cpp_class_from_type(type) != parameterClasses[index])
                throw new InvalidOperationException("The native chart eligibility signature is incompatible.");
        }
        IntPtr resultType = IL2CPP.il2cpp_method_get_return_type(method);
        if (IL2CPP.il2cpp_type_is_byref(resultType) ||
            IL2CPP.il2cpp_class_from_type(resultType) != Il2CppClassPointerStore<Selection._ei>.NativeClassPtr)
            throw new InvalidOperationException("The native chart eligibility return type is incompatible.");

        IntPtr idField = IL2CPP.GetIl2CppField(songClass, nameof(SongInfo.Id));
        IntPtr valueField = IL2CPP.GetIl2CppField(idClass, nameof(SongId.Value));
        uint alignment = 0;
        if (idField == IntPtr.Zero || valueField == IntPtr.Zero ||
            !IL2CPP.il2cpp_class_is_valuetype(songClass) || !IL2CPP.il2cpp_class_is_valuetype(idClass) ||
            IL2CPP.il2cpp_class_from_type(IL2CPP.il2cpp_field_get_type(idField)) != idClass ||
            IL2CPP.il2cpp_class_value_size(idClass, ref alignment) != sizeof(ushort) ||
            IL2CPP.il2cpp_field_get_offset(valueField) != (uint)(2 * IntPtr.Size))
            throw new InvalidOperationException("The native song ID layout is incompatible.");

        songIdOffset = checked((int)IL2CPP.il2cpp_field_get_offset(idField)) - 2 * IntPtr.Size;
        int songSize = IL2CPP.il2cpp_class_value_size(songClass, ref alignment);
        if (songIdOffset < 0 || songIdOffset > songSize - sizeof(ushort))
            throw new InvalidOperationException("The native song ID offset is incompatible.");
        return GetEntryPoint(method);
    }

    internal static IntPtr ResolveChartStateConstructor(out int recordFieldOffset, out int coordinateFieldOffset) {
        IntPtr owner = Il2CppClassPointerStore<_R>.NativeClassPtr;
        IntPtr methodInfo = IL2CPP.il2cpp_class_get_method_from_name(owner, ".ctor", 0);
        if (methodInfo == IntPtr.Zero || IL2CPP.il2cpp_method_get_class(methodInfo) != owner)
            throw new MissingMethodException("The native chart state constructor is unavailable.");
        recordFieldOffset = RequireMemoryFieldOffset(owner, nameof(_R._uC));
        coordinateFieldOffset = RequireMemoryFieldOffset(owner, nameof(_R._WC));
        return GetEntryPoint(methodInfo);
    }

    private static int RequireMemoryFieldOffset(IntPtr owner, string name) {
        IntPtr field = IL2CPP.il2cpp_class_get_field_from_name(owner, name);
        if (field == IntPtr.Zero) throw new MissingFieldException("The native chart state field " + name + " is unavailable.");
        IntPtr memoryClass = IL2CPP.il2cpp_class_from_type(IL2CPP.il2cpp_field_get_type(field));
        uint alignment = 0;
        int offset = checked((int)IL2CPP.il2cpp_field_get_offset(field));
        if (memoryClass == IntPtr.Zero || !IL2CPP.il2cpp_class_is_valuetype(memoryClass)
            || IL2CPP.il2cpp_class_value_size(memoryClass, ref alignment) != 2 * IntPtr.Size
            || alignment != IntPtr.Size || offset < 2 * IntPtr.Size
            || (long)offset + 2 * IntPtr.Size > IL2CPP.il2cpp_class_instance_size(owner))
            throw new InvalidOperationException("The native chart state field " + name + " has an incompatible memory layout.");
        return offset;
    }

    internal static IntPtr ResolveLocalizedStringResolver() {
        IntPtr owner = Il2CppClassPointerStore<DynamicStringMapping.TextMappingValues>.NativeClassPtr;
        IntPtr localization = Il2CppClassPointerStore<Strings.Localization>.NativeClassPtr;
        IntPtr methodInfo = IL2CPP.il2cpp_class_get_method_from_name(owner,
            nameof(DynamicStringMapping.TextMappingValues._NYA), 1);
        RequireSignature(methodInfo, owner, RequireClass("mscorlib.dll", "System", "String"), localization);
        return GetEntryPoint(methodInfo);
    }

    internal static IntPtr ResolveJacketLoader<T>(int expectedHandleSize) where T : UnityEngine.Object {
        IntPtr owner = RequireClass("Unity.Addressables.dll", "UnityEngine.AddressableAssets", "AddressablesImpl");
        IntPtr objectClass = RequireClass("mscorlib.dll", "System", "Object");
        IntPtr definition = FindUniqueInstanceMethod(owner, "LoadAssetAsync", true, objectClass);
        var reflectedDefinition = ReflectMethod(definition, owner);

        if (reflectedDefinition.GetGenericArguments().Length != 1)
            throw new InvalidOperationException("AddressablesImpl.LoadAssetAsync must have exactly one type parameter.");
        var arguments = new Il2CppReferenceArray<Il2CppSystem.Type>(new[] { Il2CppType.Of<T>() });
        var closedMethod = reflectedDefinition.MakeGenericMethod(arguments);
        if (closedMethod.ContainsGenericParameters || closedMethod.IsStatic)
            throw new InvalidOperationException("AddressablesImpl.LoadAssetAsync must be a closed instance method.");
        IntPtr methodInfo = IL2CPP.il2cpp_method_get_from_reflection(closedMethod.Pointer);
        IntPtr handleClass = Il2CppClassPointerStore<AsyncOperationHandle<T>>.NativeClassPtr;
        RequireHandleLayout(handleClass, expectedHandleSize);
        RequireSignature(methodInfo, owner, handleClass, objectClass);

        return GetEntryPoint(methodInfo);
    }

    internal static IntPtr ResolveHandleAcquire(int expectedHandleSize) {
        IntPtr owner = RequireClass(
            "Unity.ResourceManager.dll", "UnityEngine.ResourceManagement.AsyncOperations", "AsyncOperationHandle");
        IntPtr methodInfo = FindUniqueInstanceMethod(owner, "Acquire", false);

        RequireHandleLayout(owner, expectedHandleSize);
        RequireSignature(methodInfo, owner, owner);

        return methodInfo;
    }

    private static IntPtr RequireClass(string assembly, string nameSpace, string name) {
        IntPtr nativeClass = IL2CPP.GetIl2CppClass(assembly, nameSpace, name);

        if (nativeClass == IntPtr.Zero)
            throw new TypeLoadException($"Native class {nameSpace}.{name} is unavailable in {assembly}.");

        return nativeClass;
    }

    private static IntPtr FindUniqueInstanceMethod(
        IntPtr owner, string name, bool genericDefinition, params IntPtr[] parameterClasses) {
        IntPtr iterator = IntPtr.Zero;
        IntPtr match = IntPtr.Zero;

        while (true) {
            IntPtr candidate = IL2CPP.il2cpp_class_get_methods(owner, ref iterator);
            if (candidate == IntPtr.Zero) break;
            if (!string.Equals(Marshal.PtrToStringAnsi(IL2CPP.il2cpp_method_get_name(candidate)), name, StringComparison.Ordinal))
                continue;
            if (!HasParameters(candidate, parameterClasses)) continue;
            var reflected = ReflectMethod(candidate, owner);
            if (reflected.IsStatic || reflected.IsGenericMethodDefinition != genericDefinition ||
                reflected.IsGenericMethod != genericDefinition)
                continue;
            if (match != IntPtr.Zero)
                throw new AmbiguousMatchException($"Native instance method {name} has multiple matching overloads.");
            match = candidate;
        }
        if (match == IntPtr.Zero)
            throw new MissingMethodException($"Native instance method {name} has no matching signature.");

        return match;
    }

    private static bool HasParameters(IntPtr methodInfo, IntPtr[] parameterClasses) {
        if (IL2CPP.il2cpp_method_get_param_count(methodInfo) != parameterClasses.Length) return false;
        for (int index = 0; index < parameterClasses.Length; index++) {
            IntPtr actualType = IL2CPP.il2cpp_method_get_param(methodInfo, (uint)index);
            IntPtr expectedType = IL2CPP.il2cpp_class_get_type(parameterClasses[index]);
            if (actualType == IntPtr.Zero || IL2CPP.il2cpp_type_is_byref(actualType) ||
                !IL2CPP.il2cpp_type_equals(actualType, expectedType))
                return false;
        }

        return true;
    }

    private static Il2CppSystem.Reflection.MethodInfo ReflectMethod(IntPtr methodInfo, IntPtr owner) {
        IntPtr reflection = IL2CPP.il2cpp_method_get_object(methodInfo, owner);

        if (reflection == IntPtr.Zero)
            throw new InvalidOperationException("The native method could not be reflected.");

        return new Il2CppSystem.Reflection.MethodInfo(reflection);
    }

    private static void RequireSignature(
        IntPtr methodInfo, IntPtr owner, IntPtr returnClass, params IntPtr[] parameterClasses) {
        if (methodInfo == IntPtr.Zero || IL2CPP.il2cpp_method_get_class(methodInfo) != owner ||
            !HasParameters(methodInfo, parameterClasses))
            throw new InvalidOperationException("The resolved native method has an incompatible owner or parameter signature.");
        IntPtr returnType = IL2CPP.il2cpp_method_get_return_type(methodInfo);
        if (returnType == IntPtr.Zero || IL2CPP.il2cpp_type_is_byref(returnType) ||
            IL2CPP.il2cpp_class_from_type(returnType) != returnClass)
            throw new InvalidOperationException("The resolved native method has an incompatible return type.");
    }

    private static void RequireHandleLayout(IntPtr handleClass, int expectedSize) {
        uint alignment = 0;

        if (IntPtr.Size != sizeof(long) || handleClass == IntPtr.Zero ||
            !IL2CPP.il2cpp_class_is_valuetype(handleClass) ||
            IL2CPP.il2cpp_class_value_size(handleClass, ref alignment) != expectedSize ||
            alignment != IntPtr.Size)
            throw new InvalidOperationException("The native operation-handle layout is incompatible with the x64 bridge.");
    }

    internal static unsafe IntPtr GetEntryPoint(IntPtr methodInfo) {
        if (methodInfo == IntPtr.Zero)
            throw new InvalidOperationException("The native method metadata is unavailable.");
        IntPtr entry = UnityVersionHandler.Wrap((Il2CppMethodInfo*)methodInfo).MethodPointer;
        if (entry == IntPtr.Zero)
            throw new InvalidOperationException("The resolved native method has no entry point.");

        return entry;
    }
}
