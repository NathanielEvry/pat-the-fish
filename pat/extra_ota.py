# OTA helpers for `pio run -e ota -t upload`:
#  - feed OTA_PASS from include/secrets.h to espota (password lives in one place)
#  - resolve pat.local to an IP ourselves, with retries, because mDNS lookups on this
#    laptop fail intermittently. Override with: PAT_IP=192.168.1.x pio run -e ota -t upload
import os, re, socket, subprocess, time
Import("env")

p = os.path.join(env["PROJECT_DIR"], "include", "secrets.h")
m = re.search(r'#define\s+OTA_PASS\s+"([^"]*)"', open(p).read()) if os.path.exists(p) else None
if m:
    env.Append(UPLOADERFLAGS=["--auth=" + m.group(1)])

def resolve(host):
    if os.environ.get("PAT_IP"):
        return os.environ["PAT_IP"]
    for _ in range(6):
        try:
            return socket.gethostbyname(host)
        except OSError:
            pass
        try:
            out = subprocess.run(["avahi-resolve", "-4", "-n", host], capture_output=True, text=True, timeout=3).stdout.split()
            if len(out) == 2:
                return out[1]
        except (OSError, subprocess.TimeoutExpired):
            pass
        time.sleep(0.5)
    return host  # let espota try (and report) itself

def set_ip(source, target, env):
    host = env.subst("$UPLOAD_PORT")
    ip = resolve(host)
    print(f"ota: {host} -> {ip}")
    env.Replace(UPLOAD_PORT=ip)

env.AddPreAction("upload", set_ip)
