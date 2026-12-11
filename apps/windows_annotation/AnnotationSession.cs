using System;
using System.Collections;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using System.Web.Script.Serialization;

// Runtime, HWND and command calls are confined to the WPF dispatcher thread.
namespace AxiomAnnotation
{
    internal sealed class AnnotationSession : IDisposable
    {
        private const uint AbiVersion = 1;
        private const int Busy = 7;
        private const string Dll = "axiom.dll";
        private readonly JavaScriptSerializer json = new JavaScriptSerializer();
        private readonly Dictionary<string, int> presets = new Dictionary<string, int>(StringComparer.Ordinal);
        private ulong runtime;

        internal AnnotationSession(IntPtr owner)
        {
            if (axiom_abi_version() != AbiVersion)
                throw new InvalidOperationException("Axiom Windows SDK ABI 版本不匹配。");

            var releaseHoldMs = uint.TryParse(Environment.GetEnvironmentVariable("AXIOM_WINDOWS_INK_RELEASE_HOLD_MS"),
                out var configuredHoldMs) && configuredHoldMs <= 250 ? configuredHoldMs : 80u;
            var open = Encoding.UTF8.GetBytes(json.Serialize(new
            {
                windowsAnnotationOverlay = true,
                windowsAnnotationInkPresenter = true,
                windowsInkReleaseHoldMs = releaseHoldMs,
                builtinFonts = false
            }) + "\0");
            var pinned = GCHandle.Alloc(open, GCHandleType.Pinned);
            try
            {
                var options = new Options
                {
                    Size = (uint)Marshal.SizeOf(typeof(Options)),
                    AbiVersion = AbiVersion,
                    ParentWindow = owner,
                    OpenJson = pinned.AddrOfPinnedObject()
                };
                ulong error;
                var status = axiom_create(ref options, out runtime, out error);
                try { CheckStatus(status, ReadBuffer(error)); }
                finally { ReleaseBuffer(error); }
            }
            finally { pinned.Free(); }

            try
            {
                var features = (Dictionary<string, object>)Request(new { command = "version" })["features"];
                object version;
                if (!features.TryGetValue("windowsAnnotationOverlay", out version) || Convert.ToInt32(version) != 1)
                    throw new InvalidOperationException("请使用支持透明批注画布的 Axiom Windows SDK。");

                IntPtr window;
                CheckStatus(axiom_window(runtime, out window));
                Canvas = window;
                foreach (Dictionary<string, object> preset in (IEnumerable)Request(new { command = "presets" })["value"])
                {
                    var profileId = (string)preset["profileId"];
                    var revision = Convert.ToInt32(preset["revision"]);
                    int current;
                    if (!presets.TryGetValue(profileId, out current) || revision > current)
                        presets[profileId] = revision;
                }
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        internal IntPtr Canvas { get; }

        internal void SelectBrush(string profileId)
        {
            int revision;
            if (!presets.TryGetValue(profileId, out revision))
                throw new InvalidOperationException("当前 Axiom SDK 缺少此画笔预设。");
            Control(new { command = "control", kind = "preset", profileId, revision });
        }

        internal void Control(object request)
        {
            var receipt = Request(request);
            var state = Convert.ToInt32(receipt["state"]);
            if (state != 1 && state != 2)
                throw new InvalidOperationException("画布仍在处理操作，请稍后重试。");
        }

        internal Dictionary<string, object> ReadState()
        {
            return (Dictionary<string, object>)Request(new { command = "state" })["value"];
        }

        internal void Present()
        {
            Request(new { command = "frame", force = true });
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

        private Dictionary<string, object> Request(object request)
        {
            var bytes = Encoding.UTF8.GetBytes(json.Serialize(request));
            ulong response;
            var status = axiom_call(runtime, bytes, (UIntPtr)bytes.Length, IntPtr.Zero, UIntPtr.Zero,
                                    out response, IntPtr.Zero);
            try
            {
                CheckStatus(status);
                var reply = json.Deserialize<Dictionary<string, object>>(ReadBuffer(response));
                if (!(bool)reply["ok"])
                {
                    object code;
                    reply.TryGetValue("code", out code);
                    throw new InvalidOperationException("画布操作未完成（" + code + "）。");
                }
                return reply;
            }
            finally { ReleaseBuffer(response); }
        }

        private static string ReadBuffer(ulong handle)
        {
            if (handle == 0)
                return string.Empty;
            UIntPtr size;
            CheckStatus(axiom_buffer_size(handle, out size));
            var bytes = new byte[checked((int)size.ToUInt64())];
            CheckStatus(axiom_buffer_copy(handle, bytes, size, IntPtr.Zero));
            return Encoding.UTF8.GetString(bytes);
        }

        private static void ReleaseBuffer(ulong handle)
        {
            if (handle != 0)
                axiom_buffer_release(handle);
        }

        private static void CheckStatus(int status, string detail = null)
        {
            if (status == Busy)
                throw new InvalidOperationException("请抬笔后重试。");
            if (status != 0)
                throw new InvalidOperationException("Axiom Windows SDK 错误 " + status + "。" + detail);
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct Options
        {
            public uint Size, AbiVersion;
            public IntPtr ParentWindow, AssetRoot, OpenJson, Snapshot;
            public UIntPtr SnapshotSize;
            public IntPtr CallbackContext, OnOperation, OnError;
        }

        [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
        private static extern uint axiom_abi_version();
        [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
        private static extern int axiom_create(ref Options options, out ulong runtime, out ulong error);
        [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
        private static extern int axiom_window(ulong runtime, out IntPtr window);
        [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
        private static extern int axiom_call(ulong runtime, byte[] request, UIntPtr size, IntPtr bytes,
            UIntPtr bytesSize, out ulong response, IntPtr responseBytes);
        [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
        private static extern int axiom_close(ulong runtime);
        [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
        private static extern int axiom_abandon(ulong runtime);
        [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
        private static extern int axiom_buffer_size(ulong buffer, out UIntPtr size);
        [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
        private static extern int axiom_buffer_copy(ulong buffer, [Out] byte[] output, UIntPtr size, IntPtr written);
        [DllImport(Dll, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
        private static extern int axiom_buffer_release(ulong buffer);
    }
}
