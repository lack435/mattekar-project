using System.Numerics;
using System.Runtime.InteropServices;

namespace DatPipe;

// Only the opt-in developer bake opens this device. Its ACTX output is
// ordinary BC1 data and the reader has no Direct3D 9 dependency.
internal sealed class OriginalViewLegacyBc1 : IDisposable
{
    private const uint Dxt1 = 0x31545844;
    private const uint BoxWithMirror = 0x70005;
    private const uint PreserveFloatingPoint = 0x2;
    private const uint SoftwareVertexProcessing = 0x20;
    private const uint SystemMemory = 2;
    private const uint ReadOnly = 0x10;
    private const uint FloatingPointControlMask = 0x30300;
    private const uint NearestWith53BitPrecision = 0x10000;

    private nint device;

    internal OriginalViewLegacyBc1()
    {
        if (RuntimeInformation.ProcessArchitecture != Architecture.X86)
            throw new PlatformNotSupportedException("The exact Original View BC1 bake needs a 32-bit .NET host.");
        if (!NativeLibrary.TryLoad("d3dx9_31.dll", typeof(OriginalViewLegacyBc1).Assembly,
                DllImportSearchPath.System32, out nint library))
            throw new PlatformNotSupportedException("Install Microsoft's legacy DirectX runtime (d3dx9_31.dll).");
        NativeLibrary.Free(library);

        nint direct3D = Direct3DCreate9(32);
        if (direct3D == 0)
            throw new InvalidOperationException("Direct3DCreate9 could not initialize the legacy BC1 bake.");

        try
        {
            nint window = GetDesktopWindow();
            var present = new PresentParameters
            {
                BackBufferWidth = 8,
                BackBufferHeight = 8,
                BackBufferCount = 1,
                SwapEffect = 1, // D3DSWAPEFFECT_DISCARD
                Window = window,
                Windowed = 1,
            };
            Check(Method<CreateDevice>(direct3D, 16)(direct3D, 0, 1, window,
                PreserveFloatingPoint | SoftwareVertexProcessing, ref present, out device), "CreateDevice");
        }
        finally
        {
            ReleaseObject(direct3D);
        }
    }

    internal byte[][] Bake(int width, int height, byte[] authoredBlocks)
    {
        // ACTX stores a complete chain. Original View exposes the first four
        // levels to the shader, matching the retail texture allocation.
        int levelCount = BitOperations.Log2((uint)Math.Max(width, height)) + 1;
        var levels = new byte[levelCount][];
        levels[0] = authoredBlocks;
        if (levelCount == 1)
            return levels;

        Check(Method<CreateTexture>(device, 23)(device, width, height, levelCount,
            0, Dxt1, SystemMemory, out nint texture, 0), "CreateTexture");
        try
        {
            CopyLevel(texture, 0, width, height, authoredBlocks, upload: true);
            if (ControlFloatingPoint(out uint priorControl, 0, 0) != 0 ||
                ControlFloatingPoint(out _, NearestWith53BitPrecision, FloatingPointControlMask) != 0)
                throw new InvalidOperationException("Could not set the legacy BC1 rounding environment.");
            try
            {
                Check(FilterTexture(texture, 0, 0, BoxWithMirror), "D3DXFilterTexture");
            }
            finally
            {
                ControlFloatingPoint(out _, priorControl, FloatingPointControlMask);
            }
            for (int level = 1; level < levelCount; ++level)
            {
                width = Math.Max(1, width / 2);
                height = Math.Max(1, height / 2);
                levels[level] = new byte[checked(BlockRowBytes(width) * BlockRows(height))];
                CopyLevel(texture, level, width, height, levels[level], upload: false);
            }
            return levels;
        }
        finally
        {
            ReleaseObject(texture);
        }
    }

    private static void CopyLevel(nint texture, int level, int width, int height, byte[] blocks, bool upload)
    {
        int rowBytes = BlockRowBytes(width);
        int rows = BlockRows(height);
        if (blocks.Length != checked(rowBytes * rows))
            throw new InvalidDataException("Original View BC1 blocks do not match the texture dimensions.");
        Check(Method<LockRect>(texture, 19)(texture, level, out LockedRect locked, 0,
            upload ? 0 : ReadOnly), "LockRect");
        try
        {
            if (locked.Bits == 0 || locked.Pitch < rowBytes)
                throw new InvalidDataException("Direct3D returned an invalid BC1 row layout.");
            for (int row = 0; row < rows; ++row)
            {
                nint address = locked.Bits + row * locked.Pitch;
                if (upload)
                    Marshal.Copy(blocks, row * rowBytes, address, rowBytes);
                else
                    Marshal.Copy(address, blocks, row * rowBytes, rowBytes);
            }
        }
        finally
        {
            Check(Method<UnlockRect>(texture, 20)(texture, level), "UnlockRect");
        }
    }

    private static int BlockRows(int height) => (height + 3) / 4;
    private static int BlockRowBytes(int width) => (width + 3) / 4 * 8;

    private static T Method<T>(nint value, int slot) where T : Delegate =>
        Marshal.GetDelegateForFunctionPointer<T>(Marshal.ReadIntPtr(Marshal.ReadIntPtr(value), slot * IntPtr.Size));

    private static void ReleaseObject(nint value) => Method<Release>(value, 2)(value);

    private static void Check(int result, string operation)
    {
        if (result < 0)
            throw new InvalidOperationException($"Legacy BC1 bake: {operation} failed (0x{result:X8}).");
    }

    public void Dispose()
    {
        if (device != 0)
        {
            ReleaseObject(device);
            device = 0;
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PresentParameters
    {
        internal uint BackBufferWidth, BackBufferHeight, BackBufferFormat, BackBufferCount;
        internal uint MultiSampleType, MultiSampleQuality, SwapEffect;
        internal nint Window;
        internal uint Windowed, EnableAutoDepthStencil, AutoDepthStencilFormat, Flags, RefreshRate, PresentationInterval;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct LockedRect
    {
        internal int Pitch;
        internal nint Bits;
    }

    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    private delegate int CreateDevice(nint self, uint adapter, uint deviceType, nint window,
        uint flags, ref PresentParameters present, out nint created);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    private delegate int CreateTexture(nint self, int width, int height, int levels, uint usage,
        uint format, uint pool, out nint texture, nint sharedHandle);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    private delegate int LockRect(nint self, int level, out LockedRect locked, nint rect, uint flags);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    private delegate int UnlockRect(nint self, int level);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    private delegate uint Release(nint self);

    [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    [DllImport("d3d9.dll", ExactSpelling = true)]
    private static extern nint Direct3DCreate9(uint sdkVersion);

    [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    [DllImport("user32.dll", ExactSpelling = true)]
    private static extern nint GetDesktopWindow();

    [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    [DllImport("d3dx9_31.dll", EntryPoint = "D3DXFilterTexture", ExactSpelling = true)]
    private static extern int FilterTexture(nint texture, nint palette, uint sourceLevel, uint filter);

    [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    [DllImport("ucrtbase.dll", EntryPoint = "_controlfp_s", ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern int ControlFloatingPoint(out uint current, uint value, uint mask);
}
