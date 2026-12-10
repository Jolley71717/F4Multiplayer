// setdefault: lists the playback devices, or makes one the default and turns it up.
//
//   setdefault.exe list
//     One line per active render endpoint: its name, id, whether it is the default for the console, multimedia and
//     communications roles, its master volume (0..1) and mute.
//   setdefault.exe set <name part> [volume 0..1]
//     The active render endpoint whose name holds <name part> (case-insensitive; exactly one must match) becomes the
//     default for the console and multimedia roles, is unmuted and set to <volume> (default 1.0). Prints the old default
//     of each role first ("none" when there was none) and the old volume and mute, then the new state.
//
// The default is set through IPolicyConfig (CLSID 870AF99C-171D-4F9E-AF0D-E63DF40C2BC9), the interface the Sound
// control panel uses. It is undocumented; its layout below is the Windows 7 and later one. Run it in the user's
// desktop session (on the rig's VM: C:\F4MP\in-vm-run.ps1), since the defaults it reads and sets are that user's.
//
// Build (no NuGet, .NET Framework 4.x compiler):
//   C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe /nologo /optimize /platform:x64 /out:setdefault.exe setdefault.cs
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;

namespace SetDefault
{
	[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")]
	class MMDeviceEnumeratorClass { }

	[ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
	interface IMMDeviceEnumerator
	{
		void EnumAudioEndpoints(int dataFlow, int stateMask, out IMMDeviceCollection devices);
		[PreserveSig] int GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice device);
	}

	[ComImport, Guid("0BD7A1BE-7A1A-44DB-8397-CC5392387B5E"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
	interface IMMDeviceCollection
	{
		void GetCount(out int count);
		void Item(int index, out IMMDevice device);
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

	[ComImport, Guid("5CDF2C82-841E-4546-9722-0CF74078229A"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
	interface IAudioEndpointVolume
	{
		void RegisterControlChangeNotify(IntPtr notify);
		void UnregisterControlChangeNotify(IntPtr notify);
		void GetChannelCount(out uint count);
		void SetMasterVolumeLevel(float db, ref Guid context);
		void SetMasterVolumeLevelScalar(float level, ref Guid context);
		void GetMasterVolumeLevel(out float db);
		void GetMasterVolumeLevelScalar(out float level);
		void SetChannelVolumeLevel(uint channel, float db, ref Guid context);
		void SetChannelVolumeLevelScalar(uint channel, float level, ref Guid context);
		void GetChannelVolumeLevel(uint channel, out float db);
		void GetChannelVolumeLevelScalar(uint channel, out float level);
		void SetMute([MarshalAs(UnmanagedType.Bool)] bool mute, ref Guid context);
		void GetMute([MarshalAs(UnmanagedType.Bool)] out bool mute);
	}

	// IPolicyConfig (Windows 7 and later). Only SetDefaultEndpoint is called; the methods before it hold its vtable slot.
	[ComImport, Guid("F8679F50-850A-41CF-9C72-430F290290C8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
	interface IPolicyConfig
	{
		void GetMixFormat([MarshalAs(UnmanagedType.LPWStr)] string id, out IntPtr format);
		void GetDeviceFormat([MarshalAs(UnmanagedType.LPWStr)] string id, int isDefault, out IntPtr format);
		void ResetDeviceFormat([MarshalAs(UnmanagedType.LPWStr)] string id);
		void SetDeviceFormat([MarshalAs(UnmanagedType.LPWStr)] string id, IntPtr endpointFormat, IntPtr mixFormat);
		void GetProcessingPeriod([MarshalAs(UnmanagedType.LPWStr)] string id, int isDefault, out long defaultPeriod, out long minimumPeriod);
		void SetProcessingPeriod([MarshalAs(UnmanagedType.LPWStr)] string id, IntPtr period);
		void GetShareMode([MarshalAs(UnmanagedType.LPWStr)] string id, IntPtr mode);
		void SetShareMode([MarshalAs(UnmanagedType.LPWStr)] string id, IntPtr mode);
		void GetPropertyValue([MarshalAs(UnmanagedType.LPWStr)] string id, int fxStore, IntPtr key, IntPtr value);
		void SetPropertyValue([MarshalAs(UnmanagedType.LPWStr)] string id, int fxStore, IntPtr key, IntPtr value);
		void SetDefaultEndpoint([MarshalAs(UnmanagedType.LPWStr)] string id, int role);
		void SetEndpointVisibility([MarshalAs(UnmanagedType.LPWStr)] string id, int visible);
	}

	[ComImport, Guid("870AF99C-171D-4F9E-AF0D-E63DF40C2BC9")]
	class PolicyConfigClient { }

	static class Program
	{
		const int eRender = 0, DEVICE_STATE_ACTIVE = 1, CLSCTX_ALL = 23;
		static readonly string[] RoleNames = { "console", "multimedia", "communications" };

		[DllImport("ole32.dll")] static extern int PropVariantClear(ref PropVariant pv);

		class Endpoint { public IMMDevice Device; public string Id; public string Name; }

		static string FriendlyName(IMMDevice device)
		{
			try {
				IPropertyStore store; device.OpenPropertyStore(0, out store);
				var key = new PropertyKey { fmtid = new Guid("A45C254E-DF1C-4EFD-8020-67D146A850E0"), pid = 14 };
				PropVariant v; store.GetValue(ref key, out v);
				string name = v.vt == 31 ? Marshal.PtrToStringUni(v.p) : "?";
				PropVariantClear(ref v);
				return name;
			} catch (Exception) { return "?"; }
		}

		static List<Endpoint> Endpoints(IMMDeviceEnumerator enumerator)
		{
			var list = new List<Endpoint>();
			IMMDeviceCollection all; enumerator.EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, out all);
			int count; all.GetCount(out count);
			for (int i = 0; i < count; i++) {
				IMMDevice d; all.Item(i, out d);
				string id; d.GetId(out id);
				list.Add(new Endpoint { Device = d, Id = id, Name = FriendlyName(d) });
			}
			return list;
		}

		// the default endpoint's id for a role, or null when there is none
		static string DefaultId(IMMDeviceEnumerator enumerator, int role)
		{
			IMMDevice d;
			if (enumerator.GetDefaultAudioEndpoint(eRender, role, out d) != 0 || d == null) return null;
			string id; d.GetId(out id);
			return id;
		}

		static IAudioEndpointVolume Volume(IMMDevice device)
		{
			Guid iid = typeof(IAudioEndpointVolume).GUID;
			object o; device.Activate(ref iid, CLSCTX_ALL, IntPtr.Zero, out o);
			return (IAudioEndpointVolume)o;
		}

		static string State(IMMDevice device)
		{
			var v = Volume(device);
			float level; v.GetMasterVolumeLevelScalar(out level);
			bool mute; v.GetMute(out mute);
			return "volume=" + level.ToString("0.00", CultureInfo.InvariantCulture) + " mute=" + (mute ? "yes" : "no");
		}

		static void Print(IMMDeviceEnumerator enumerator, List<Endpoint> endpoints)
		{
			var defaults = new string[3];
			for (int r = 0; r < 3; r++) defaults[r] = DefaultId(enumerator, r);
			for (int r = 0; r < 3; r++) {
				string name = "none";
				foreach (var e in endpoints) if (e.Id == defaults[r]) name = "'" + e.Name + "'";
				Console.WriteLine("default " + RoleNames[r] + ": " + name);
			}
			foreach (var e in endpoints) {
				var roles = new List<string>();
				for (int r = 0; r < 3; r++) if (e.Id == defaults[r]) roles.Add(RoleNames[r]);
				Console.WriteLine("render '" + e.Name + "' " + State(e.Device) + " default=" + (roles.Count > 0 ? string.Join(",", roles.ToArray()) : "-") + " id=" + e.Id);
			}
			if (endpoints.Count == 0) Console.WriteLine("no active render endpoint");
		}

		[STAThread]
		static int Main(string[] args)
		{
			if (args.Length < 1 || (args[0] != "list" && args[0] != "set") || (args[0] == "set" && (args.Length < 2 || args.Length > 3))) {
				Console.Error.WriteLine("usage: setdefault.exe list | set <name part> [volume 0..1]");
				return 1;
			}
			try {
				var enumerator = (IMMDeviceEnumerator)new MMDeviceEnumeratorClass();
				var endpoints = Endpoints(enumerator);
				if (args[0] == "list") { Print(enumerator, endpoints); return 0; }

				float volume = 1.0f;
				if (args.Length == 3 && (!float.TryParse(args[2], NumberStyles.Float, CultureInfo.InvariantCulture, out volume) || volume < 0 || volume > 1)) {
					Console.Error.WriteLine("volume must be 0..1");
					return 1;
				}
				var matches = endpoints.FindAll(delegate(Endpoint e) { return e.Name.IndexOf(args[1], StringComparison.OrdinalIgnoreCase) >= 0; });
				if (matches.Count != 1) {
					Console.Error.WriteLine(matches.Count + " active render endpoints match '" + args[1] + "' (one must):");
					Print(enumerator, endpoints);
					return 2;
				}
				var target = matches[0];
				Console.WriteLine("before:");
				Print(enumerator, endpoints);

				var policy = (IPolicyConfig)new PolicyConfigClient();
				policy.SetDefaultEndpoint(target.Id, 0);  // console
				policy.SetDefaultEndpoint(target.Id, 1);  // multimedia
				var v = Volume(target.Device);
				Guid none = Guid.Empty;
				v.SetMute(false, ref none);
				v.SetMasterVolumeLevelScalar(volume, ref none);

				Console.WriteLine("after:");
				Print(enumerator, Endpoints(enumerator));
				string now0 = DefaultId(enumerator, 0), now1 = DefaultId(enumerator, 1);
				if (now0 != target.Id || now1 != target.Id) { Console.Error.WriteLine("the default did not change"); return 3; }
				return 0;
			} catch (Exception e) {
				Console.Error.WriteLine("failed: " + e);
				return 4;
			}
		}
	}
}
