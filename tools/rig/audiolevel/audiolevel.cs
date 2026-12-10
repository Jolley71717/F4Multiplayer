// audiolevel: how loud the default playback device is, every 100 ms, written to a file.
//
// A WASAPI loopback capture of the default render device (the device "console" role), read through COM interop:
// IMMDeviceEnumerator -> IMMDevice -> IAudioClient (shared mode, AUDCLNT_STREAMFLAGS_LOOPBACK) -> IAudioCaptureClient.
// One line per 100 ms window of the local clock:
//   [HH:MM:SS.mmm] rms=0.01234 peak=0.04567 rmsDb=-38.2 peakDb=-26.8 frames=4800
// The time is the window's start, in the plugin log's format. rms and peak are linear, 0..1 of full scale, over every
// sample of every channel the window got; rmsDb and peakDb are the same in dBFS (-120.0 for silence). frames is how many
// sample frames arrived in the window. A loopback capture gets no packets at all while nothing plays: such a window is
// written as rms=0 peak=0 frames=0, so the file has a line for every 100 ms either way.
//
// Usage: audiolevel.exe <out file> [seconds]
//   Runs until killed (or Ctrl+C), or for <seconds> when given. Appends to the file; each line is flushed as it is
//   written, so the file can be read while the recorder runs. The first line written is a "#" comment naming the device
//   and its format. Exit codes: 0 done, 1 bad arguments, 2 no default render device, 3 the capture failed.
//
// Build (no NuGet, .NET Framework 4.x compiler):
//   C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe /nologo /optimize /platform:x64 /out:audiolevel.exe audiolevel.cs
using System;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;

namespace AudioLevel
{
	[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")]
	class MMDeviceEnumeratorClass { }

	[ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
	interface IMMDeviceEnumerator
	{
		void EnumAudioEndpoints(int dataFlow, int stateMask, out IntPtr devices);
		void GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice device);
	}

	[ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
	interface IMMDevice
	{
		void Activate(ref Guid iid, int clsCtx, IntPtr activationParams, [MarshalAs(UnmanagedType.IUnknown)] out object iface);
		void OpenPropertyStore(int access, out IPropertyStore store);
		void GetId([MarshalAs(UnmanagedType.LPWStr)] out string id);
	}

	[StructLayout(LayoutKind.Sequential)]
	struct PropertyKey { public Guid fmtid; public int pid; }

	[StructLayout(LayoutKind.Sequential)]
	struct PropVariant { public ushort vt; public ushort r1, r2, r3; public IntPtr p; public IntPtr p2; }

	[ComImport, Guid("886D8EEB-8CF2-4446-8D02-CDBA1DBDCF99"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
	interface IPropertyStore
	{
		void GetCount(out int count);
		void GetAt(int index, out PropertyKey key);
		void GetValue(ref PropertyKey key, out PropVariant value);
	}

	[ComImport, Guid("1CB9AD4C-DBFA-4C32-B178-C2F568A703B2"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
	interface IAudioClient
	{
		void Initialize(int shareMode, int streamFlags, long bufferDuration, long periodicity, IntPtr format, IntPtr sessionGuid);
		void GetBufferSize(out uint frames);
		void GetStreamLatency(out long latency);
		void GetCurrentPadding(out uint frames);
		[PreserveSig] int IsFormatSupported(int shareMode, IntPtr format, out IntPtr closest);
		void GetMixFormat(out IntPtr format);
		void GetDevicePeriod(out long defaultPeriod, out long minimumPeriod);
		void Start();
		void Stop();
		void Reset();
		void SetEventHandle(IntPtr handle);
		void GetService(ref Guid iid, [MarshalAs(UnmanagedType.IUnknown)] out object service);
	}

	[ComImport, Guid("C8ADBD64-E71E-48A0-A4DE-185C395CD317"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
	interface IAudioCaptureClient
	{
		[PreserveSig] int GetBuffer(out IntPtr data, out uint frames, out uint flags, out ulong devicePosition, out ulong qpcPosition);
		void ReleaseBuffer(uint frames);
		void GetNextPacketSize(out uint frames);
	}

	static class Program
	{
		const int eRender = 0, eConsole = 0;
		const int CLSCTX_ALL = 23;
		const int AUDCLNT_SHAREMODE_SHARED = 0;
		const int AUDCLNT_STREAMFLAGS_LOOPBACK = 0x00020000;
		const uint AUDCLNT_BUFFERFLAGS_SILENT = 0x2;
		const int WINDOW_MS = 100;
		static readonly Guid IID_IAudioClient = new Guid("1CB9AD4C-DBFA-4C32-B178-C2F568A703B2");
		static readonly Guid IID_IAudioCaptureClient = new Guid("C8ADBD64-E71E-48A0-A4DE-185C395CD317");
		static readonly Guid SUBTYPE_PCM = new Guid("00000001-0000-0010-8000-00AA00389B71");
		static readonly Guid SUBTYPE_FLOAT = new Guid("00000003-0000-0010-8000-00AA00389B71");

		[DllImport("ole32.dll")] static extern void CoTaskMemFree(IntPtr p);
		[DllImport("ole32.dll")] static extern int PropVariantClear(ref PropVariant pv);

		static volatile bool stop;

		static string FriendlyName(IMMDevice device)
		{
			try {
				IPropertyStore store; device.OpenPropertyStore(0, out store);
				var key = new PropertyKey { fmtid = new Guid("A45C254E-DF1C-4EFD-8020-67D146A850E0"), pid = 14 };
				PropVariant v; store.GetValue(ref key, out v);
				string name = v.vt == 31 ? Marshal.PtrToStringUni(v.p) : "?";  // VT_LPWSTR
				PropVariantClear(ref v);
				return name;
			} catch (Exception) { return "?"; }
		}

		static string Stamp(DateTime t)
		{
			return "[" + t.ToString("HH:mm:ss.fff", CultureInfo.InvariantCulture) + "]";
		}

		static string Db(double v)
		{
			return (v > 1e-6 ? 20.0 * Math.Log10(v) : -120.0).ToString("0.0", CultureInfo.InvariantCulture);
		}

		[MTAThread]
		static int Main(string[] args)
		{
			if (args.Length < 1 || args.Length > 2 || args[0].StartsWith("-")) {
				Console.Error.WriteLine("usage: audiolevel.exe <out file> [seconds]");
				return 1;
			}
			double seconds = 0;
			if (args.Length == 2 && (!double.TryParse(args[1], NumberStyles.Float, CultureInfo.InvariantCulture, out seconds) || seconds <= 0)) {
				Console.Error.WriteLine("seconds must be a positive number");
				return 1;
			}
			Console.CancelKeyPress += delegate(object s, ConsoleCancelEventArgs e) { e.Cancel = true; stop = true; };

			IMMDevice device;
			try {
				var enumerator = (IMMDeviceEnumerator)new MMDeviceEnumeratorClass();
				enumerator.GetDefaultAudioEndpoint(eRender, eConsole, out device);
			} catch (Exception e) {
				Console.Error.WriteLine("no default render device: " + e.Message);
				return 2;
			}

			var stream = new FileStream(args[0], FileMode.Append, FileAccess.Write, FileShare.ReadWrite | FileShare.Delete);
			var output = new StreamWriter(stream) { AutoFlush = true };
			try {
				Guid iid = IID_IAudioClient;
				object o; device.Activate(ref iid, CLSCTX_ALL, IntPtr.Zero, out o);
				var client = (IAudioClient)o;
				IntPtr format; client.GetMixFormat(out format);
				int tag = Marshal.ReadInt16(format, 0) & 0xFFFF;
				int channels = Marshal.ReadInt16(format, 2);
				int rate = Marshal.ReadInt32(format, 4);
				int blockAlign = Marshal.ReadInt16(format, 12);
				int bits = Marshal.ReadInt16(format, 14);
				bool isFloat = tag == 3;
				if (tag == 0xFFFE) {  // WAVE_FORMAT_EXTENSIBLE: the sub-format GUID at offset 24
					var raw = new byte[16]; Marshal.Copy(IntPtr.Add(format, 24), raw, 0, 16);
					var sub = new Guid(raw);
					isFloat = sub == SUBTYPE_FLOAT;
					if (!isFloat && sub != SUBTYPE_PCM) throw new NotSupportedException("mix format sub-type " + sub);
				} else if (tag != 1 && tag != 3) {
					throw new NotSupportedException("mix format tag " + tag);
				}
				if (isFloat ? bits != 32 : (bits != 16 && bits != 24 && bits != 32)) throw new NotSupportedException(bits + "-bit samples");
				client.Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 10000000, 0, format, IntPtr.Zero);
				CoTaskMemFree(format);
				Guid ciid = IID_IAudioCaptureClient;
				object c; client.GetService(ref ciid, out c);
				var capture = (IAudioCaptureClient)c;

				string id; device.GetId(out id);
				output.WriteLine("# " + Stamp(DateTime.Now) + " audiolevel: loopback of the default render device '" + FriendlyName(device) + "' (" + id + "), "
					+ rate + " Hz, " + channels + " ch, " + bits + "-bit " + (isFloat ? "float" : "PCM")
					+ "; per " + WINDOW_MS + " ms: rms and peak linear 0..1 of full scale, rmsDb and peakDb in dBFS (-120.0 = silence)");
				client.Start();

				int bytesPerSample = bits / 8;
				var buffer = new byte[0];
				DateTime start = DateTime.Now;
				DateTime end = seconds > 0 ? start.AddSeconds(seconds) : DateTime.MaxValue;
				// windows on the clock's 100 ms boundaries
				DateTime windowStart = new DateTime(start.Ticks - start.Ticks % (WINDOW_MS * TimeSpan.TicksPerMillisecond), start.Kind);
				DateTime windowEnd = windowStart.AddMilliseconds(WINDOW_MS);
				double sumSquares = 0, peak = 0; long samples = 0, frames = 0;
				while (!stop) {
					uint packet; capture.GetNextPacketSize(out packet);
					while (packet > 0) {
						IntPtr data; uint n, flags; ulong devPos, qpc;
						int hr = capture.GetBuffer(out data, out n, out flags, out devPos, out qpc);
						if (hr < 0) Marshal.ThrowExceptionForHR(hr);
						if (n > 0) {
							int count = (int)n * channels;
							frames += n; samples += count;
							if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0) {
								int bytes = (int)n * blockAlign;
								if (buffer.Length < bytes) buffer = new byte[bytes];
								Marshal.Copy(data, buffer, 0, bytes);
								for (int f = 0; f < (int)n; f++) {
									int at = f * blockAlign;
									for (int ch = 0; ch < channels; ch++, at += bytesPerSample) {
										double s;
										if (isFloat) s = BitConverter.ToSingle(buffer, at);
										else if (bits == 16) s = BitConverter.ToInt16(buffer, at) / 32768.0;
										else if (bits == 24) s = ((buffer[at] << 8 | buffer[at + 1] << 16 | buffer[at + 2] << 24) >> 8) / 8388608.0;
										else s = BitConverter.ToInt32(buffer, at) / 2147483648.0;
										double a = Math.Abs(s);
										sumSquares += s * s;
										if (a > peak) peak = a;
									}
								}
							}
						}
						capture.ReleaseBuffer(n);
						capture.GetNextPacketSize(out packet);
					}
					DateTime now = DateTime.Now;
					while (now >= windowEnd) {
						double rms = samples > 0 ? Math.Sqrt(sumSquares / samples) : 0.0;
						output.WriteLine(Stamp(windowStart) + " rms=" + rms.ToString("0.00000", CultureInfo.InvariantCulture)
							+ " peak=" + peak.ToString("0.00000", CultureInfo.InvariantCulture)
							+ " rmsDb=" + Db(rms) + " peakDb=" + Db(peak) + " frames=" + frames);
						sumSquares = 0; peak = 0; samples = 0; frames = 0;
						windowStart = windowEnd; windowEnd = windowStart.AddMilliseconds(WINDOW_MS);
					}
					if (now >= end) break;
					Thread.Sleep(5);
				}
				client.Stop();
				output.WriteLine("# " + Stamp(DateTime.Now) + " audiolevel: stopped");
				return 0;
			} catch (Exception e) {
				output.WriteLine("# " + Stamp(DateTime.Now) + " audiolevel: capture failed: " + e.Message);
				Console.Error.WriteLine("capture failed: " + e);
				return 3;
			} finally {
				output.Dispose();
			}
		}
	}
}
