import concurrent.futures
import os
from pathlib import Path
import select
import subprocess as sp
import sys
import tempfile
import time
import unittest

SERVER, CLIENT = map(os.path.abspath, sys.argv[1:3])
FLEET = ("A1 D1", "A3 C3", "E3 G3", "A5 B5", "D5 E5", "G5 H5",
         "A7", "C7", "E7", "G7")
DECKS = ("A1 B1 C1 D1 A3 B3 C3 E3 F3 G3 A5 B5 D5 E5 G5 H5 A7 C7 E7 G7").split()


class Process:
    def __init__(self, *cmd):
        self.p = sp.Popen(cmd, stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.STDOUT)
        self.data = b""

    def expect(self, message):
        marker = message.encode()
        end = time.monotonic() + 5
        while marker not in self.data:
            timeout = end - time.monotonic()
            if timeout <= 0 or not select.select([self.p.stdout], [], [], timeout)[0]:
                raise AssertionError(("timeout", message, self.data[-500:]))
            chunk = os.read(self.p.stdout.fileno(), 8192)
            if not chunk:
                raise AssertionError(("unexpected EOF", message, self.data[-1500:]))
            self.data += chunk
        before, _, self.data = self.data.partition(marker)
        return before.decode(errors="replace")

    def send(self, line, expected=None):
        self.p.stdin.write((line + "\n").encode())
        self.p.stdin.flush()
        if expected is not None:
            return self.expect(expected)

    def close(self):
        if self.p.poll() is None:
            self.p.terminate()
        try:
            self.p.wait(timeout=2)
        except sp.TimeoutExpired:
            self.p.kill()
            self.p.wait(timeout=2)
        self.p.stdin.close()
        self.p.stdout.close()


class GameTest(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.directory = root.name
        self.start()

    def start(self):
        self.server = Process(SERVER, self.directory)
        self.addCleanup(self.server.close)
        self.server.expect(" ready\n")
        self.assertTrue((Path(self.directory) / "login.fifo").is_fifo())

    def client(self, name):
        c = Process(CLIENT, name, self.directory)
        self.addCleanup(c.close)
        c.expect("HELLO " + name + "\n")
        return c

    def begin(self, a, b, room):
        a.send("create " + room, "CREATED")
        b.send("join " + room, "JOINED")
        a.send("auto", "FLEET")
        a.send("ready", "WAIT")
        b.send("auto", "FLEET")
        b.send("ready", "START")
        a.expect("START")

    def test_accounts_and_rooms(self):
        a, b = self.client("Аня"), self.client("boris")
        for bad in ["Аня", "../bad", "x" * 33, "a b"]:
            p = sp.run([CLIENT, bad, self.directory], capture_output=True, timeout=5)
            self.assertNotEqual(p.returncode, 0)
            self.assertIn(b"ERR", p.stderr)
        b.send("join sea", "ERR")
        a.send("create sea", "CREATED")
        b.send("list", "GAMES sea")
        b.send("create sea", "ERR")
        b.send("join sea", "JOINED")
        c = self.client("third")
        c.send("join sea", "ERR")
        a.send("create other", "ERR")
        a.send("ready", "ERR")
        b.send("shoot A1", "ERR")
        a.send("place A1 D1", "FLEET")
        a.send("place E2", "ERR")
        a.send("reset", "FLEET")
        a.send("leave", "CLOSED sea")
        b.expect("CLOSED sea")
        b.send("stats", "STATS boris wins=0 losses=0")
        a.send("quit")
        self.assertEqual(a.p.wait(timeout=3), 0)

    def test_complete_match_and_restart(self):
        a, b = self.client("alice"), self.client("bob")
        a.send("create sea", "CREATED")
        b.send("join sea", "JOINED")
        for c in (a, b):
            for ends in FLEET:
                c.send("place " + ends, "FLEET")
        a.send("ready", "WAIT")
        a.send("reset", "ERR")
        b.send("ready", "START")
        a.expect("START")
        board = a.expect("TURN alice")
        rows = [r.split() for r in board.splitlines() if r.strip() and r.strip()[0].isdigit()]
        self.assertEqual(len(rows), 10)
        self.assertTrue(all(r[-1] == ".........." for r in rows))
        b.send("shoot A1", "ERR")
        a.send("shoot J11", "ERR")
        a.send("shoot J10", "SHOT alice J10 miss")
        a.send("shoot A1", "ERR")
        b.send("shoot J9", "SHOT bob J9 miss")
        a.send("shoot J10", "ERR")
        for i, pos in enumerate(DECKS):
            expected = "sunk" if i in (3, 6, 9, 11, 13, 15, 16, 17, 18, 19) else "hit"
            a.send("shoot " + pos, "SHOT alice " + pos + " " + expected)
            if i == 0:
                a.send("shoot A1", "ERR")
        a.expect("WIN fleet")
        b.expect("LOSS fleet")
        self.server.expect("RESULT room=sea winner=alice loser=bob reason=fleet")
        a.send("stats", "STATS alice wins=1 losses=0")
        b.send("stats", "STATS bob wins=0 losses=1")
        self.server.p.terminate()
        self.assertEqual(self.server.p.wait(timeout=3), 0)
        self.assertFalse((Path(self.directory) / "login.fifo").exists())
        self.start()
        self.client("alice").send("stats", "STATS alice wins=1 losses=0")
        self.client("bob").send("stats", "STATS bob wins=0 losses=1")

    def test_multiple_games_and_disconnect(self):
        a, b, c, d = [self.client(x) for x in "abcd"]
        self.begin(a, b, "one")
        self.begin(c, d, "two")
        a.p.kill()
        a.p.wait(timeout=3)
        b.expect("WIN forfeit")
        b.send("stats", "STATS b wins=1 losses=0")
        self.client("a").send("stats", "STATS a wins=0 losses=1")
        c.send("board", "TURN c")
        d.send("leave", "LOSS forfeit")
        c.expect("WIN forfeit")
        c.send("stats", "STATS c wins=1 losses=0")
        b.send("create one", "CREATED")

    def test_server_lock_and_recovery(self):
        second = sp.run([SERVER, self.directory], capture_output=True, timeout=3)
        self.assertNotEqual(second.returncode, 0)
        c = self.client("roman")
        self.server.p.kill()
        self.server.p.wait(timeout=3)
        self.assertNotEqual(c.p.wait(timeout=3), 0)
        self.start()
        self.client("roman").send("stats", "wins=0 losses=0")

    def test_parallel_logins(self):
        def run_one(i):
            name = "player" + str(i)
            result = sp.run([CLIENT, name, self.directory], input="stats\nquit\n",
                            capture_output=True, text=True, timeout=8)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("STATS " + name + " wins=0 losses=0", result.stdout)

        with concurrent.futures.ThreadPoolExecutor(max_workers=12) as pool:
            list(pool.map(run_one, range(24)))

    def test_interactive_login(self):
        root = Path(self.directory)
        p = sp.run([CLIENT], cwd=root, input="Roman\nhelp\nstats\nquit\n",
                   text=True, capture_output=True, timeout=5)
        self.assertNotEqual(p.returncode, 0)
        with tempfile.TemporaryDirectory() as work:
            sub = Process(SERVER, str(Path(work) / "sea-data"))
            self.addCleanup(sub.close)
            sub.expect(" ready\n")
            p = sp.run([CLIENT], cwd=work, input="Roman\nhelp\nstats\nquit\n",
                       text=True, capture_output=True, timeout=5)
            self.assertEqual(p.returncode, 0, p.stderr)
            self.assertIn("HELLO Roman", p.stdout)
            self.assertIn("STATS Roman wins=0 losses=0", p.stdout)
            self.assertIn("place A1 D1", p.stdout)
            sub.p.terminate()
            self.assertEqual(sub.p.wait(timeout=3), 0)

    def test_invalid_stats(self):
        self.server.p.terminate()
        self.server.p.wait(timeout=3)
        path = Path(self.directory) / "stats.tsv"
        path.write_text("alice\t-1\t7\n")
        p = sp.run([SERVER, self.directory], capture_output=True, timeout=3)
        self.assertNotEqual(p.returncode, 0)
        self.assertEqual(path.read_text(), "alice\t-1\t7\n")


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]], verbosity=2)
