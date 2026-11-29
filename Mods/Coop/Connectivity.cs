using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Reflection;
using System.Text;
using System.Xml.Linq;
using SWH2.Core;

namespace SWH2.Mods.Coop;

/// <summary>
/// What the host can do so a guest gets through over the internet: open the port on the router (UPnP IGD:
/// SSDP discovery + SOAP AddPortMapping), tell when that can't work (the router has no public address:
/// provider CGNAT or a second router), and check / fix the Windows Firewall rules of the game exe.
/// No third-party service is asked anything: the public address comes from the router.
/// </summary>
public static class Connectivity
{
    public const string MappingName = "SteamWorld Heist 2 (NE Co-op)";
    /// <summary>12 h: a forgotten mapping goes away by itself; the loader renews it at every host start.</summary>
    const int LeaseSeconds = 12 * 3600;

    public enum PortState { Opened, NoRouter, NoPublicAddress, Taken, Failed }

    public sealed record PortResult(PortState State, string Message, string? PublicAddress = null);

    // ---- UPnP -------------------------------------------------------------------------

    /// <summary>The router's WANIPConnection / WANPPPConnection service, and our address as the router sees it.</summary>
    sealed record Gateway(string ControlUrl, string ServiceType, IPAddress LocalAddress, string Name);

    /// <summary>Opens TCP <paramref name="port"/> on the router to this PC (renewing our own mapping). <paramref name="force"/>: also when the router has no public address (tests).</summary>
    public static PortResult OpenPort(int port, bool force = false)
    {
        Gateway? gw;
        try { gw = FindGateway(); }
        catch (Exception ex) when (ex is SocketException or WebException or IOException or System.Xml.XmlException) { gw = null; }
        if (gw == null)
            return new(PortState.NoRouter, "No router answered UPnP (it's off in the router's settings, or not supported). " +
                                          $"Forward TCP port {port} to {LanAddress()} by hand in the router, or play through Steam / a VPN.");
        string? wan = null;
        try { wan = Soap(gw, "GetExternalIPAddress", []).GetValueOrDefault("NewExternalIPAddress"); }
        catch (Exception ex) when (ex is WebException or IOException or System.Xml.XmlException) { }
        if (!force && wan != null && IPAddress.TryParse(wan, out var wanIp) && !IsPublic(wanIp))
            return new(PortState.NoPublicAddress,
                $"Your router's internet address is {wan}: not a public one (your provider shares one address between customers — CGNAT — or " +
                "there is a second router in front). A guest can't reach you directly whatever is opened: play through Steam (Join game " +
                "in the friends list) or a virtual LAN (Radmin VPN, ZeroTier, Tailscale).");

        var args = new List<(string, string)>
        {
            ("NewRemoteHost", ""), ("NewExternalPort", port.ToString()), ("NewProtocol", "TCP"), ("NewInternalPort", port.ToString()),
            ("NewInternalClient", gw.LocalAddress.ToString()), ("NewEnabled", "1"), ("NewPortMappingDescription", MappingName),
            ("NewLeaseDuration", LeaseSeconds.ToString()),
        };
        string? error = TryAdd(gw, args);
        if (error is "725") { args[^1] = ("NewLeaseDuration", "0"); error = TryAdd(gw, args); } // OnlyPermanentLeasesSupported
        if (error is "718")   // ConflictInMappingEntry: ours from before (other address / lease) or another PC's
        {
            string? owner = null;
            try
            {
                owner = Soap(gw, "GetSpecificPortMappingEntry", [("NewRemoteHost", ""), ("NewExternalPort", port.ToString()), ("NewProtocol", "TCP")])
                    .GetValueOrDefault("NewInternalClient");
            }
            catch (Exception ex) when (ex is WebException or IOException or System.Xml.XmlException) { }
            if (owner != null && owner != gw.LocalAddress.ToString())
                return new(PortState.Taken, $"Port {port} on the router already goes to another device ({owner}). Pick another port.");
            ClosePort(port, gw);
            error = TryAdd(gw, args);
        }
        if (error != null)
            return new(PortState.Failed, $"The router ({gw.Name}) refused to open port {port} (UPnP error {error}). Forward it by hand " +
                                         $"to {gw.LocalAddress}, or play through Steam / a VPN.");
        string? address = wan != null ? $"{wan}:{port}" : null;
        return new(PortState.Opened, $"Port {port} opened on the router ({gw.Name}) to this PC ({gw.LocalAddress})." +
                                     (address != null ? $" Internet address for the guest: {address}" : " The router didn't tell its internet address."), address);
    }

    public static bool ClosePort(int port)
    {
        try { return FindGateway() is { } gw && ClosePort(port, gw); }
        catch (Exception ex) when (ex is SocketException or WebException or IOException or System.Xml.XmlException) { return false; }
    }

    static bool ClosePort(int port, Gateway gw)
    {
        try { Soap(gw, "DeletePortMapping", [("NewRemoteHost", ""), ("NewExternalPort", port.ToString()), ("NewProtocol", "TCP")]); return true; }
        catch (WebException ex) when (UpnpError(ex) == "714") { return true; }   // NoSuchEntryInArray: nothing to close
        catch (Exception ex) when (ex is WebException or IOException or System.Xml.XmlException) { return false; }
    }

    /// <summary>null = done, else the UPnP error code (or the HTTP / socket error text).</summary>
    static string? TryAdd(Gateway gw, List<(string, string)> args)
    {
        try { Soap(gw, "AddPortMapping", args); return null; }
        catch (WebException ex) { return UpnpError(ex) ?? ex.Message; }
        catch (Exception ex) when (ex is IOException or System.Xml.XmlException) { return ex.Message; }
    }

    static Gateway? _gateway;

    /// <summary>SSDP M-SEARCH from every IPv4 interface (and straight to each default gateway), then the first description with a WAN service.</summary>
    static Gateway? FindGateway()
    {
        if (_gateway != null) return _gateway;
        string[] targets = ["urn:schemas-upnp-org:device:InternetGatewayDevice:1", "urn:schemas-upnp-org:device:InternetGatewayDevice:2",
                            "urn:schemas-upnp-org:service:WANIPConnection:1", "urn:schemas-upnp-org:service:WANPPPConnection:1"];
        var sockets = new List<(UdpClient Udp, IPAddress Local)>();
        try
        {
            foreach (var (local, gateways) in Interfaces())
            {
                var udp = new UdpClient(new IPEndPoint(local, 0));
                sockets.Add((udp, local));
                foreach (var st in targets)
                {
                    var msg = Encoding.ASCII.GetBytes($"M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: {st}\r\n\r\n");
                    foreach (var to in gateways.Select(g => new IPEndPoint(g, 1900)).Append(new IPEndPoint(IPAddress.Parse("239.255.255.250"), 1900)))
                        try { udp.Send(msg, msg.Length, to); } catch (SocketException) { }
                }
            }
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var until = DateTime.UtcNow.AddSeconds(2.5);
            while (DateTime.UtcNow < until)
            {
                bool any = false;
                foreach (var (udp, local) in sockets)
                {
                    while (udp.Available > 0)
                    {
                        any = true;
                        var from = new IPEndPoint(IPAddress.Any, 0);
                        var reply = Encoding.ASCII.GetString(udp.Receive(ref from));
                        var location = reply.Split('\n').Select(l => l.Trim()).FirstOrDefault(l => l.StartsWith("LOCATION:", StringComparison.OrdinalIgnoreCase))?.Substring(9).Trim();
                        if (location == null || !seen.Add(location)) continue;
                        try
                        {
                            if (ReadDescription(location, local) is { } gw) return _gateway = gw;
                        }
                        catch (Exception ex) when (ex is WebException or IOException or System.Xml.XmlException or UriFormatException) { }
                    }
                }
                if (!any) Thread.Sleep(50);
            }
            return null;
        }
        finally { foreach (var (udp, _) in sockets) udp.Close(); }
    }

    /// <summary>Up IPv4 interfaces with a default gateway (VPN adapters without one are no way to the internet router).</summary>
    static List<(IPAddress Local, List<IPAddress> Gateways)> Interfaces()
    {
        var list = new List<(IPAddress, List<IPAddress>)>();
        foreach (var nic in NetworkInterface.GetAllNetworkInterfaces())
        {
            if (nic.OperationalStatus != OperationalStatus.Up || nic.NetworkInterfaceType == NetworkInterfaceType.Loopback) continue;
            var props = nic.GetIPProperties();
            var gws = props.GatewayAddresses.Select(g => g.Address).Where(g => g.AddressFamily == AddressFamily.InterNetwork && !g.Equals(IPAddress.Any)).ToList();
            if (gws.Count == 0) continue;
            foreach (var a in props.UnicastAddresses)
                if (a.Address.AddressFamily == AddressFamily.InterNetwork && !IPAddress.IsLoopback(a.Address)) list.Add((a.Address, gws));
        }
        return list;
    }

    /// <summary>This PC's address in the home network (the interface with a default gateway), for messages.</summary>
    public static string LanAddress() => Interfaces().Select(i => i.Local.ToString()).FirstOrDefault() ?? "this PC";

    static Gateway? ReadDescription(string location, IPAddress local)
    {
        var doc = XDocument.Parse(Http("GET", location, null, null));
        var ns = doc.Root!.Name.Namespace;
        string name = doc.Descendants(ns + "friendlyName").FirstOrDefault()?.Value ?? new Uri(location).Host;
        var baseUrl = doc.Root.Element(ns + "URLBase")?.Value is { Length: > 0 } b ? new Uri(b) : new Uri(location);
        var service = doc.Descendants(ns + "service")
            .Select(s => (Type: s.Element(ns + "serviceType")?.Value ?? "", Control: s.Element(ns + "controlURL")?.Value ?? ""))
            .Where(s => s.Control.Length > 0 && (s.Type.Contains(":WANIPConnection:") || s.Type.Contains(":WANPPPConnection:")))
            .OrderBy(s => s.Type.Contains(":WANIPConnection:") ? 0 : 1)
            .FirstOrDefault();
        return service.Type is { Length: > 0 } ? new Gateway(new Uri(baseUrl, service.Control).ToString(), service.Type, local, name) : null;
    }

    static Dictionary<string, string> Soap(Gateway gw, string action, IEnumerable<(string Name, string Value)> args)
    {
        var body = new StringBuilder();
        body.Append("<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>");
        body.Append($"<u:{action} xmlns:u=\"{gw.ServiceType}\">");
        foreach (var (n, v) in args) body.Append($"<{n}>{System.Security.SecurityElement.Escape(v)}</{n}>");
        body.Append($"</u:{action}></s:Body></s:Envelope>");
        var reply = XDocument.Parse(Http("POST", gw.ControlUrl, body.ToString(), $"\"{gw.ServiceType}#{action}\""));
        return reply.Descendants().Where(e => !e.HasElements).GroupBy(e => e.Name.LocalName).ToDictionary(g => g.Key, g => g.First().Value);
    }

    static string Http(string method, string url, string? body, string? soapAction)
    {
        var req = (HttpWebRequest)WebRequest.Create(url);
        req.Method = method;
        req.Timeout = req.ReadWriteTimeout = 4000;
        req.Proxy = null;   // the router is in the home network
        if (body != null)
        {
            req.ContentType = "text/xml; charset=\"utf-8\"";
            req.Headers.Add("SOAPAction", soapAction);
            var data = Encoding.UTF8.GetBytes(body);
            req.ContentLength = data.Length;
            using var s = req.GetRequestStream();
            s.Write(data, 0, data.Length);
        }
        using var resp = req.GetResponse();
        using var r = new StreamReader(resp.GetResponseStream()!);
        return r.ReadToEnd();
    }

    /// <summary>The errorCode of a SOAP fault (HTTP 500 with a UPnPError body).</summary>
    static string? UpnpError(WebException ex)
    {
        try
        {
            if (ex.Response?.GetResponseStream() is not { } s) return null;
            using var r = new StreamReader(s);
            return XDocument.Parse(r.ReadToEnd()).Descendants().FirstOrDefault(e => e.Name.LocalName == "errorCode")?.Value;
        }
        catch (Exception e) when (e is IOException or System.Xml.XmlException) { return null; }
    }

    /// <summary>False for private (10/8, 172.16/12, 192.168/16), CGNAT (100.64/10), link-local and empty addresses.</summary>
    public static bool IsPublic(IPAddress ip)
    {
        var b = ip.GetAddressBytes();
        if (b.Length != 4) return true;
        return !(b[0] == 0 || b[0] == 10 || b[0] == 127 || (b[0] == 172 && b[1] >= 16 && b[1] < 32) || (b[0] == 192 && b[1] == 168) ||
                 (b[0] == 100 && b[1] >= 64 && b[1] < 128) || (b[0] == 169 && b[1] == 254));
    }

    // ---- Windows Firewall -------------------------------------------------------------

    public enum FirewallState { Allowed, Blocked, NoRule, Off, Unknown }

    /// <summary>Inbound rules for the game exe (HNetCfg.FwPolicy2, readable without admin rights). Other firewalls (antivirus) aren't seen.</summary>
    public static FirewallState CheckFirewall(GameInstall game)
    {
        try
        {
            var type = Type.GetTypeFromProgID("HNetCfg.FwPolicy2");
            if (type == null) return FirewallState.Unknown;
            object policy = Activator.CreateInstance(type)!;
            int profiles = (int)Get(policy, "CurrentProfileTypes");
            bool on = false;
            foreach (int p in new[] { 1, 2, 4 })   // domain, private, public
                if ((profiles & p) != 0 && (bool)type.InvokeMember("FirewallEnabled", BindingFlags.GetProperty, null, policy, [p])) on = true;
            if (!on) return FirewallState.Off;
            bool allow = false, block = false;
            foreach (object rule in (System.Collections.IEnumerable)Get(policy, "Rules"))
            {
                if (Get(rule, "ApplicationName") is not string app || !string.Equals(app, game.ExePath, StringComparison.OrdinalIgnoreCase)) continue;
                if ((int)Get(rule, "Direction") != 1 || !(bool)Get(rule, "Enabled") || ((int)Get(rule, "Profiles") & profiles) == 0) continue;
                int protocol = (int)Get(rule, "Protocol");
                if (protocol is not (6 or 256)) continue;   // TCP or any
                if ((int)Get(rule, "Action") == 0) block = true; else allow = true;
            }
            return block ? FirewallState.Blocked : allow ? FirewallState.Allowed : FirewallState.NoRule;
        }
        catch (Exception ex) when (ex is System.Runtime.InteropServices.COMException or TargetInvocationException or InvalidCastException or UnauthorizedAccessException)
        {
            return FirewallState.Unknown;
        }
    }

    static object Get(object com, string name) => com.GetType().InvokeMember(name, BindingFlags.GetProperty, null, com, null)!;

    /// <summary>
    /// Replaces the game exe's inbound rules (a block rule is what "Cancel" in Windows' own question leaves) with one
    /// allow rule for every network type. Needs admin rights: Windows asks (UAC). Returns null or why it didn't work.
    /// </summary>
    public static string? AllowInFirewall(GameInstall game)
    {
        string exe = game.ExePath;
        string cmd = $"netsh advfirewall firewall delete rule name=all dir=in program=\"{exe}\" & " +
                     $"netsh advfirewall firewall add rule name=\"{MappingName}\" dir=in action=allow program=\"{exe}\" enable=yes profile=any";
        try
        {
            using var p = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe", $"/s /c \"{cmd}\"")
            {
                Verb = "runas", UseShellExecute = true, WindowStyle = System.Diagnostics.ProcessWindowStyle.Hidden,
            })!;
            p.WaitForExit(30000);
        }
        catch (System.ComponentModel.Win32Exception ex) { return ex.NativeErrorCode == 1223 ? "cancelled (Windows asked for admin rights)" : ex.Message; }
        return CheckFirewall(game) == FirewallState.Allowed ? null : "the rule is still not there";
    }

    public static string Describe(FirewallState s) => s switch
    {
        FirewallState.Allowed => "Windows Firewall: the game may accept connections.",
        FirewallState.Blocked => "Windows Firewall BLOCKS the game (someone clicked Cancel when Windows asked): click Allow in firewall.",
        FirewallState.NoRule => "Windows Firewall: no rule for the game yet — Windows asks when you host: tick both private and public networks and click Allow (or click Allow in firewall now).",
        FirewallState.Off => "Windows Firewall is off.",
        _ => "Windows Firewall: couldn't check (another firewall / antivirus may block too: allow SteamWorld Heist 2 there).",
    };
}
