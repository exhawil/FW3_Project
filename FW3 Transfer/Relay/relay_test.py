"""Wire-level smoke test for the standalone FW3 relay."""
import hashlib
import hmac
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

DEVICES = [bytes(character * 64, "ascii") for character in "abc"]
KEYS = {device: os.urandom(32) for device in DEVICES}
ANY = b"0" * 64


def exact(sock, count):
    result = bytearray()
    while len(result) < count:
        chunk = sock.recv(count - len(result))
        if not chunk:
            raise EOFError("relay closed the stream")
        result.extend(chunk)
    return bytes(result)


def digest(key, data):
    return hmac.new(key, data, hashlib.sha256).digest()


def request(port, role, service, device, peer, direct_port=None, simultaneous=False, key=None, host="127.0.0.1"):
    sock = socket.create_connection((host, port), timeout=5)
    challenge = exact(sock, 32)
    marker = b"FW3TCP02" if simultaneous else b"FW3TCP01"
    nonce = os.urandom(32) if direct_port is None else marker + direct_port.to_bytes(2, "big") + os.urandom(22)
    body = b"FW3RLY01" + role + service + device + peer + nonce
    if key is None:
        key = KEYS[device]
    signed = body + digest(key, b"C" + challenge + body)
    sock.sendall(signed)
    return sock, challenge, body, key, signed


def response(connection, expected, peer=ANY):
    sock, challenge, body, key, _ = connection
    payload = exact(sock, 65)
    tag = exact(sock, 32)
    assert hmac.compare_digest(tag, digest(key, b"S" + challenge + body + payload))
    assert payload == expected + peer, payload


def rejected(port, signed):
    with socket.create_connection(("127.0.0.1", port), timeout=5) as sock:
        exact(sock, 32)
        sock.sendall(signed)
        try:
            assert sock.recv(1) == b""
        except ConnectionResetError:
            pass


def subscribe(port, device, contacts, replay=None):
    connection = request(port, b"W", b"P", device, ANY)
    sock, challenge, body, key, _ = connection
    response(connection, b"W")
    payload = len(contacts).to_bytes(2, "big") + b"".join(contacts)
    mac = digest(key, b"L" + challenge + body + payload)
    sock.sendall(replay if replay is not None else payload + mac)
    return connection, payload + mac


def presence_notice(connection, sequence, state, device):
    sock, challenge, body, key, _ = connection
    payload = exact(sock, 73)
    mac = exact(sock, 32)
    assert hmac.compare_digest(mac, digest(key, b"N" + challenge + body + payload))
    assert payload == sequence.to_bytes(8, "big") + state + device, payload


def newest_waiter(port):
    receiver, caller, _ = DEVICES
    previous = request(port, b"W", b"R", receiver, caller)
    with previous[0]:
        response(previous, b"W")
        latest = request(port, b"W", b"R", receiver, caller)
        with latest[0]:
            response(latest, b"W")
            connection = request(port, b"D", b"R", caller, receiver)
            with connection[0]:
                response(connection, b"P", receiver)
                response(latest, b"P", caller)
                connection[0].sendall(b"fresh route")
                assert exact(latest[0], 11) == b"fresh route"
        connection = request(port, b"D", b"R", caller, receiver)
        with connection[0]:
            response(connection, b"P", receiver)
            response(previous, b"P", caller)
    print("The latest matching registration was selected while the earlier socket still appeared live.")


def presence(port, members):
    first, second, other = DEVICES
    caller, _ = subscribe(port, first, [second, other])
    with caller[0]:
        presence_notice(caller, 1, b"-", second)
        presence_notice(caller, 2, b"-", other)
        stranger, _ = subscribe(port, other, [second])
        with stranger[0]:
            presence_notice(stranger, 1, b"-", second)
            peer, signed = subscribe(port, second, [first])
            with peer[0]:
                presence_notice(peer, 1, b"+", first)
                presence_notice(caller, 3, b"+", second)
                replay, _ = subscribe(port, second, [first], replay=signed)
                with replay[0]:
                    assert replay[0].recv(1) == b""
                duplicate, _ = subscribe(port, second, [first])
                with duplicate[0]:
                    presence_notice(duplicate, 1, b"+", first)
                    assert peer[0].recv(1) == b""
                    caller[0].settimeout(0.4)
                    try:
                        caller[0].recv(1)
                        raise AssertionError("unexpected notice or closure after reconnect")
                    except TimeoutError:
                        pass
                    finally:
                        caller[0].settimeout(5)
            presence_notice(caller, 4, b"-", second)
            peer, _ = subscribe(port, second, [first])
            with peer[0]:
                presence_notice(peer, 1, b"+", first)
                presence_notice(caller, 5, b"+", second)
                rotated = {**KEYS, second: os.urandom(32)}
                replace_members(members, member_bytes(rotated))
                presence_notice(caller, 6, b"-", second)
                assert peer[0].recv(1) == b""
                replace_members(members, member_bytes(KEYS))
                time.sleep(1.2)
    print("Signed presence, mutual contacts, replay rejection, reconnect, logout and key revocation passed.")


def run(port):
    receiver, caller, other = DEVICES
    waiter = request(port, b"W", b"F", receiver, caller)
    with waiter[0]:
        response(waiter, b"W")
        for device, service in ((other, b"F"), (caller, b"R")):
            failed = request(port, b"D", service, device, receiver)
            with failed[0]:
                response(failed, b"U")

        valid = request(port, b"D", b"F", caller, receiver)
        with valid[0]:
            response(valid, b"P", receiver)
            response(waiter, b"P", caller)
            outgoing, returning = os.urandom(768 * 1024), os.urandom(384 * 1024)
            with ThreadPoolExecutor(max_workers=1) as tasks:
                sent = tasks.submit(valid[0].sendall, outgoing)
                assert exact(waiter[0], len(outgoing)) == outgoing
                sent.result(timeout=5)
                valid[0].shutdown(socket.SHUT_WR)
                assert waiter[0].recv(1) == b""
                sent = tasks.submit(waiter[0].sendall, returning)
                assert exact(valid[0], len(returning)) == returning
                sent.result(timeout=5)
                waiter[0].shutdown(socket.SHUT_WR)
                assert valid[0].recv(1) == b""

    rejected(port, valid[4])
    wrong = valid[4][:-1] + bytes([valid[4][-1] ^ 1])
    rejected(port, wrong)
    print("Signed pairing, replay rejection, service isolation and bidirectional half-close passed.")


def direct(port, both_ready):
    receiver, caller, _ = DEVICES
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        candidate = listener.getsockname()[1]
        waiting = request(port, b"W", b"R", receiver, caller, candidate)
        with waiting[0]:
            response(waiting, b"W")
            dialing = request(port, b"D", b"R", caller, receiver, 0)
            with dialing[0]:
                selected = []
                for connection, peer, vote in ((waiting, caller, b"Y"), (dialing, receiver, b"Y" if both_ready else b"N")):
                    response(connection, b"T", peer)
                    sock, challenge, body, secret, _ = connection
                    offer, proof = exact(sock, 50), exact(sock, 32)
                    assert hmac.compare_digest(proof, digest(secret, b"O" + challenge + body + offer))
                    assert offer[:16] == bytes(10) + bytes.fromhex("ffff7f000001")
                    assert int.from_bytes(offer[16:18], "big") == candidate
                    selected.append(offer[18:])
                    ready = vote + offer[18:]
                    sock.sendall(ready + digest(secret, b"V" + challenge + body + ready))
                assert selected[0] == selected[1] and selected[0] != bytes(32)
                result = b"D" if both_ready else b"P"
                response(waiting, result, caller)
                response(dialing, result, receiver)
                if both_ready:
                    assert waiting[0].recv(1) == b""
                    assert dialing[0].recv(1) == b""
                else:
                    dialing[0].sendall(b"kept on the relay")
                    assert exact(waiting[0], 17) == b"kept on the relay"


def simultaneous(port):
    receiver, caller, _ = DEVICES
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        waiting = request(port, b"W", b"R", receiver, caller, listener.getsockname()[1], True)
        with waiting[0]:
            response(waiting, b"W")
            dialing = request(port, b"D", b"R", caller, receiver, 0, True)
            with dialing[0]:
                connections = ((waiting, caller), (dialing, receiver))
                cookies = []
                for second in (False, True):
                    round_cookies = []
                    for index, (connection, peer) in enumerate(connections):
                        response(connection, b"T", peer)
                        sock, chal, body, key, _ = connection
                        offer, tag = exact(sock, 50), exact(sock, 32)
                        assert hmac.compare_digest(tag, digest(key, b"O" + chal + body + offer))
                        expected = connections[1 - index][0][0].getsockname()[1] if second else listener.getsockname()[1]
                        assert int.from_bytes(offer[16:18], "big") == expected
                        cookie = offer[18:]
                        round_cookies.append(cookie)
                        vote = (b"Y" if second else b"N") + cookie
                        sock.sendall(vote + digest(key, b"V" + chal + body + vote))
                    assert round_cookies[0] == round_cookies[1] and round_cookies[0] not in cookies
                    cookies.append(round_cookies[0])
                response(waiting, b"D", caller)
                response(dialing, b"D", receiver)


def member_bytes(keys):
    return b"".join(device + b" " + key.hex().encode() + b"\n" for device, key in keys.items())


def replace_members(path, content):
    temporary = path.with_suffix(".next")
    temporary.write_bytes(content)
    for _ in range(20):
        try:
            temporary.replace(path)
            return
        except PermissionError:
            # Windows can hold the current file open during a snapshot read.
            time.sleep(.05)
    raise RuntimeError("could not replace the relay member file")


def reload_members(port, members, server, tasks):
    receiver, caller, removed = DEVICES
    fallback = request(port, b"W", b"F", receiver, caller)
    stale = request(port, b"W", b"R", receiver, caller)
    gone = request(port, b"W", b"R", removed, caller)
    with fallback[0], stale[0], gone[0]:
        response(fallback, b"W")
        response(stale, b"W")
        response(gone, b"W")
        active = request(port, b"D", b"F", caller, receiver)
        with active[0]:
            response(active, b"P", receiver)
            response(fallback, b"P", caller)
            replace_members(members, b"malformed file\n")
            rejection = tasks.submit(server.stderr.readline)
            assert rejection.result(timeout=5).startswith(b"Member file not applied:")
            unaffected = request(port, b"W", b"F", caller, receiver)
            with unaffected[0], socket.create_connection(("127.0.0.1", port), timeout=5) as in_flight:
                response(unaffected, b"W")
                challenge = exact(in_flight, 32)
                body = b"FW3RLY01" + b"WF" + receiver + caller + os.urandom(32)
                new_key = os.urandom(32)
                replace_members(members, member_bytes({receiver: new_key, caller: KEYS[caller]}))
                response(stale, b"E")
                response(gone, b"E")
                in_flight.sendall(body + digest(KEYS[receiver], b"C" + challenge + body))
                assert in_flight.recv(1) == b""
                for old in (receiver, removed):
                    connection = request(port, b"D", b"R", old, caller)
                    with connection[0]:
                        assert connection[0].recv(1) == b""
                active[0].sendall(b"still active")
                assert exact(fallback[0], 12) == b"still active"
                updated = request(port, b"D", b"F", receiver, caller, key=new_key)
                with updated[0]:
                    response(updated, b"P", caller)
                    response(unaffected, b"P", receiver)
                    updated[0].sendall(b"new key")
                    assert exact(unaffected[0], 7) == b"new key"
    print("Member updates preserved active and unchanged waiters, expired changed keys, and rejected malformed files.")


def dual_stack(exe, members, tasks):
    if not socket.has_ipv6:
        print("IPv6 loopback is unavailable.")
        return
    with socket.socket(socket.AF_INET6) as reservation:
        try:
            reservation.bind(("::1", 0))
        except OSError:
            print("IPv6 loopback is unavailable.")
            return
        port = reservation.getsockname()[1]

    receiver, caller, _ = DEVICES
    server = subprocess.Popen([exe, "serve", "::", str(port), members],
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        assert tasks.submit(server.stdout.readline).result(timeout=5).startswith(b"listening\t")
        waiting = request(port, b"W", b"F", receiver, caller, host="::1")
        with waiting[0]:
            response(waiting, b"W")
            dialing = request(port, b"D", b"F", caller, receiver)
            with dialing[0]:
                response(dialing, b"P", receiver)
                response(waiting, b"P", caller)
                dialing[0].sendall(b"ipv4")
                waiting[0].sendall(b"ipv6")
                assert exact(waiting[0], 4) == b"ipv4"
                assert exact(dialing[0], 4) == b"ipv6"
    finally:
        server.terminate()
        server.wait(timeout=5)
    print("The same dual-stack listener paired IPv4 and IPv6 peers and forwarded both ways.")


def main():
    exe = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="fw3-relay-test-") as directory:
        members = Path(directory) / "members.txt"
        members.write_bytes(member_bytes(KEYS))
        good = subprocess.run([exe, "check-members", members], capture_output=True, timeout=5)
        assert good.returncode == 0 and good.stdout.splitlines() == [b"members\t3"]
        invalid = Path(directory) / "invalid.txt"
        invalid.write_bytes(member_bytes(KEYS) + DEVICES[0] + b" " + os.urandom(32).hex().encode() + b"\n")
        assert subprocess.run([exe, "check-members", invalid], capture_output=True, timeout=5).returncode == 1
        with socket.socket() as reservation:
            reservation.bind(("127.0.0.1", 0))
            port = reservation.getsockname()[1]
        server = subprocess.Popen([exe, "serve", "127.0.0.1", str(port), members],
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        with ThreadPoolExecutor(max_workers=1) as tasks:
            try:
                assert tasks.submit(server.stdout.readline).result(timeout=5).startswith(b"listening\t")
                run(port)
                newest_waiter(port)
                direct(port, True)
                direct(port, False)
                simultaneous(port)
                print("Authenticated direct offers, simultaneous-open candidates and fallback forwarding passed.")
                presence(port, members)
                reload_members(port, members, server, tasks)
            finally:
                server.terminate()
                server.wait(timeout=5)
            members.write_bytes(member_bytes(KEYS))
            dual_stack(exe, members, tasks)


if __name__ == "__main__":
    main()
