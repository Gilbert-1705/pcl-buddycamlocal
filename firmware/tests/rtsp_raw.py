"""Raw requests against the RTSP server, for rtsp.sh: limits, order, abuse."""
import hashlib
import re
import socket
import sys
import time

PORT = int(sys.argv[1])
URL = f"rtsp://127.0.0.1:{PORT}/video"
fails = 0


def check(what, good):
    global fails
    print(("ok   " if good else "FAIL ") + what)
    fails += not good


def md5(s):
    return hashlib.md5(s.encode()).hexdigest()  # nosemgrep: what RTSP Digest uses


class Client:
    def __init__(self):
        self.s = socket.create_connection(("127.0.0.1", PORT), 10)
        self.s.settimeout(10)
        self.n = 0
        self.nonce = ""

    def send(self, method, url=URL, head="", password=None):
        self.n += 1
        auth = ""
        if password:
            answer = md5(md5(f"camera:camera:{password}") + f":{self.nonce}:" + md5(f"{method}:{url}"))
            auth = (f'Authorization: Digest username="camera", realm="camera", nonce="{self.nonce}", '
                    f'uri="{url}", response="{answer}"\r\n')
        self.s.sendall(f"{method} {url} RTSP/1.0\r\nCSeq: {self.n}\r\n{auth}{head}\r\n".encode())

    def answer(self):
        """Status and header text of the next answer; b"" if closed."""
        got = b""
        while b"\r\n\r\n" not in got:
            c = self.s.recv(1)
            if not c:
                return 0, ""
            got += c
        text = got.decode()
        if m := re.search(r"Content-Length: (\d+)", text):
            left = int(m[1])
            while left:
                left -= len(self.s.recv(left))
        if m := re.search(r'nonce="([0-9a-f]+)"', text):
            self.nonce = m[1]
        return int(text.split()[1]), text

    def ask(self, *a, **k):
        self.send(*a, **k)
        return self.answer()[0]

    def login(self):
        self.ask("DESCRIBE")
        return self.ask("DESCRIBE", password="test-password-123")

    def play(self):
        return (self.login() == 200 and self.ask("SETUP", URL + "/trackID=0", TCP) == 200 and self.ask("PLAY") == 200)

    def closed(self, within=3.0):
        self.s.settimeout(within)
        try:
            while self.s.recv(65536):
                pass
            return True
        except (ConnectionError, BrokenPipeError):
            return True
        except TimeoutError:
            return False

    def close(self):
        self.s.close()


TCP = "Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n"

c = Client()
check("OPTIONS without a password", c.ask("OPTIONS") == 200)
for m in ("DESCRIBE", "SETUP", "PLAY", "TEARDOWN", "GET_PARAMETER", "SET_PARAMETER", "PAUSE"):
    check(f"{m} without a password", c.ask(m, head=TCP) == 401)
other = Client()
other.ask("DESCRIBE")
check("a new nonce for every connection", other.nonce and other.nonce != c.nonce)
other.nonce = c.nonce
check("an answer for another connection's nonce", other.ask("DESCRIBE", password="test-password-123") == 401)
other.close()
check("right password", c.ask("DESCRIBE", password="test-password-123") == 200)
check("PLAY before SETUP", c.ask("PLAY") == 455)
check("UDP is refused", c.ask("SETUP", head="Transport: RTP/AVP;unicast;client_port=5000-5001\r\n") == 461)
check("multicast is refused", c.ask("SETUP", head="Transport: RTP/AVP;multicast;destination=192.0.2.1\r\n") == 461)
check("SETUP over TCP", c.ask("SETUP", URL + "/trackID=0", TCP) == 200)
check("unknown method", c.ask("RECORD") == 405)
check("TEARDOWN closes", c.ask("TEARDOWN") == 200 and c.closed())

c = Client()
c.ask("DESCRIBE")
t = time.time()
r = [c.ask("DESCRIBE", password="wrong-password-1") for _ in range(3)]
check("three wrong passwords, slowly, then closed", r == [401] * 3 and time.time() - t > 0.8 and c.closed())

for what, raw in (
    ("not RTSP", b"GET / HTTP/1.1\r\n\r\n"),
    ("3 KB without an end", b"A" * 3000),
    ("video data before SETUP", b"$\x00\x00\x04abcd"),
    ("binary", bytes(range(1, 256)) + b"\r\n\r\n"),
    ("long header", b"OPTIONS * RTSP/1.0\r\nCSeq: 1\r\nX: " + b"y" * 900 + b"\r\n\r\n"),
):
    c = Client()
    c.s.sendall(raw)
    check(f"{what}: closed", c.closed())

c = Client()
c.s.sendall(b"OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n" * 3)
check("three requests in one piece", [c.answer()[0] for _ in range(3)] == [200] * 3)
c.s.sendall(b"OPTI")
time.sleep(0.3)
c.s.sendall(b"ONS * RTSP/1.0\r\nCSeq: 9\r\nContent-Length: 5\r\n\r\nhelloOPTIONS * RTSP/1.0\r\nCSeq: 10\r\n\r\n")
a, b = c.answer(), c.answer()
check("a request in pieces, one with a body", "CSeq: 9\r" in a[1] and "CSeq: 10\r" in b[1])
c.close()

c = Client()
c.play()
c.send("TEARDOWN")
check("TEARDOWN during playback", c.closed())

one, two = Client(), Client()
check("two viewers", one.play() and two.play())
three = Client()
check("the third is refused", three.login() == 453)
three.close()
# requests and receiver reports while video runs
one.s.sendall(b"$\x01\x00\x08\x80\xc9\x00\x01abcd")
one.send("GET_PARAMETER")
got = b""
end = time.time() + 5
while b"RTSP/1.0 200" not in got and time.time() < end:
    got = got[-20:] + one.s.recv(65536)
check("keep-alive during playback", b"RTSP/1.0 200" in got)

# one reads nothing for a while; two must go on
two.s.settimeout(2)
rate, end = 0, time.time() + 8
while time.time() < end:
    rate += len(two.s.recv(65536))
check(f"a stalled viewer does not slow the other ({rate * 8 // 8000} kbit/s)", rate * 8 / 8 > 1_000_000)
one.close()
two.close()
time.sleep(1)

# strangers hold all connections: they are thrown out after 15 s
idle = [Client() for _ in range(6)]
extra = Client()
check("the seventh connection is closed", extra.closed())
time.sleep(16)
late = Client()
check("places are free again after the time limit", late.login() == 200)
late.close()
for i in idle:
    i.close()

sys.exit(1 if fails else 0)
