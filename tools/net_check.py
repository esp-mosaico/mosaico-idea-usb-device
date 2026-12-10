#!/usr/bin/env python3
"""NETWORK check from macOS: ESP-Mosaico's NCM interface, its DHCP address, download
throughput through it (and through a reference interface for comparison),
then PORT STOP to leave NETWORK.

  net_check.py where                  interface, MAC, link, service order
  net_check.py dhcp [--timeout S]     seconds until the interface has an IPv4 address
  net_check.py speed [--url U] [--seconds S] [--ref en0]
  net_check.py speed --lan 192.0.2.10   download from a server on this Mac's wired address
  net_check.py stop                   UDP "PORT STOP" to port 19773, out of the ESP-Mosaico interface only
  net_check.py soak [--minutes M]     light traffic: each minute 10 pings to the router and a 2 MB download

Every request is bound to an interface (curl --interface, IP_BOUND_IF), so the
test never depends on, or changes, which interface the Mac routes through.
Bound to an interface, even a request for one of the Mac's own addresses
leaves through it, so --lan measures ESP-Mosaico -> Wi-Fi -> access point -> wired
LAN -> this Mac without an internet uplink in the way.
"""
import argparse
import os
import re
import socket
import subprocess
import sys
import time

PRODUCT = "ESP-Mosaico Network"
PRODUCTS = (PRODUCT, "PORT Network")
STOP_PORT = 19773
IP_BOUND_IF = 25  # <netinet/in.h> on macOS
URL = "https://mirrors.ustc.edu.cn/ubuntu-releases/24.04/ubuntu-24.04.5-live-server-amd64.iso"
LAN_DIR = "/tmp/port-net"
LAN_PORT = 8765


def run(*cmd):
    return subprocess.run(cmd, capture_output=True, text=True).stdout


def port_iface():
    """(BSD name, MAC) of the ESP-Mosaico (or legacy PORT) CDC-NCM device.
    Only its own subtree: USB Ethernet adapters bind the same NCM driver.
    macOS leaves the name unset while the console is locked."""
    for product in PRODUCTS:
        out = run("ioreg", "-p", "IOService", "-r", "-n", product, "-l", "-w0")
        name = re.search(r'"BSD Name" = "(\w+)"', out)
        mac = re.search(r'"IOMACAddress" = <([0-9a-f]{12})>', out)
        if name or mac:
            return (name.group(1) if name else None), (mac.group(1) if mac else None)
    return None, None


def service_order(dev):
    out = run("networksetup", "-listnetworkserviceorder")
    rows = re.findall(r"\((\d+)\) (.+)\n\(Hardware Port: (.*?), Device: (.*?)\)", out)
    for n, svc, port, d in rows:
        mark = "  <- ESP-Mosaico" if d == dev else ""
        print(f"  {n:>2} {svc} [{d or '-'}]{mark}")
    return next((int(n) for n, _, _, d in rows if d == dev), None)


def ipv4(dev):
    return run("ipconfig", "getifaddr", dev).strip()


def cmd_where(_):
    dev, mac = port_iface()
    if not dev:
        print(f"ESP-Mosaico card {mac} has no interface name yet (macOS names new interfaces only while unlocked)"
              if mac else f"no {PRODUCT} card (is the board in NETWORK?)")
        return 1
    status = re.search(r"status: (\w+)", run("ifconfig", dev))
    print(f"{dev} mac {mac} link {status.group(1) if status else '?'} ipv4 {ipv4(dev) or '-'}")
    pos = service_order(dev)
    print(f"service position: {pos if pos else 'no service yet'}")
    return 0


def cmd_dhcp(a):
    """Counts from when the card enumerated; macOS names it a moment later.
    The address can show up before the lease is applied (no route yet), so
    this waits for the router as well."""
    t0 = time.time()
    dev = None
    while time.time() - t0 < a.timeout:
        dev = dev or port_iface()[0]
        ip = ipv4(dev) if dev else None
        router = run("ipconfig", "getoption", dev, "router").strip() if ip else ""
        if router:
            print(f"{dev} got {ip} after {time.time() - t0:.1f} s; router {router}")
            return 0
        time.sleep(0.5)
    print(f"{dev or 'no ESP-Mosaico Network interface; it'} has no IPv4 address after {a.timeout:.0f} s")
    return 1


def curl_speed(dev, url, seconds, nbytes=None):
    rng = ["-r", f"0-{nbytes - 1}"] if nbytes else []
    out = run("curl", "-sL", "-o", "/dev/null", "--interface", dev, "--max-time", str(seconds), *rng,
              "-w", "%{size_download} %{time_total} %{http_code}", url)
    try:
        size, total, code = out.split()
        return int(size), float(total), code
    except ValueError:
        return 0, 0.0, out


def lan_server(ip):
    """A throwaway HTTP server on ip serving a 200 MB random file."""
    os.makedirs(LAN_DIR, exist_ok=True)
    path = os.path.join(LAN_DIR, "big.bin")
    if not os.path.exists(path) or os.path.getsize(path) < 200 << 20:
        with open(path, "wb") as f:
            for _ in range(200):
                f.write(os.urandom(1 << 20))
    srv = subprocess.Popen([sys.executable, "-m", "http.server", str(LAN_PORT), "--bind", ip],
                           cwd=LAN_DIR, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1)
    if srv.poll() is not None:
        raise RuntimeError(f"local HTTP server failed to bind {ip}:{LAN_PORT} (rc={srv.returncode})")
    return srv, f"http://{ip}:{LAN_PORT}/big.bin"


def cmd_speed(a):
    dev, _ = port_iface()
    if not dev or not ipv4(dev):
        print(f"{PRODUCT} interface missing or without an address")
        return 1
    srv, url = lan_server(a.lan) if a.lan else (None, a.url)
    ok = True
    try:
        print(f"source {url}")
        for name in [dev] + ([a.ref] if a.ref else []):
            size, total, code = curl_speed(name, url, a.seconds)
            mbps = size * 8 / total / 1e6 if total else 0
            print(f"{name:6s} {size / 1e6:7.1f} MB in {total:5.1f} s = {mbps:6.1f} Mbit/s (HTTP {code})")
            if name == dev and (size == 0 or not str(code).startswith("2")):
                ok = False
    finally:
        if srv:
            srv.terminate()
            try:
                srv.wait(timeout=5)
            except subprocess.TimeoutExpired:
                srv.kill()
                srv.wait(timeout=5)
    return 0 if ok else 1


def cmd_soak(a):
    dev, _ = port_iface()
    router = run("ipconfig", "getoption", dev, "router").strip() if dev else ""
    if not router:
        print(f"{PRODUCT} interface missing or without a router")
        return 1
    nbytes, bad, t0 = a.mb * 1000000, 0, time.time()
    for m in range(a.minutes):
        ping = run("ping", "-b", dev, "-c", "10", "-i", "1", "-t", "15", router)
        loss = re.search(r"([\d.]+)% packet loss", ping)
        rtt = re.search(r"= [\d.]+/([\d.]+)/", ping)
        size, total, code = curl_speed(dev, a.url, 30, nbytes)
        mbps = size * 8 / total / 1e6 if total else 0
        lost = float(loss.group(1)) if loss else 100.0
        bad += lost > 0 or size < nbytes
        print(f"{m + 1:3d} min  ping loss {lost:.0f}% avg {rtt.group(1) if rtt else '-'} ms  "
              f"{size / 1e6:.1f} MB at {mbps:.1f} Mbit/s (HTTP {code})  {dev} {ipv4(dev) or 'NO ADDRESS'}", flush=True)
        time.sleep(max(0.0, t0 + 60 * (m + 1) - time.time()))
    print(f"{a.minutes} minutes, {bad} with ping loss or a short download")
    return 1 if bad else 0


def cmd_stop(_):
    dev, _ = port_iface()
    if not dev:
        print(f"no {PRODUCT} interface")
        return 1
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.setsockopt(socket.IPPROTO_IP, IP_BOUND_IF, socket.if_nametoindex(dev))
            s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        except OSError as e:
            print(f"{dev} unavailable ({e}); leave NETWORK on the board instead")
            return 1
        t0 = time.time()
        while True:
            try:
                s.sendto(b"PORT STOP", ("255.255.255.255", STOP_PORT))
                break
            except OSError as e:
                if time.time() - t0 > 5:  # the route can lag the address by a few seconds
                    print(f"{dev} cannot send ({e.strerror}); leave NETWORK on the board instead")
                    return 1
                time.sleep(0.5)
        # Repeats only cover a lost datagram; once the board obeys, the card is gone.
        for _ in range(2):
            time.sleep(0.3)
            if not port_iface()[0]:
                break
            try:
                s.sendto(b"PORT STOP", ("255.255.255.255", STOP_PORT))
            except OSError:
                break
    print(f"sent PORT STOP out of {dev}")
    return 0


def main():
    ap = argparse.ArgumentParser(description="Check ESP-Mosaico Network (also accepts legacy PORT Network devices).")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("where")
    d = sub.add_parser("dhcp")
    d.add_argument("--timeout", type=float, default=30)
    s = sub.add_parser("speed")
    s.add_argument("--url", default=URL)
    s.add_argument("--seconds", type=int, default=15)
    s.add_argument("--ref", default="en0", help="interface to compare with ('' for none)")
    s.add_argument("--lan", metavar="IP", help="serve the file from this Mac's address IP instead of --url")
    sub.add_parser("stop")
    k = sub.add_parser("soak")
    k.add_argument("--minutes", type=int, default=30)
    k.add_argument("--mb", type=int, default=2)
    k.add_argument("--url", default=URL)
    a = ap.parse_args()
    return {"where": cmd_where, "dhcp": cmd_dhcp, "speed": cmd_speed, "stop": cmd_stop, "soak": cmd_soak}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
