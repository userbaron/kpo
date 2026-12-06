import argparse
import concurrent.futures
import contextlib
import json
import os
from pathlib import Path
import shutil
import socket
import sqlite3
import subprocess
import tempfile
import time
import urllib.error
import urllib.request
import uuid


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def wait_for(predicate, message, timeout=15):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(0.1)
    raise AssertionError(message)


def read_reply(stream):
    line = stream.readline()
    require(line.endswith(b"\r\n"), "Incomplete Redis response")
    prefix, value = line[:1], line[1:-2]
    if prefix == b"+":
        return value.decode()
    if prefix == b"-":
        raise RuntimeError(value.decode())
    if prefix == b":":
        return int(value)
    if prefix == b"$":
        size = int(value)
        if size == -1:
            return None
        body = stream.read(size + 2)
        require(len(body) == size + 2 and body[-2:] == b"\r\n", "Invalid Redis bulk response")
        return body[:-2].decode()
    if prefix == b"*":
        size = int(value)
        return None if size == -1 else [read_reply(stream) for _ in range(size)]
    raise AssertionError("Unknown Redis response type")


class System:
    def __init__(self, directory, build_dir, redis_server):
        self.directory = directory
        self.build_dir = build_dir
        self.redis_server = redis_server
        self.processes = {}
        self.logs = []
        self.ports = {}
        with contextlib.ExitStack() as stack:
            for name in ("redis", "orders", "payments"):
                reservation = stack.enter_context(socket.socket())
                reservation.bind(("127.0.0.1", 0))
                self.ports[name] = reservation.getsockname()[1]
        (directory / "redis").mkdir()

    def start(self, name):
        require(name not in self.processes, name + " is already running")
        env = os.environ.copy()
        if name == "redis":
            command = [self.redis_server, "--bind", "127.0.0.1", "--port", str(self.ports[name]),
                       "--dir", str(self.directory / "redis"), "--appendonly", "yes",
                       "--appendfsync", "always", "--save", "", "--loglevel", "warning"]
        else:
            command = [str(self.build_dir / name)]
            env.update(DB_PATH=str(self.directory / (name + ".db")),
                       REDIS_HOST="127.0.0.1", REDIS_PORT=str(self.ports["redis"]),
                       PORT=str(self.ports[name]))
        log_path = self.directory / (name + "-" + str(len(self.logs)) + ".log")
        with log_path.open("wb") as log:
            self.processes[name] = subprocess.Popen(command, env=env, stdout=log, stderr=log)
        self.logs.append(log_path)
        if name == "redis":
            wait_for(lambda: self.redis_ready(), "Redis did not start")
        else:
            wait_for(lambda: self.http_ready(name), name + " did not start")

    def stop(self, name, crash=False):
        process = self.processes.pop(name, None)
        if process is None:
            return
        if process.poll() is None:
            process.kill() if crash else process.terminate()
        try:
            process.wait(timeout=6)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=3)

    def close(self):
        for name in ("orders", "payments", "redis"):
            self.stop(name)

    def check_process(self, name):
        process = self.processes[name]
        require(process.poll() is None, name + " exited during the test")

    def redis(self, *arguments):
        encoded = [str(value).encode() for value in arguments]
        payload = b"*" + str(len(encoded)).encode() + b"\r\n"
        for value in encoded:
            payload += b"$" + str(len(value)).encode() + b"\r\n" + value + b"\r\n"
        with socket.create_connection(("127.0.0.1", self.ports["redis"]), timeout=3) as connection:
            connection.sendall(payload)
            with connection.makefile("rb") as stream:
                return read_reply(stream)

    def redis_ready(self):
        self.check_process("redis")
        try:
            return self.redis("PING") == "PONG"
        except OSError:
            return False

    def http(self, service, method, path, user=None, body=None, raw=None, expected=200):
        headers = {"Content-Type": "application/json"}
        if user is not None:
            headers["X-User-Id"] = user
        payload = raw if raw is not None else (None if body is None else json.dumps(body).encode())
        request = urllib.request.Request("http://127.0.0.1:" + str(self.ports[service]) + path,
                                         data=payload, headers=headers, method=method)
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        try:
            response = opener.open(request, timeout=3)
        except urllib.error.HTTPError as error:
            response = error
        with response:
            status = response.status
            data = json.loads(response.read())
            require(response.headers.get_content_type() == "application/json", "Response is not JSON")
        require(status == expected, method + " " + path + ": expected " + str(expected)
                + ", got " + str(status) + " " + json.dumps(data))
        return data

    def http_ready(self, name):
        self.check_process(name)
        try:
            return self.http(name, "GET", "/health").get("status") == "ok"
        except (OSError, urllib.error.URLError):
            return False

    def rows(self, service, query, parameters=()):
        with contextlib.closing(sqlite3.connect(self.directory / (service + ".db"), timeout=3)) as db:
            return db.execute(query, parameters).fetchall()

    def balance(self, user):
        return self.http("payments", "GET", "/accounts/balance", user)["balance"]

    def order(self, user, amount, description="Integration order"):
        return self.http("orders", "POST", "/orders", user,
                         {"amount": amount, "description": description}, expected=202)

    def order_finished(self, user, order_id, status):
        def finished():
            order = self.http("orders", "GET", "/orders/" + order_id, user)
            require(order["status"] in ("NEW", status), "Unexpected order status: " + order["status"])
            return order["status"] == status
        wait_for(finished, "Order did not become " + status)

    def inbox_contains(self, event_id):
        return bool(self.rows("payments", "SELECT 1 FROM inbox WHERE event_id=?", (event_id,)))

    def payment_request(self, order_id):
        for row in self.rows("orders", "SELECT payload FROM outbox"):
            event = json.loads(row[0])
            if event["order_id"] == order_id:
                return event
        raise AssertionError("Payment request was not stored in the outbox")

    def publish(self, event):
        return self.redis("XADD", "payments", "*", "body", json.dumps(event))

    def show_logs(self):
        for path in self.logs:
            print("\n" + path.name + ":\n" + path.read_text(errors="replace")[-4000:])


def run_tests(system):
    system.start("redis")
    system.start("orders")
    system.start("payments")
    system.http("payments", "POST", "/accounts", "alice", {}, expected=201)
    require(system.balance("alice") == 0, "New account is not empty")
    system.http("payments", "POST", "/accounts/top-up", "alice", {"amount": 10000})
    order = system.order("alice", 3000)
    require(order["status"] == "NEW", "Order was not accepted asynchronously")
    system.order_finished("alice", order["id"], "FINISHED")
    require(system.balance("alice") == 7000, "Successful order debited the wrong amount")
    orders = system.http("orders", "GET", "/orders", "alice")
    require(len(orders) == 1 and orders[0]["id"] == order["id"], "Order listing is incorrect")
    print("[OK] HTTP account, top-up and asynchronous payment")

    missing = system.order("without-account", 500)
    system.order_finished("without-account", missing["id"], "CANCELLED")
    insufficient = system.order("alice", 100000)
    system.order_finished("alice", insufficient["id"], "CANCELLED")
    require(system.balance("alice") == 7000, "Rejected payments changed the balance")
    print("[OK] Missing account and insufficient funds")

    event = system.payment_request(order["id"])
    system.publish(event)
    duplicate = dict(event, event_id="duplicate:" + uuid.uuid4().hex)
    system.publish(duplicate)
    wait_for(lambda: system.inbox_contains(duplicate["event_id"]), "Duplicate was not processed")
    require(system.balance("alice") == 7000, "Duplicate payment debited the account again")
    print("[OK] Redelivery and a new event ID cannot charge one order twice")

    system.http("payments", "POST", "/accounts", "alice", {}, expected=409)
    system.http("payments", "GET", "/accounts/balance", "unknown", expected=404)
    system.http("orders", "GET", "/orders/" + order["id"], "bob", expected=404)
    require(system.http("orders", "GET", "/orders", "bob") == [], "User sees another user's orders")
    system.http("orders", "GET", "/orders", expected=400)
    system.http("orders", "POST", "/orders", "alice", raw=b"{", expected=400)
    system.http("orders", "POST", "/orders", "alice", body=[], expected=400)
    for amount in (0, -1, 0.5, True, 1000000000001, 18446744073709551615):
        system.http("orders", "POST", "/orders", "alice", {"amount": amount}, expected=400)
        system.http("payments", "POST", "/accounts/top-up", "alice", {"amount": amount}, expected=400)
    system.http("orders", "POST", "/orders", "alice", {"amount": 1, "description": 10}, expected=400)
    system.http("orders", "POST", "/orders", "alice",
                {"amount": 1, "description": "x" * 1001}, expected=400)
    require(len(system.http("orders", "GET", "/orders", "alice")) == 2, "Invalid input created an order")
    print("[OK] HTTP validation, errors and order ownership")

    system.http("payments", "POST", "/accounts", "parallel", {}, expected=201)
    system.http("payments", "POST", "/accounts/top-up", "parallel", {"amount": 100000})
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as executor:
        topups = []
        purchases = []
        for _ in range(10):
            topups.append(executor.submit(system.http, "payments", "POST", "/accounts/top-up",
                                           "parallel", {"amount": 100}))
            purchases.append(executor.submit(system.order, "parallel", 700))
        for future in topups:
            future.result()
        concurrent_orders = [future.result() for future in purchases]
    for current in concurrent_orders:
        system.order_finished("parallel", current["id"], "FINISHED")
    require(system.balance("parallel") == 94000, "Concurrent operations lost balance updates")
    print("[OK] Concurrent HTTP requests preserve the balance")

    wait_for(lambda: system.redis("XPENDING", "payments", "payments")[0] == 0,
             "Payments still have pending deliveries")
    system.stop("payments")
    pending_event = dict(event, event_id="pending:" + uuid.uuid4().hex)
    message_id = system.publish(pending_event)
    delivery = system.redis("XREADGROUP", "GROUP", "payments", "payments-worker", "COUNT", 1,
                            "STREAMS", "payments", ">")
    require(delivery and delivery[0][1][0][0] == message_id, "Could not create an unacknowledged delivery")
    require(system.redis("XPENDING", "payments", "payments")[0] == 1, "Delivery was not left pending")
    system.start("payments")
    wait_for(lambda: system.inbox_contains(pending_event["event_id"]), "Pending delivery was not retried")
    wait_for(lambda: system.redis("XPENDING", "payments", "payments")[0] == 0,
             "Pending delivery was not acknowledged")
    require(system.balance("alice") == 7000, "Pending redelivery charged the order again")
    print("[OK] Restart recovers an unacknowledged delivery without a second debit")

    system.stop("redis")
    delayed = system.order("alice", 1200, "Broker is unavailable")
    current = system.http("orders", "GET", "/orders/" + delayed["id"], "alice")
    require(current["status"] == "NEW", "Order did not remain NEW while Redis was unavailable")
    request = system.payment_request(delayed["id"])
    published = system.rows("orders", "SELECT published FROM outbox WHERE event_id=?", (request["event_id"],))
    require(published == [(0,)], "An undelivered outbox entry was marked published")
    system.stop("orders", crash=True)
    system.start("redis")
    system.start("orders")
    system.order_finished("alice", delayed["id"], "FINISHED")
    require(system.balance("alice") == 5800, "Recovery did not debit the restored order exactly once")
    system.order_finished("alice", order["id"], "FINISHED")
    print("[OK] Redis outage and Orders crash preserve the outbox and database state")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", default="build")
    parser.add_argument("--redis-server", default="redis-server")
    arguments = parser.parse_args()
    build_dir = Path(arguments.build_dir).resolve()
    for binary in ("orders", "payments"):
        require((build_dir / binary).is_file(), "Build the " + binary + " executable first")
    redis_server = shutil.which(arguments.redis_server)
    require(redis_server is not None, "redis-server was not found")
    with tempfile.TemporaryDirectory(prefix="vyshmarket-integration-") as temporary:
        system = System(Path(temporary), build_dir, redis_server)
        try:
            run_tests(system)
        except Exception:
            system.show_logs()
            raise
        finally:
            system.close()
    print("Integration checks passed")


if __name__ == "__main__":
    main()
