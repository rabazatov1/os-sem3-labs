import statistics
import tempfile
import time
from integration import Process, SERVER, CLIENT


def measure(directory, count):
    clients = []
    try:
        for i in range(count):
            name = "p%d_%d" % (count, i)
            c = Process(CLIENT, name, directory)
            clients.append((name, c))
            c.expect("HELLO " + name + "\n")
        print("clients:", " ".join(str(c.p.pid) for _, c in clients))

        def rounds(n):
            start = time.perf_counter_ns()
            for _ in range(n):
                for _, client in clients:
                    client.send("stats")
                for name, client in clients:
                    client.expect("STATS " + name + " wins=0 losses=0\n")
            return (time.perf_counter_ns() - start) / 1e6

        rounds(20)
        times = [rounds(500) for _ in range(5)]
        median = statistics.median(times)
        print("%d clients, ms: %s median=%.3f rate=%.0f/s" %
              (count, " ".join("%.3f" % t for t in times), median, 500000 * count / median))
        for _, c in clients:
            c.send("quit")
            if c.p.wait(timeout=5) != 0:
                raise RuntimeError("client failed")
    finally:
        for _, c in clients:
            c.close()


def main():
    with tempfile.TemporaryDirectory() as directory:
        server = Process(SERVER, directory)
        try:
            server.expect(" ready\n")
            print("server pid:", server.p.pid)
            for count in (1, 4, 8):
                measure(directory, count)
        finally:
            server.close()


if __name__ == "__main__":
    main()
