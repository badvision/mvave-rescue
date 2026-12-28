import hashlib, socket, time
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(('', 41234))
t0 = time.time()
out = None
while time.time() - t0 < 3600:
    d, a = s.recvfrom(65535)
    if d.startswith(b"DUMPBEGIN "):
        n = int(d.split()[1])
        out = open("smk37_dump.bin", "wb")
        got = 0
        print(f"{time.time()-t0:7.1f} DUMPBEGIN {n}", flush=True)
        continue
    if d == b"DUMPEND":
        if out: out.close(); out = None
        h = hashlib.sha256(open("smk37_dump.bin","rb").read()).hexdigest()
        print(f"{time.time()-t0:7.1f} DUMPEND sha256 {h}", flush=True)
        continue
    if out is not None:
        out.write(d)
        continue
    print(f"{time.time()-t0:7.1f} {a[0]} {d.decode(errors='replace')}", flush=True)
