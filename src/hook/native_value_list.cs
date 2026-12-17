#if BEPINEX
using System;
using Il2CppInterop.Runtime;

namespace InFalsusCustomSongHook;

internal static unsafe class NativeValueList {
    internal static void Store<T>(Il2CppSystem.Collections.Generic.List<T> list, T value, int? index = null)
        where T : Il2CppSystem.ValueType {
        IntPtr listClass = IL2CPP.il2cpp_object_get_class(list.Pointer);
        string methodName = index.HasValue ? "set_Item" : "Add";
        IntPtr method = IL2CPP.il2cpp_class_get_method_from_name(listClass, methodName, index.HasValue ? 2 : 1);
        if (method == IntPtr.Zero) throw new MissingMethodException($"The native list writer {methodName} is unavailable.");

        uint parameter = index.HasValue ? 1u : 0u;
        IntPtr valueType = IL2CPP.il2cpp_method_get_param(method, parameter);
        IntPtr valueClass = IL2CPP.il2cpp_class_from_type(valueType);
        if (IL2CPP.il2cpp_type_is_byref(valueType) || !IL2CPP.il2cpp_class_is_valuetype(valueClass)
            || IL2CPP.il2cpp_object_get_class(value.Pointer) != valueClass)
            throw new InvalidOperationException($"The native list writer has an incompatible {typeof(T).Name} parameter.");

        int position = index.GetValueOrDefault();
        void** arguments = stackalloc void*[2];
        arguments[0] = &position;
        arguments[parameter] = (void*)IL2CPP.il2cpp_object_unbox(value.Pointer);
        IntPtr exception = IntPtr.Zero;
        IL2CPP.il2cpp_runtime_invoke(method, list.Pointer, arguments, ref exception);
        Il2CppException.RaiseExceptionIfNecessary(exception);
        GC.KeepAlive(value);
        GC.KeepAlive(list);
    }
}
#endif
