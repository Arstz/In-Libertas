using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using Il2CppInterop.Runtime;
using Il2CppInterop.Runtime.InteropTypes;
using UnityEngine;
using UnityEngine.AddressableAssets;
using UnityEngine.ResourceManagement.AsyncOperations;

namespace InFalsusCustomSongHook;

/// <summary>
/// Resolves custom marker references through the game's asset pipeline.
/// </summary>
internal static class NativeJacketResolverOverride
{
    private const int kBridgeApiVersion = 2;
    private static IntPtr _bridgeModule;
    private static bool _installed;
    private static bool _textureLoaderShared;
    private static readonly object RegistrationGate = new();
    private static readonly Dictionary<(IntPtr Large, IntPtr Small), RegisteredJacketPair> RegisteredPairs = new();

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeAsyncOperationHandle
    {
        internal IntPtr InternalOperation;
        internal int Version;
        internal int Padding;
        internal IntPtr LocationName;
    }

    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    private delegate int InstallBridgeDelegate(IntPtr target, IntPtr acquireHandle, IntPtr acquireMethodInfo);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    private delegate void RemoveBridgeDelegate();
    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    private delegate int GetBridgeCallCountDelegate();
    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    private delegate int GetBridgeApiVersionDelegate();
    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    private delegate void RegisterReplacementDelegate(
        IntPtr largeKey, IntPtr smallKey,
        ref NativeAsyncOperationHandle largeHandle, ref NativeAsyncOperationHandle smallHandle);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    private delegate void UnregisterReplacementDelegate(IntPtr largeKey, IntPtr smallKey);

    internal static bool ReleaseAssets(UnityEngine.Object large, UnityEngine.Object small) {
        var identity = (large.Pointer, small.Pointer);
        lock (RegistrationGate) {
            if (!RegisteredPairs.TryGetValue(identity, out RegisteredJacketPair pair)) return true;
            try {
                UnregisterReplacementDelegate unregister = Marshal.GetDelegateForFunctionPointer<UnregisterReplacementDelegate>(
                    NativeLibrary.GetExport(LoadBridge(), "UnregisterJacketReplacement"));
                unregister(GetNativeObjectPointer(pair.LargeMarker), GetNativeObjectPointer(pair.SmallMarker));
                unregister(pair.LargeRuntimeKey.Pointer, pair.SmallRuntimeKey.Pointer);
                pair.ReleaseHandles();
                RegisteredPairs.Remove(identity);
                return true;
            } catch (Exception exception) {
                CustomSongMod.Log.Warning("[CustomSong] jacket operation retirement failed: " + exception.Message);
                return false;
            }
        }
    }

    internal static void Install() {
        if (_installed) return;
        try
        {
            int handleSize = Marshal.SizeOf<NativeAsyncOperationHandle>();
            IntPtr target = NativeMethodLookup.ResolveJacketLoader<Material>(handleSize);
            IntPtr acquireMethodInfo = NativeMethodLookup.ResolveHandleAcquire(handleSize);
            IntPtr acquireHandle = NativeMethodLookup.GetEntryPoint(acquireMethodInfo);
            IntPtr bridge = LoadBridge();
            GetBridgeApiVersionDelegate version = Marshal.GetDelegateForFunctionPointer<GetBridgeApiVersionDelegate>(
                NativeLibrary.GetExport(bridge, "GetJacketBuilderBridgeApiVersion"));
            if (version() != kBridgeApiVersion)
                throw new InvalidOperationException("The native jacket bridge API does not match the managed hook.");
            InstallBridgeDelegate install = Marshal.GetDelegateForFunctionPointer<InstallBridgeDelegate>(
                NativeLibrary.GetExport(bridge, "InstallJacketBuilderBridge"));
            if (install(target, acquireHandle, acquireMethodInfo) == 0)
                throw new InvalidOperationException("The native bridge rejected the reference-pipeline prologue or could not install its trampoline.");
            _installed = true;
            try {
                _textureLoaderShared = NativeMethodLookup.ResolveJacketLoader<Texture2D>(handleSize) == target;
                if (!_textureLoaderShared)
                    CustomSongMod.Log.Warning("[CustomSong] jacket textures use a different Addressables entry point.");
            } catch (Exception exception) {
                CustomSongMod.Log.Warning("[CustomSong] jacket texture lookup failed: " + exception.Message);
            }
            GetBridgeCallCountDelegate count = Marshal.GetDelegateForFunctionPointer<GetBridgeCallCountDelegate>(
                NativeLibrary.GetExport(bridge, "GetJacketBuilderBridgeCallCount"));
            CustomSongMod.Log.Msg("[CustomSong] installed native jacket resolver via metadata: AddressablesImpl.LoadAssetAsync<Material>(Object); target=0x" +
                                  target.ToInt64().ToString("X") + "; initialBridgeCalls=" + count() + ".");
        }
        catch (Exception exception)
        {
            CustomSongMod.Log.Warning("[CustomSong] native jacket resolver bridge was not installed: " + exception.Message);
        }
    }

    internal static bool TryConfigure<T>(T largeAsset, T smallAsset,
        out AssetReferenceT<T> largeMarker, out AssetReferenceT<T> smallMarker) where T : UnityEngine.Object
    {
        largeMarker = null;
        smallMarker = null;
        if (!_installed || largeAsset is null || smallAsset is null ||
            (typeof(T) == typeof(Texture2D) && !_textureLoaderShared)) return false;
        try
        {
            var identity = (largeAsset.Pointer, smallAsset.Pointer);
            lock (RegistrationGate)
            {
                if (!RegisteredPairs.TryGetValue(identity, out RegisteredJacketPair pair))
                {
                    pair = RegisterPair(largeAsset, smallAsset);
                    RegisteredPairs.Add(identity, pair);
                }
                largeMarker = (AssetReferenceT<T>)pair.LargeMarker;
                smallMarker = (AssetReferenceT<T>)pair.SmallMarker;
            }
            return true;
        }
        catch (TargetInvocationException exception) when (exception.InnerException is not null)
        {
            CustomSongMod.Log.Warning("[CustomSong] native jacket setup failed: " + exception.InnerException.Message);
            return false;
        }
        catch (Exception exception)
        {
            CustomSongMod.Log.Warning("[CustomSong] native jacket setup failed: " + exception.Message);
            return false;
        }
    }

    internal static void Dispose()
    {
        if (_bridgeModule == IntPtr.Zero) return;
        try
        {
            RemoveBridgeDelegate remove = Marshal.GetDelegateForFunctionPointer<RemoveBridgeDelegate>(
                NativeLibrary.GetExport(_bridgeModule, "RemoveJacketBuilderBridge"));
            remove();
        }
        catch { }
        finally
        {
            _installed = false;
            _textureLoaderShared = false;
            lock (RegistrationGate) {
                foreach (RegisteredJacketPair pair in RegisteredPairs.Values) pair.ReleaseHandles();
                RegisteredPairs.Clear();
            }
            NativeLibrary.Free(_bridgeModule);
            _bridgeModule = IntPtr.Zero;
        }
    }

    private static RegisteredJacketPair RegisterPair<T>(T large, T small) where T : UnityEngine.Object {
        AsyncOperationHandle<T> largeRoot = null;
        AsyncOperationHandle<T> smallRoot = null;
        try {
            largeRoot = CreateCompletedHandle(large, out NativeAsyncOperationHandle largeHandle);
            smallRoot = CreateCompletedHandle(small, out NativeAsyncOperationHandle smallHandle);
            AssetReferenceT<T> largeMarker = new(Guid.NewGuid().ToString("N"));
            AssetReferenceT<T> smallMarker = new(Guid.NewGuid().ToString("N"));
            Il2CppSystem.Object largeKey = largeMarker.RuntimeKey;
            Il2CppSystem.Object smallKey = smallMarker.RuntimeKey;
            IntPtr largeMarkerPointer = GetNativeObjectPointer(largeMarker);
            IntPtr smallMarkerPointer = GetNativeObjectPointer(smallMarker);
            IntPtr largeKeyPointer = GetNativeObjectPointer(largeKey);
            IntPtr smallKeyPointer = GetNativeObjectPointer(smallKey);
            RegisteredJacketPair pair = new(largeMarker, smallMarker, largeKey, smallKey, () => {
                ReleaseHandle(largeRoot);
                ReleaseHandle(smallRoot);
            });
            RegisterReplacementDelegate register = Marshal.GetDelegateForFunctionPointer<RegisterReplacementDelegate>(
                NativeLibrary.GetExport(LoadBridge(), "RegisterJacketReplacement"));
            register(largeMarkerPointer, smallMarkerPointer, ref largeHandle, ref smallHandle);
            register(largeKeyPointer, smallKeyPointer, ref largeHandle, ref smallHandle);
            return pair;
        } catch {
            ReleaseHandle(largeRoot);
            ReleaseHandle(smallRoot);
            throw;
        }
    }

    private static void ReleaseHandle<T>(AsyncOperationHandle<T> handle) where T : UnityEngine.Object {
        if (handle?.IsValid() == true) Addressables.Release(handle);
    }

    private static AsyncOperationHandle<T> CreateCompletedHandle<T>(T asset, out NativeAsyncOperationHandle nativeHandle)
        where T : UnityEngine.Object
    {
        object resourceManager = Addressables.ResourceManager
            ?? throw new InvalidOperationException("Addressables.ResourceManager is unavailable.");
        MethodInfo factory = null;
        foreach (MethodInfo candidate in resourceManager.GetType().GetMethods(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic))
        {
            if (candidate.Name == "CreateCompletedOperation" && candidate.IsGenericMethodDefinition && candidate.GetParameters().Length == 2)
            {
                factory = candidate.MakeGenericMethod(typeof(T));
                break;
            }
        }
        if (factory is null) throw new MissingMethodException(resourceManager.GetType().FullName, "CreateCompletedOperation<T>(T,string)");

        var boxedHandle = factory.Invoke(resourceManager, new object[] { asset, null }) as AsyncOperationHandle<T>;
        if (boxedHandle is null || boxedHandle.Pointer == IntPtr.Zero)
            throw new InvalidOperationException("CreateCompletedOperation did not return an IL2CPP boxed handle.");
        IntPtr unboxed = IL2CPP.il2cpp_object_unbox(boxedHandle.Pointer);
        if (unboxed == IntPtr.Zero) throw new InvalidOperationException("The completed jacket handle could not be unboxed.");

        nativeHandle = new NativeAsyncOperationHandle
        {
            InternalOperation = Marshal.ReadIntPtr(unboxed),
            Version = Marshal.ReadInt32(unboxed, IntPtr.Size),
            Padding = Marshal.ReadInt32(unboxed, IntPtr.Size + sizeof(int)),
            LocationName = Marshal.ReadIntPtr(unboxed, IntPtr.Size + (sizeof(int) * 2)),
        };
        if (nativeHandle.InternalOperation == IntPtr.Zero)
            throw new InvalidOperationException("The completed jacket handle has no internal operation.");
        return boxedHandle;
    }

    private static IntPtr GetNativeObjectPointer(object value)
    {
        if (value is Il2CppObjectBase native && native.Pointer != IntPtr.Zero) return native.Pointer;
        for (Type type = value?.GetType(); type is not null; type = type.BaseType)
        {
            foreach (PropertyInfo property in type.GetProperties(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly))
            {
                if (property.PropertyType != typeof(IntPtr) || property.GetIndexParameters().Length != 0) continue;
                if (property.Name is not "Pointer" and not "ptr" and not "m_Ptr" and not "m_CachedPtr") continue;
                if (property.GetValue(value) is IntPtr pointer && pointer != IntPtr.Zero) return pointer;
            }
            foreach (FieldInfo field in type.GetFields(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly))
            {
                if (field.FieldType != typeof(IntPtr)) continue;
                if (field.Name is not "Pointer" and not "ptr" and not "m_Ptr" and not "m_CachedPtr") continue;
                if (field.GetValue(value) is IntPtr pointer && pointer != IntPtr.Zero) return pointer;
            }
        }
        throw new InvalidOperationException("The marker AssetReference has no discoverable IL2CPP object pointer.");
    }

    private static IntPtr LoadBridge()
    {
        if (_bridgeModule != IntPtr.Zero) return _bridgeModule;
        string directory = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location)
            ?? throw new InvalidOperationException("The hook assembly has no directory.");
        string path = Path.Combine(directory, "InFalsusNativeJacketResolverBridge.dll");
        if (!File.Exists(path)) throw new FileNotFoundException("Native jacket resolver bridge is missing.", path);
        _bridgeModule = NativeLibrary.Load(path);
        return _bridgeModule;
    }

    private sealed class RegisteredJacketPair {
        internal RegisteredJacketPair(Il2CppObjectBase largeMarker, Il2CppObjectBase smallMarker,
            Il2CppSystem.Object largeRuntimeKey, Il2CppSystem.Object smallRuntimeKey, Action releaseHandles) {
            LargeMarker = largeMarker;
            SmallMarker = smallMarker;
            LargeRuntimeKey = largeRuntimeKey;
            SmallRuntimeKey = smallRuntimeKey;
            ReleaseHandles = releaseHandles;
        }

        internal Il2CppObjectBase LargeMarker { get; }
        internal Il2CppObjectBase SmallMarker { get; }
        internal Il2CppSystem.Object LargeRuntimeKey { get; }
        internal Il2CppSystem.Object SmallRuntimeKey { get; }
        internal Action ReleaseHandles { get; }
    }
}
