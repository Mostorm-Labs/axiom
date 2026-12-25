using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace AxiomWpfDemo;

// The borrowed canvas HWND and runtime handle have the same dispatcher-thread lifetime.
internal sealed class AxiomSession : IDisposable
{
    private const uint AbiVersion = 1;
    private const int Busy = 7;
    private const string Dll = "axiom.dll";
    private ulong runtime;

    internal AxiomSession(IntPtr parent)
    {
        if (axiom_abi_version() != AbiVersion)
            throw new InvalidOperationException("Axiom Windows SDK ABI 版本不匹配。");

        var openJson = Marshal.StringToCoTaskMemUTF8("{}");
        try
        {
            var options = new Options
            {
                Size = (uint)Marshal.SizeOf<Options>(),
                AbiVersion = AbiVersion,
                ParentWindow = parent,
                OpenJson = openJson
            };
            var status = axiom_create(ref options, out runtime, out var error);
            CheckStatus(status, error == 0 ? null : TakeBuffer(error));
        }
        finally
        {
            Marshal.FreeCoTaskMem(openJson);
        }

        try
        {
            CheckStatus(axiom_window(runtime, out var window));
            Canvas = window;
        }
        catch
        {
            Dispose();
            throw;
        }
    }

    internal IntPtr Canvas { get; }

    internal JsonElement Call(object request, byte[]? payload = null)
    {
        var json = JsonSerializer.SerializeToUtf8Bytes(request);
        var status = axiom_call(runtime, json, (nuint)json.Length, payload, (nuint)(payload?.Length ?? 0),
            out var response, IntPtr.Zero);
        var reply = response == 0 ? null : TakeBuffer(response);
        CheckStatus(status, reply);
        using var document = JsonDocument.Parse(reply ?? throw new InvalidOperationException("画布没有返回响应。"));
        var result = document.RootElement;
        if (!result.GetProperty("ok").GetBoolean())
            throw new InvalidOperationException($"画布操作未完成（{result.GetProperty("code").GetString()}）。");
        return result.Clone();
    }

    internal JsonElement Read(string command) => Call(new { command }).GetProperty("value");

    internal void Control(string kind, object? value = null)
    {
        Control(value is null ? new { command = "control", kind } : new { command = "control", kind, value });
    }

    internal void Control(object request)
    {
        var receipt = Call(request);
        if (receipt.GetProperty("state").GetInt32() is not (1 or 2))
            throw new InvalidOperationException($"画布操作未完成（{receipt.GetProperty("state")}）。");
    }

    internal bool TryClose()
    {
        if (runtime == 0)
            return true;
        var status = axiom_close(runtime);
        if (status == Busy)
            return false;
        CheckStatus(status);
        runtime = 0;
        return true;
    }

    public void Dispose()
    {
        if (runtime == 0)
            return;
        CheckStatus(axiom_abandon(runtime));
        runtime = 0;
    }

    private static string TakeBuffer(ulong buffer)
    {
        try
        {
            CheckStatus(axiom_buffer_size(buffer, out var count));
            var bytes = new byte[checked((int)count)];
            CheckStatus(axiom_buffer_copy(buffer, bytes, count, IntPtr.Zero));
            return Encoding.UTF8.GetString(bytes);
        }
        finally
        {
            axiom_buffer_release(buffer);
        }
    }

    private static void CheckStatus(int status, string? detail = null)
    {
        if (status == Busy)
            throw new InvalidOperationException("请抬笔后重试。");
        if (status != 0)
            throw new InvalidOperationException($"Axiom Windows SDK 错误 {status}。{detail}");
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Options
    {
        public uint Size, AbiVersion;
        public IntPtr ParentWindow, AssetRoot, OpenJson, Snapshot;
        public nuint SnapshotSize;
        public IntPtr CallbackContext, OnOperation, OnError;
    }

    [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern uint axiom_abi_version();
    [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern int axiom_create(ref Options options, out ulong runtime, out ulong error);
    [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern int axiom_window(ulong runtime, out IntPtr window);
    [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern int axiom_call(ulong runtime, byte[] request, nuint size, byte[]? bytes,
        nuint bytesSize, out ulong response, IntPtr responseBytes);
    [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern int axiom_close(ulong runtime);
    [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern int axiom_abandon(ulong runtime);
    [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern int axiom_buffer_size(ulong buffer, out nuint size);
    [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern int axiom_buffer_copy(ulong buffer, [Out] byte[] output, nuint count, IntPtr written);
    [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
    private static extern int axiom_buffer_release(ulong buffer);
}
